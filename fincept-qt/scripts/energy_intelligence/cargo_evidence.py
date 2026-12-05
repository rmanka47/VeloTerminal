"""Normalize user-supplied historical liquid cargo documents; never fetch a document URL."""

import csv
import hashlib
import json
import math
import re
from collections import defaultdict
from pathlib import Path
from urllib.parse import urlsplit

if __package__:
    from . import maritime
else:
    import maritime

BARRELS_PER_M3 = 1 / 0.158987294928
COMMODITIES = {"crude oil", "condensate", "gasoline", "diesel", "jet fuel", "fuel oil", "naphtha", "lng", "lpg"}
DOCUMENTS = {"bill_of_lading", "terminal_transfer", "discharge_receipt", "independent_survey"}
UNITS = {"t": "t", "tonnes": "t", "metric_tonnes": "t", "bbl": "bbl", "m3": "m3", "m³": "m3"}


def number(row, key, minval, maxval, optional=False):
    v = row.get(key, "")
    if v == "" and optional:
        return None
    try:
        n = float(v)
    except (ValueError, TypeError):
        raise ValueError(f"Provide numeric {key}.") from None
    if not math.isfinite(n) or not minval <= n <= maxval:
        raise ValueError(f"{key} is outside the supported range.")
    return n


def source_url(row, key):
    s = row.get(key, "")
    u = urlsplit(s)
    if (
        u.scheme != "https"
        or not u.hostname
        or u.username
        or u.password
        or len(s) > 800
        or any(c.isspace() for c in s)
    ):
        raise ValueError(f"{key} requires an HTTPS document reference without credentials.")
    return s


def mass_or_volume(row, operation):
    method = row.get("method", "")
    if method == "reported":
        amount = number(row, "quantity", 0.000001, 1e9)
        unit = UNITS.get(row.get("unit", "").lower())
        if not unit:
            raise ValueError("Use bbl, m3 or metric_tonnes as the unit.")
        low = number(row, "quantity_min", 0, amount, True)
        high = number(row, "quantity_max", amount, 1e9, True)
        if (low is None) != (high is None):
            raise ValueError("Provide both quantity range bounds, or neither.")
        basis = "Amount transcribed from the cited custody document."
    elif method == "hydrostatic_change":
        before = number(row, "displacement_before_t", 1, 1e6)
        after = number(row, "displacement_after_t", 1, 1e6)
        noncargo = number(row, "noncargo_change_t", -1e6, 1e6)
        uncertainty = number(row, "combined_uncertainty_t", 0.000001, 1e6)
        calibration = source_url(row, "calibration_url")
        corrections = source_url(row, "corrections_url")
        if row.get("corrected_displacement", "").lower() != "yes":
            raise ValueError("Corrected ship-specific displacement and non-cargo mass records are required.")
        amount = (after - before - noncargo) * (1 if operation == "loading" else -1)
        if not 0 < uncertainty < amount or amount > 1e6:
            raise ValueError(
                "The corrected cargo change must exceed its stated uncertainty and agree with operation direction."
            )
        low, high, unit = amount - uncertainty, amount + uncertainty, "t"
        basis = (
            f"Corrected displacement {before:g} → {after:g} t; signed non-cargo change {noncargo:g} t; combined "
            f"uncertainty ±{uncertainty:g} t. Ship-specific calibration: {calibration}. Corrections: {corrections}."
        )
    else:
        raise ValueError(
            "Use method reported or hydrostatic_change. DWT, ship size and draught alone do not measure cargo."
        )
    return method, amount, unit, low, high, basis


def convert(row, amount, unit, lo, hi, basis):
    if unit == "bbl":
        return amount, unit, lo, hi, basis
    if unit == "m3":
        return (
            amount * BARRELS_PER_M3,
            "bbl",
            None if lo is None else lo * BARRELS_PER_M3,
            None if hi is None else hi * BARRELS_PER_M3,
            basis + " One physical US barrel = 0.158987294928 m³.",
        )
    if not any(
        row.get(k)
        for k in (
            "density_kg_m3",
            "density_low_kg_m3",
            "density_high_kg_m3",
            "density_source_url",
            "reference_temperature_c",
        )
    ):
        return amount, "t", lo, hi, basis + " No documented density supplied; amount retained in metric tonnes."
    d = number(row, "density_kg_m3", 300, 1200)
    dl = number(row, "density_low_kg_m3", 300, d)
    dh = number(row, "density_high_kg_m3", d, 1200)
    temp = number(row, "reference_temperature_c", -190, 60)
    ref = source_url(row, "density_source_url")
    # Unbounded measurement precision cannot yield a certified total interval.
    l = None if lo is None else lo * 1000 / dh * BARRELS_PER_M3
    h = None if hi is None else hi * 1000 / dl * BARRELS_PER_M3
    return (
        amount * 1000 / d * BARRELS_PER_M3,
        "bbl",
        l,
        h,
        (
            basis + f" Mass × 1,000 / density × {BARRELS_PER_M3:.8f}; "
            f"reported density {d:g} kg/m³ at {temp:g} °C ({dl:g}–{dh:g} kg/m³). Density reference: {ref}. "
            + (
                "Full interval unavailable because the quantity source supplied no bounds."
                if lo is None
                else "Bounds combine the quantity and density extremes."
            )
        ),
    )


def parse_file(path, clock):
    if str(path).startswith(("//", "\\")) or "://" in str(path):
        raise ValueError("Select a local cargo evidence CSV.")
    path = Path(path)
    if not path.is_file() or path.suffix.lower() != ".csv" or path.stat().st_size > 4 * 1024**2:
        raise ValueError("Choose a local cargo evidence CSV under 4 MiB.")
    records = {}
    with path.open(encoding="utf-8-sig", newline="") as f:
        reader = csv.DictReader(f, strict=True)
        required = {
            "document_id",
            "document_type",
            "source_url",
            "reported_at",
            "operation",
            "event_utc",
            "port_id",
            "commodity",
            "method",
        }
        if not required.issubset(reader.fieldnames or []) or len(set(reader.fieldnames)) != len(
            reader.fieldnames
        ):
            raise ValueError("Cargo evidence CSV requires unique headers: " + ", ".join(sorted(required)) + ".")
        for ix, r in enumerate(reader, 2):
            if ix > 5001:
                raise ValueError("Choose at most 5,000 cargo document lines.")
            if None in r:
                raise ValueError(f"Extra column at row {ix}.")
            try:
                row = {k: (v or "").strip() for k, v in r.items()}
                doc = row["document_id"]
                if not 1 <= len(doc) <= 130 or row["document_type"] not in DOCUMENTS:
                    raise ValueError("Supply the primary document ID and supported type.")
                link = source_url(row, "source_url")
                t, pub = maritime.epoch(row["event_utc"]), maritime.epoch(row["reported_at"])
                if (
                    t is None
                    or pub is None
                    or not 946684800 <= t <= clock.timestamp() - 72 * 3600
                    or not t <= pub <= clock.timestamp()
                ):
                    raise ValueError(
                        "Cargo operation must be ≥72 hours old and reported at or after the operation."
                    )
                vessel = maritime.ship_id(row.get("mmsi"))
                imo = row.get("imo", "").upper().removeprefix("IMO").strip()
                if imo and (
                    not re.fullmatch(r"[1-9][0-9]{6}", imo)
                    or sum(int(c) * w for c, w in zip(imo[:6], range(7, 1, -1))) % 10 != int(imo[-1])
                ):
                    raise ValueError("Invalid ship IMO number.")
                if not vessel and not imo:
                    raise ValueError(
                        "Supply an IMO or an MMSI identifying the commercial tanker in the document."
                    )
                if row.get("vessel_type", "").lower() not in {
                    "tanker",
                    "oil tanker",
                    "chemical tanker",
                    "gas tanker",
                    "tanker barge",
                    "product tanker",
                    "crude tanker",
                    "lng tanker",
                    "lpg tanker",
                }:
                    raise ValueError(
                        "Document the civilian vessel_type as tanker or a recognized tanker subtype."
                    )
                if maritime.NAVAL.match(row.get("vessel_name", "")):
                    raise ValueError("Only civilian tanker custody records are supported.")
                operation = row["operation"].lower()
                port = row["port_id"].upper()
                if operation not in {"loading", "discharge"} or not re.fullmatch(r"[A-Z]{2}[A-Z0-9]{3}", port):
                    raise ValueError("Supply loading/discharge and a five-character UN/LOCODE.")
                commodity = " ".join(row["commodity"].lower().replace("_", " ").split())
                if commodity not in COMMODITIES:
                    raise ValueError("A supported specific liquid commodity is required.")
                method, amount, unit, lo, hi, basis = mass_or_volume(row, operation)
                value, result_unit, low, high, basis = convert(row, amount, unit, lo, hi, basis)
                key = hashlib.sha256(
                    json.dumps([doc, row.get("line_id", ""), link, operation, vessel, imo]).encode()
                ).hexdigest()
                voyage = row.get("shipment_id", "")[:120]
                entry = dict(
                    key=key,
                    source_document=doc,
                    source_url=link,
                    document_type=row["document_type"],
                    reported_at=maritime.utc(pub),
                    event_time=maritime.utc(t),
                    method=method,
                    operation=operation,
                    port_id=port,
                    port_name=maritime.PORT_BY_ID.get(port, (None, maritime.label(row.get("port_name")) or port))[
                        1
                    ],
                    region_id=maritime.PORT_BY_ID.get(port, (None, None, row.get("region_id") or None))[2],
                    commodity=commodity,
                    cargo=commodity,
                    mmsi=vessel,
                    imo=imo or None,
                    name=maritime.label(row.get("vessel_name")),
                    shipment_id=voyage or None,
                    reported_quantity=amount,
                    reported_unit=unit,
                    reported_low=lo,
                    reported_high=hi,
                    quantity=round(value, 5),
                    unit=result_unit,
                    low=None if low is None else round(low, 5),
                    high=None if high is None else round(high, 5),
                    conversion_basis=basis,
                    confidence="Document-based estimate"
                    if method == "hydrostatic_change" or (unit == "t" and result_unit == "bbl")
                    else "Reported quantity (user-supplied document)",
                    evidence="User supplied the cited document details; Velo has not independently authenticated them.",
                )
                if entry["region_id"] not in {i for i, _, _ in maritime.REGIONS}:
                    entry["region_id"] = None
                # A custody timestamp is not interchangeable with actual sailing or port arrival.
                actual = row.get("departure_utc" if operation == "loading" else "arrival_utc")
                at = maritime.epoch(actual)
                if actual and (
                    at is None
                    or at > pub
                    or at > clock.timestamp() - 72 * 3600
                    or at < 946684800
                    or (operation == "loading" and at < t)
                    or (operation == "discharge" and at > t)
                ):
                    raise ValueError(
                        "Documented sailing/arrival time is inconsistent with the custody time or age limit."
                    )
                entry["actual_time"] = maritime.utc(at) if at is not None else None
                if key in records and records[key] != entry:
                    raise ValueError(
                        "Conflicting lines for the same document; provide distinct line_id values for separate parcels."
                    )
                records[key] = entry
            except ValueError as e:
                raise ValueError(f"Cargo evidence row {ix}: {e}") from e
    if not records:
        raise ValueError("No cargo document records found.")
    return records


def shipping_rows(records):
    groups = defaultdict(list)
    for x in records:
        key = (x["shipment_id"], x["imo"] or x["mmsi"], x["commodity"]) if x["shipment_id"] else (x["key"],)
        groups[key].append(x)
    output = []
    for items in groups.values():
        loads = [r for r in items if r["operation"] == "loading"]
        ends = [r for r in items if r["operation"] == "discharge"]
        pair = (
            len(loads) == len(ends) == 1
            and 0 < maritime.epoch(ends[0]["event_time"]) - maritime.epoch(loads[0]["event_time"]) <= 180 * 86400
            and loads[0]["port_id"] != ends[0]["port_id"]
            and loads[0]["source_document"] != ends[0]["source_document"]
            and loads[0]["source_url"] != ends[0]["source_url"]
        )
        for part in ([loads[0], ends[0]],) if pair else ([r] for r in items):
            origin = next((r for r in part if r["operation"] == "loading"), None)
            dest = next((r for r in part if r["operation"] == "discharge"), None)
            primary = dest or origin
            output.append(
                {
                    **primary,
                    "origin": origin["port_name"] if origin else None,
                    "origin_id": origin["port_id"] if origin else None,
                    "destination": dest["port_name"] if dest else None,
                    "destination_id": dest["port_id"] if dest else None,
                    "departure": origin["actual_time"] if origin else None,
                    "arrival": dest["actual_time"] if dest else None,
                    "loading_time": origin["event_time"] if origin else None,
                    "discharge_time": dest["event_time"] if dest else None,
                    "status": "Matched loading and discharge documents"
                    if pair
                    else (
                        "Documented loading; delivery unverified"
                        if origin
                        else "Documented discharge; origin unverified"
                    ),
                    "documents": part,
                    "loaded_quantity": origin["quantity"] if origin else None,
                    "loaded_unit": origin["unit"] if origin else None,
                    "discharged_quantity": dest["quantity"] if dest else None,
                    "discharged_unit": dest["unit"] if dest else None,
                }
            )
    return sorted(output, key=lambda x: x["event_time"], reverse=True)
