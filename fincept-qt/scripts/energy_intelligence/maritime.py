"""Civilian tanker archives and public Finnish port-call aggregates, all dates UTC."""

import csv
import gzip
import hashlib
import json
import math
import re
import statistics
import urllib.parse
import urllib.request
import zipfile
from collections import Counter, defaultdict
from contextlib import contextmanager
from datetime import date, datetime, timedelta, timezone
from itertools import groupby
from pathlib import Path

UTC = timezone.utc
ARCHIVES = Path(__file__).with_name("archives")
NOAA_URL = "https://coast.noaa.gov/htdata/CMSP/AISDataHandler/2023/AIS_2023_01_01.zip"
FIN_URL = "https://meri.digitraffic.fi/api/port-call/v1/port-calls"
MAX_ROWS, MAX_POINTS, MAX_VESSELS = 1_000_000, 60_000, 500
MAX_BYTES, MAX_LINE = 256 * 1024**2, 65536
MAX_SHOWN, MAX_PATH = 100, 100
# Broad analysis envelopes, west/south/east/north, not navigation boundaries.
REGIONS = [
    ("hormuz", "Strait of Hormuz", (55.2, 25.7, 57.4, 27.3)),
    ("malacca", "Strait of Malacca", (95.1, 1.1, 104.0, 6.5)),
    ("suez", "Suez Canal", (32.1, 29.8, 32.8, 31.4)),
    ("bab_el_mandeb", "Bab el-Mandeb", (42.7, 12.2, 43.8, 13.0)),
    ("panama", "Panama Canal", (-80.1, 8.8, -79.4, 9.5)),
    ("good_hope", "Cape of Good Hope", (16.0, -36.5, 21.5, -33.4)),
    ("persian_gulf", "Persian Gulf", (47.4, 23.5, 56.5, 30.6)),
    ("gulf_of_mexico", "Gulf of Mexico", (-98.2, 18.0, -80.4, 31.3)),
    ("mediterranean", "Mediterranean", (-5.7, 30.2, 36.5, 46.0)),
    ("north_sea", "North Sea", (-4.5, 50.8, 10.3, 61.1)),
    ("china", "China coastal approaches", (106.5, 18.0, 124.5, 40.9)),
    ("us_exports", "US Gulf export ports", (-98.0, 25.0, -87.0, 31.0)),
    ("finland", "Finnish Baltic ports", (19.0, 59.0, 30.8, 66.1)),
]
# Approximate urban harbor centers. Geofence membership cannot establish a berth or cargo transfer.
PORTS = [
    ("USTXT", "Texas City", "gulf_of_mexico", 29.382, -94.886, 1.8),
    ("USGLS", "Galveston", "gulf_of_mexico", 29.310, -94.799, 1.6),
    ("USHOU", "Houston", "gulf_of_mexico", 29.731, -95.267, 2.1),
    ("USLAP", "La Porte", "gulf_of_mexico", 29.661, -95.022, 1.9),
    ("USCRP", "Corpus Christi", "gulf_of_mexico", 27.814, -97.398, 2.2),
    ("USPTA", "Port Arthur", "gulf_of_mexico", 29.860, -93.950, 1.8),
    ("USMSY", "New Orleans", "gulf_of_mexico", 29.945, -90.067, 2.0),
    ("FISKV", "Sköldvik (Kilpilahti)", "finland", 60.3, 25.55, 1.8),
    ("FITKU", "Turku", "finland", 60.43, 22.22, 1.5),
    ("FINLI", "Naantali", "finland", 60.45, 22.04, 1.7),
    ("FIHEL", "Helsinki", "finland", 60.16, 24.97, 1.5),
    ("FIKTK", "Kotka", "finland", 60.46, 26.94, 1.6),
]
PORT_BY_ID = {p[0]: p for p in PORTS}
FIN_TYPES = {
    80: "Tanker (unspecified)",
    81: "Oil tanker",
    82: "Gas tanker",
    83: "Chemical tanker",
    96: "Tanker barge",
}
METADATA = (
    "name",
    "imo",
    "type",
    "subtype",
    "destination",
    "eta",
    "draught_m",
    "length_m",
    "width_m",
    "dwt",
    "size_class",
)
NAVAL = re.compile(r"^(?:U\.?S\.?N\.?S\.?|U\.?S\.?S\.?|USCGC?|RFA|HMS|HMAS|HMCS|FS|INS|RFNS|BRP)\s", re.I)


def utc(t):
    return datetime.fromtimestamp(t, UTC).isoformat(timespec="seconds").replace("+00:00", "Z")


def epoch(value):
    if not value or len(str(value)) > 40:
        return None
    try:
        d = datetime.fromisoformat(str(value).strip().replace("Z", "+00:00"))
        if d.tzinfo is None:
            d = d.replace(tzinfo=UTC)  # NOAA BaseDateTime convention.
        return int(d.timestamp())
    except (ValueError, TypeError, OverflowError, OSError):
        return None


def num(v, lo, hi):
    try:
        x = float(v)
        return x if math.isfinite(x) and lo <= x <= hi else None
    except (ValueError, TypeError):
        return None


def label(v):
    return " ".join(str(v or "").replace("@", " ").split())[:100] or None


def ship_id(v):
    v = str(v or "").strip()
    return v if re.fullmatch(r"[2-7][0-9]{8}", v) else None


def vessel(row, cutoff):
    try:
        code = int(row["vesseltype"])
    except (ValueError, TypeError):
        return None
    if code != 1024 and not 80 <= code <= 89:
        return None
    name = label(row.get("vesselname"))
    if (name and NAVAL.match(name)) or (label(row.get("transceiverclass")) or "A").upper() != "A":
        return None
    mmsi, t = ship_id(row["mmsi"]), epoch(row["basedatetime"])
    lat, lon = num(row["lat"], -90, 90), num(row["lon"], -180, 180)
    if not mmsi or t is None or not 946684800 <= t <= cutoff or lat is None or lon is None or (lat == lon == 0):
        return None
    imo = (label(row.get("imo")) or "").upper().removeprefix("IMO").strip()
    if not re.fullmatch(r"[1-9][0-9]{6}", imo) or sum(
        int(c) * w for c, w in zip(imo[:6], range(7, 1, -1))
    ) % 10 != int(imo[-1]):
        imo = None
    # A class based on declared numeric deadweight is a capacity band only.
    dwt = num(row.get("dwt"), 1, 650000)
    size = (
        next(
            (
                name
                for limit, name in (
                    (85000, "Below Aframax-size"),
                    (125000, "Aframax/LR2-size"),
                    (200000, "Suezmax-size"),
                    (320000, "VLCC-size"),
                    (float("inf"), "ULCC-size"),
                )
                if dwt < limit
            ),
            None,
        )
        if dwt
        else None
    )
    return {
        "mmsi": mmsi,
        "t": t,
        "lat": lat,
        "lon": lon,
        "sog_kn": num(row.get("sog"), 0, 102.2),
        "cog_deg": num(row.get("cog"), 0, 359.999),
        "heading_deg": num(row.get("heading"), 0, 359),
        "name": name,
        "imo": imo,
        "type": "Tanker",
        "subtype": None,
        "destination": label(row.get("destination")),
        "eta": utc(epoch(row["eta"])) if epoch(row.get("eta")) else None,
        "draught_m": num(row.get("draft") or row.get("draught"), 0.1, 25.4),
        "length_m": num(row.get("length"), 1, 500),
        "width_m": num(row.get("width"), 1, 100),
        "dwt": dwt,
        "size_class": size,
    }


@contextmanager
def archive_file(path):
    if str(path).startswith(("//", "\\")) or "://" in str(path):
        raise ValueError("Choose a local archive file.")
    path = Path(path)
    if not path.is_file() or path.stat().st_size > 1024**3:
        raise ValueError("Choose a local AIS archive under 1 GiB.")
    suffix = path.suffix.lower()
    if suffix == ".zip":
        with zipfile.ZipFile(path) as z:
            entries = [
                i
                for i in z.infolist()
                if not i.is_dir()
                and i.filename.lower().endswith(".csv")
                and not i.filename.startswith("__MACOSX/")
            ]
            if len(entries) != 1:
                raise ValueError("Choose a ZIP containing one AIS broadcast CSV.")
            with z.open(entries[0]) as f:
                yield f
    elif suffix == ".gz":
        with gzip.open(path, "rb") as f:
            yield f
    elif suffix == ".csv":
        with path.open("rb") as f:
            yield f
    else:
        raise ValueError("Choose an AIS .csv, .csv.gz or .zip file.")


def coordinates_in(lat, lon, bounds):
    w, s, e, n = bounds
    return w <= lon <= e and s <= lat <= n


def region_ids(lat, lon):
    return [i for i, _, bounds in REGIONS if coordinates_in(lat, lon, bounds)]


def blank_port(p):
    i, name, region, lat, lon, radius = p
    return dict(
        id=i,
        name=name,
        region=region,
        region_id=region,
        lat=lat,
        lon=lon,
        radius_nm=radius,
        arrivals=None,
        departures=None,
        waiting=None,
        mean_dwell_hours=None,
        completed_visit_count=None,
        observed_wait_episodes=None,
        waiting_observed_vessels=None,
        mean_wait_hours=None,
        median_dwell_hours=None,
        median_wait_hours=None,
        calls=[],
        status="No archive coverage",
        basis="Approximate harbor geofence",
        congestion=None,
        observed_vessels=0,
    )


def empty():
    return {
        "coverage": {
            "provider": None,
            "region": None,
            "as_of": None,
            "first": None,
            "last": None,
            "license": None,
            "attribution": None,
            "status": "No archive selected",
            "notes": "Open a dated example or import your historical civilian tanker CSV.",
            "rows_scanned": 0,
            "rows_retained": 0,
            "truncated": False,
        },
        "vessels": [],
        "ports": [blank_port(p) for p in PORTS],
        "shipping": [],
        "events": [],
        "daily": [],
        "regions": [
            dict(
                id=i,
                name=n,
                lat=(b[1] + b[3]) / 2,
                lon=(b[0] + b[2]) / 2,
                bounds=list(b),
                coverage="No archive coverage",
                observations=0,
            )
            for i, n, b in REGIONS
        ],
    }


def read_archive(path, cutoff):
    tracks = defaultdict(dict)
    stats = Counter()
    digest = hashlib.sha256()
    allowed = {
        "mmsi",
        "basedatetime",
        "lat",
        "lon",
        "sog",
        "cog",
        "heading",
        "vesselname",
        "imo",
        "vesseltype",
        "status",
        "length",
        "width",
        "draft",
        "draught",
        "dwt",
        "destination",
        "eta",
        "transceiverclass",
    }
    with archive_file(path) as stream:

        def lines():
            total = 0
            while True:
                line = stream.readline(MAX_LINE + 1)
                if not line:
                    break
                if len(line) > MAX_LINE:
                    raise ValueError("AIS CSV contains an oversized line.")
                total += len(line)
                if total > MAX_BYTES:
                    stats["truncated"] = 1
                    break
                digest.update(line)
                yield line.decode("utf-8-sig")

        reader = csv.DictReader(lines(), strict=True)
        names = [str(x).strip().lower() for x in reader.fieldnames or []]
        if not {"mmsi", "basedatetime", "lat", "lon", "vesseltype"}.issubset(names) or len(set(names)) != len(
            names
        ):
            raise ValueError("AIS CSV needs distinct MMSI, BaseDateTime (UTC), LAT, LON and VesselType columns.")
        reader.fieldnames = names
        for row in reader:
            if stats["rows_scanned"] >= MAX_ROWS or stats["rows_retained"] >= MAX_POINTS:
                stats["truncated"] = 1
                break
            stats["rows_scanned"] += 1
            if None in row:
                continue
            p = vessel({k: v for k, v in row.items() if k in allowed}, cutoff)
            if p is None:
                continue
            key, t = p["mmsi"], p["t"]
            if key not in tracks and len(tracks) >= MAX_VESSELS:
                stats["truncated"] = 1
                continue
            previous = tracks[key].get(t)
            if previous:
                # Conflicting locations at an identical timestamp cannot establish a crossing.
                if previous["lat"] != p["lat"] or previous["lon"] != p["lon"]:
                    previous["conflict"] = True
                continue
            tracks[key][t] = p
            stats["rows_retained"] += 1
    return tracks, stats, digest.hexdigest()


def distance_nm(lat1, lon1, lat2, lon2):
    a = (
        math.sin(math.radians(lat2 - lat1) / 2) ** 2
        + math.cos(math.radians(lat1))
        * math.cos(math.radians(lat2))
        * math.sin(math.radians(lon2 - lon1) / 2) ** 2
    )
    return 6880.13 * math.asin(math.sqrt(min(1, a)))


def chunks(points):
    current = []
    for p in points:
        if current:
            prev = current[-1]
            dt = p["t"] - prev["t"]
            if dt > 2700 or distance_nm(p["lat"], p["lon"], prev["lat"], prev["lon"]) > dt * 45 / 3600 + 0.2:
                yield current
                current = []
        current.append(p)
    if current:
        yield current


def geofence(p):
    nearest = None
    for port in PORTS:
        if abs(p["lat"] - port[3]) > 0.4 or abs(p["lon"] - port[4]) > 0.9:
            continue
        ratio = distance_nm(p["lat"], p["lon"], port[3], port[4]) / port[5]
        if ratio <= 4 and (nearest is None or ratio < nearest[0]):
            nearest = ratio, port
    return nearest


def trimmed_path(points, limit=MAX_PATH):
    take = min(len(points), limit)
    if not take:
        return []
    idx = {round(i * (len(points) - 1) / max(1, take - 1)) for i in range(take)}
    return [
        {**{k: points[i][k] for k in ("lat", "lon", "sog_kn", "cog_deg")}, "time": utc(points[i]["t"])}
        for i in sorted(idx)
    ]


def measured_visit(port, durations):
    port["completed_visit_count"] = len(durations)
    port["mean_dwell_hours"] = round(statistics.mean(durations), 3) if durations else None
    port["median_dwell_hours"] = round(statistics.median(durations), 3) if durations else None


def port_day():
    return {
        "positions": 0,
        "ships": set(),
        "slots": 0,
        "arrivals": 0,
        "departures": 0,
        "wait_ships": set(),
        "wait_episodes": 0,
        "wait_seconds": [],
        "dwells": [],
    }


def add_wait_days(pid, reports, daily):
    # A later day may confirm an approach that began yesterday. Do not backfill
    # yesterday with that future evidence or extrapolate from a fix to midnight.
    start = reports[0][0]["t"]
    for day, items in groupby(reports, key=lambda row: utc(row[0]["t"])[:10]):
        fixes = [r[0] for r in items]
        if fixes[-1]["t"] - start < 1800:
            continue
        totals = daily[pid, day]
        totals["wait_ships"].add(fixes[0]["mmsi"])
        totals["wait_episodes"] += 1
        if len(fixes) > 1:
            totals["wait_seconds"].append(fixes[-1]["t"] - fixes[0]["t"])


def evidence_strength(p, neighbor, fixes):
    bracket = abs(p["t"] - neighbor["t"]) / 60
    duration = (fixes[-1]["t"] - fixes[0]["t"]) / 60
    score = 40 * max(0, 1 - bracket / 45) + 30 * min(1, len(fixes) / 6) + 30 * min(1, duration / 60)
    return dict(
        evidence_score=round(score),
        bracket_minutes=round(bracket, 2),
        low_speed_fixes=len(fixes),
        low_speed_minutes=round(duration, 2),
        evidence_known_at=utc(max(p["t"], neighbor["t"], fixes[-1]["t"])),
        evidence_basis="Heuristic index (0–100), not a probability. Crossing precision: up to 40 points, declining linearly to zero over 45 minutes. Distinct low-speed timestamps: up to 30 at six fixes. Continuous slow time: up to 30 at 60 minutes.",
    )


def observations(points, ports, daily):
    spans = []
    events = []
    trips = []
    for segment in chunks(points):
        tagged = []
        for pt in segment:
            geo = geofence(pt)
            pid = geo[1][0] if geo else None
            signed = geo[0] if geo else None
            inside = (
                pid if geo and (signed < 0.9 or (tagged and tagged[-1][1] == pid and signed <= 1.1)) else None
            )
            waiting = (
                pid if geo and 1.2 <= signed <= 4 and pt["sog_kn"] is not None and pt["sog_kn"] <= 0.7 else None
            )
            tagged.append((pt, inside, waiting))
            if pid:
                key = (pid, utc(pt["t"])[:10])
                daily[key]["positions"] += 1
                daily[key]["slots"] |= 1 << ((pt["t"] % 86400) // 900)
                daily[key]["ships"].add(pt["mmsi"])
        for pid, group in groupby(tagged, key=lambda row: row[2]):
            wait = list(group)
            if pid and wait[-1][0]["t"] - wait[0][0]["t"] >= 1800:
                hour = (wait[-1][0]["t"] - wait[0][0]["t"]) / 3600
                spans.append((pid, wait[0][0], wait[-1][0], hour))
                add_wait_days(pid, wait, daily)
        start = 0
        departure = None
        while start < len(tagged):
            pid = tagged[start][1]
            end = start
            while end + 1 < len(tagged) and tagged[end + 1][1] == pid:
                end += 1
            if pid and end > start:
                inside = [x[0] for x in tagged[start : end + 1]]
                runs = []
                for slow, items in groupby(inside, key=lambda p: p["sog_kn"] is not None and p["sog_kn"] <= 1):
                    if slow:
                        fixes = list(items)
                        if fixes[-1]["t"] - fixes[0]["t"] >= 900:
                            runs.append(fixes)
                if runs:
                    first = runs[0]
                    confirm = next(i for i, fix in enumerate(first) if fix["t"] - first[0]["t"] >= 900)
                    arrival_fixes = first[: confirm + 1]
                    departure_fixes = max(
                        runs, key=lambda g: (min(1, len(g) / 6) + min(1, (g[-1]["t"] - g[0]["t"]) / 3600), len(g))
                    )

                    def event(kind, p, neighbor, support):
                        result = {
                            "port": ports[pid]["name"],
                            "port_id": pid,
                            "region_id": ports[pid]["region_id"],
                            "name": p["name"],
                            "mmsi": p["mmsi"],
                            "imo": p["imo"],
                            "event": kind,
                            "time": utc(p["t"]),
                            "earliest": utc(min(neighbor["t"], p["t"])),
                            "latest": utc(max(neighbor["t"], p["t"])),
                            **evidence_strength(p, neighbor, support),
                            "confidence": "Inferred",
                            "evidence": "Observed geofence crossing and ≥15 minutes of consecutive low-speed reports. Time is bracketed by adjacent reports.",
                            "cargo": None,
                            "quantity": None,
                            "wait_hours": None,
                            "dwell_hours": None,
                        }
                        events.append(result)
                        return result

                    if start > 0:
                        arrival = event("Arrival", inside[0], tagged[start - 1][0], arrival_fixes)
                        matching = [
                            v
                            for v in spans
                            if v[0] == pid
                            and v[1]["t"] >= segment[0]["t"]
                            and 0 <= inside[0]["t"] - v[2]["t"] <= 3600
                        ]
                        if matching:
                            arrival["wait_hours"] = round(matching[-1][3], 2)
                        if departure and departure["port_id"] != pid:
                            trips.append(
                                {
                                    "origin": departure["port"],
                                    "origin_id": departure["port_id"],
                                    "destination": arrival["port"],
                                    "destination_id": pid,
                                    "region_id": arrival["region_id"],
                                    "departure": departure["time"],
                                    "arrival": arrival["time"],
                                    "mmsi": arrival["mmsi"],
                                    "name": arrival["name"],
                                    "confidence": "Inferred voyage",
                                    "evidence": "Two distinct port geofences joined by a continuous track. This supports vessel movement only.",
                                    "cargo": None,
                                    "quantity": None,
                                    "status": "Observed movement; cargo unverified",
                                }
                            )
                    if end + 1 < len(tagged):
                        departure = event("Departure", tagged[end + 1][0], inside[-1], departure_fixes)
                        if start > 0:
                            departure["dwell_hours"] = round((inside[-1]["t"] - inside[0]["t"]) / 3600, 5)
            start = end + 1
    return events, trips, spans


def region_histories(regions, days):
    """Compare within one archive footprint. Calendar gaps never become zero counts."""
    for reg in regions:
        history = []
        previous = defaultdict(list)
        for (rid, day), v in sorted(days.items()):
            if rid != reg["id"]:
                continue
            slots = v["slots"]
            cutoff = (date.fromisoformat(day) - timedelta(days=90)).isoformat()
            # Exposure here means intervals in which an eligible tanker was observed;
            # independent receiver uptime is not available in the broadcast archives.
            candidates = (
                [
                    r
                    for r in previous[slots]
                    if r["date"] >= cutoff and 0.8 * v["count"] <= r["observations"] <= 1.25 * v["count"]
                ]
                if slots.bit_count() >= 4
                else []
            )
            n = len(v["ships"])
            base = statistics.median(x["observed_vessels"] for x in candidates) if len(candidates) >= 3 else None
            row = dict(
                region_id=rid,
                date=day,
                observations=v["count"],
                observed_vessels=n,
                coverage_hours=slots.bit_count() / 4,
                matched_days=len(candidates),
                baseline_vessels=base,
                deviation_vessels=n - base if base is not None else None,
                deviation_pct=round(100 * (n - base) / base, 2) if base else None,
                method="Median of ≥3 prior days in the preceding 90 days with identical occupied UTC quarter-hours (≥4) and similar position-report count. Receiver uptime unknown.",
            )
            history.append(row)
            previous[slots].append(row)
        reg["history"] = history
        reg["baseline_status"] = (
            "Matched observation history"
            if history and history[-1]["baseline_vessels"] is not None
            else "Insufficient comparable earlier observations"
        )
        reg["deviation_pct"] = history[-1]["deviation_pct"] if history else None


def summarize(tracks, stats, source):
    out = empty()
    out["coverage"].update(
        source, rows_scanned=stats["rows_scanned"], rows_retained=0, truncated=bool(stats["truncated"])
    )
    ports = {p["id"]: p for p in out["ports"]}
    daily = defaultdict(port_day)
    region_counts = Counter()
    regional = defaultdict(lambda: {"slots": 0, "ships": set(), "count": 0})
    first = last = None
    waits = defaultdict(list)
    for key, by_time in sorted(tracks.items()):
        points = [p for _, p in sorted(by_time.items()) if not p.get("conflict")]
        if not points or len({p["imo"] for p in points if p["imo"]}) > 1:
            continue  # Multiple valid IMO identities under the same MMSI cannot be joined reliably.
        latest = points[-1]
        count = len(points)
        out["coverage"]["rows_retained"] += count
        first = points[0]["t"] if first is None else min(first, points[0]["t"])
        last = latest["t"] if last is None else max(last, latest["t"])
        seen = set()
        for p in points:
            ids = region_ids(p["lat"], p["lon"])
            region_counts.update(ids)
            for rid in ids:
                day = utc(p["t"])[:10]
                reg = regional[rid, day]
                reg["slots"] |= 1 << ((p["t"] % 86400) // 900)
                reg["ships"].add(key)
                reg["count"] += 1
            seen.update(ids)
        regions = region_ids(latest["lat"], latest["lon"])
        meta = {k: next((p[k] for p in reversed(points) if p[k] is not None), None) for k in METADATA}
        # Allocate a shared display budget; full-resolution tracks remain in local SQLite.
        pieces = list(chunks(points))[-8:]
        visible_count = sum(len(seg) for seg in pieces)
        paths = [trimmed_path(seg, max(2, int(MAX_PATH * len(seg) / visible_count))) for seg in pieces]
        out["vessels"].append(
            {
                **meta,
                **{k: latest[k] for k in ("mmsi", "lat", "lon", "sog_kn", "cog_deg", "heading_deg")},
                "timestamp": utc(latest["t"]),
                "positions": paths[-1],
                "segments": paths,
                "region_id": regions[0] if regions else None,
                "region_ids": sorted(seen),
                "point_count": count,
                "cargo": None,
                "quantity": None,
                "classification_evidence": "AIS tanker type; exact cargo unspecified",
            }
        )
        ev, tr, spans = observations(points, ports, daily)
        out["events"].extend(ev)
        out["shipping"].extend(tr)
        for pid, p, q, hours in spans:
            waits[pid].append((key, hours))
    if first is not None:
        out["coverage"].update(
            first=utc(first), last=utc(last), as_of=utc(last), status="Historical observations"
        )
    else:
        out["coverage"]["status"] = "No eligible historical civilian tanker observations"
    region_histories(out["regions"], regional)
    for region in out["regions"]:
        if region_counts[region["id"]]:
            region.update(coverage="Historical tanker observations", observations=region_counts[region["id"]])
    for e in out["events"]:
        ports[e["port_id"]]["calls"].append(e)
        day = daily[e["port_id"], e["evidence_known_at"][:10]]
        day[e["event"].lower() + "s"] += 1
        if e.get("dwell_hours") is not None:
            day["dwells"].append(e["dwell_hours"])
    for pid, port in ports.items():
        nearby = [v for (place, _), v in daily.items() if place == pid]
        if not nearby:
            continue
        ww = waits[pid]
        port.update(
            status="Partial historical observations",
            observed_vessels=len(set().union(*(v["ships"] for v in nearby))),
            arrivals=sum(v["arrivals"] for v in nearby),
            departures=sum(v["departures"] for v in nearby),
            waiting=len({k for k, _ in ww}) if ww else None,
            waiting_observed_vessels=len({k for k, _ in ww}) if ww else None,
            observed_wait_episodes=len(ww) if ww else None,
            mean_wait_hours=round(statistics.mean(h for _, h in ww), 3) if ww else None,
            median_wait_hours=round(statistics.median([h for _, h in ww]), 2) if ww else None,
        )
        dwells = [c["dwell_hours"] for c in port["calls"] if c["dwell_hours"] is not None]
        measured_visit(port, dwells)
        port["calls"].sort(key=lambda x: x["time"], reverse=True)
    out["daily"] = [
        dict(
            port_id=pid,
            date=day,
            observations=v["positions"],
            observed_vessels=len(v["ships"]),
            coverage_hours=v["slots"].bit_count() / 4,
            waiting_vessels=len(v["wait_ships"]) if v["wait_episodes"] else None,
            wait_episodes=v["wait_episodes"] or None,
            observed_wait_hours=round(sum(v["wait_seconds"]) / 3600, 3) if v["wait_seconds"] else None,
            mean_wait_hours=round(statistics.mean(v["wait_seconds"]) / 3600, 3) if v["wait_seconds"] else None,
            wait_duration_sample_count=len(v["wait_seconds"]) if v["wait_episodes"] else None,
            completed_visit_count=len(v["dwells"]),
            mean_dwell_hours=round(statistics.mean(v["dwells"]), 3) if v["dwells"] else None,
            arrivals=v["arrivals"],
            departures=v["departures"],
            available_at=source["available_at"],
            basis="Historical AIS geofences. Arrivals count on confirmation. Waits are a slow-approach proxy; hours use only that UTC day’s observed span per qualifying episode. Coverage_hours counts occupied 15-minute bins; receiver uptime unknown.",
        )
        for (pid, day), v in sorted(daily.items())
    ]
    out["coverage"]["port_metrics_version"] = 2
    out["vessels"].sort(key=lambda x: (-x["point_count"], x["mmsi"]))
    out["coverage"]["total_vessels"] = len(out["vessels"])
    out["vessels"] = out["vessels"][:MAX_SHOWN]
    out["events"].sort(key=lambda e: e["time"], reverse=True)
    return out


def reported_visit_statistics(result, records):
    # Old Portnet archives may still include both ends of the same source visit.
    # Neither matching vessel names nor nearby visits establishes a duration.
    starts = {
        (r["port_id"], r["port_call_id"]): epoch(r.get("time"))
        for r in records
        if r.get("event") == "Arrival" and r.get("port_call_id")
    }
    durations = defaultdict(dict)
    completed = {}
    for e in records:
        if e.get("event") != "Departure" or not e.get("port_call_id"):
            continue
        pid, call = e["port_id"], e["port_call_id"]
        hours = e.get("dwell_hours")
        a, b = starts.get((pid, call)), epoch(e.get("time"))
        if hours is None and a is not None and b is not None and b > a:
            hours = round((b - a) / 3600, 5)
        if hours is not None and hours > 0:
            completed[pid, call] = hours
            durations[pid, e["time"][:10]][call] = hours
            e["dwell_hours"] = hours
    for port in result["ports"]:
        pid = port["id"]
        if port.get("arrivals") is None and port.get("departures") is None:
            continue
        measured_visit(port, [h for (place, _), h in completed.items() if place == pid])
        for e in port.get("calls", []):
            if e.get("event") == "Departure" and (pid, e.get("port_call_id")) in completed:
                e["dwell_hours"] = completed[pid, e["port_call_id"]]
    for day in result["daily"]:
        hours = list(durations[day["port_id"], day["date"]].values())
        if records:
            measured_visit(day, hours)
    result["coverage"]["port_metrics_version"] = 2
    return result


def finnish_events(payloads, port_id, day, fetched, aggregate):
    """Keep actual port time, status, evidence only. Never persist raw responses."""
    port_name = PORT_BY_ID[port_id][1]
    by_call = {}
    for payload in payloads:
        if not isinstance(payload, dict) or not isinstance(payload.get("portCalls"), list):
            raise ValueError("Fintraffic returned an unexpected port-call response.")
        if len(payload["portCalls"]) >= 1000:
            raise ValueError("Fintraffic's answer is too large to verify this day.")
        for obj in payload["portCalls"]:
            if (
                obj.get("portToVisit") == port_id
                and obj.get("vesselTypeCode") in FIN_TYPES
                and obj.get("portCallId")
            ):
                by_call[obj["portCallId"]] = obj
    records = []
    vessels = set()
    for call_id, c in by_call.items():
        if NAVAL.match(label(c.get("vesselName")) or ""):
            continue
        identifier = ship_id(c.get("mmsi"))
        imo = str(c.get("imoLloyds") or "")
        identity = imo if re.fullmatch(r"[1-9][0-9]{6}", imo) else identifier
        for field, kind in (("ata", "Arrival"), ("atd", "Departure")):
            actual = [
                (epoch(a.get(field)), a) for a in c.get("portAreaDetails", []) if epoch(a.get(field)) is not None
            ]
            if not actual:
                continue
            # Multiple berth calls are one port visit. Use first actual arrival and last actual departure.
            stamp, area = (min if field == "ata" else max)(actual, key=lambda item: item[0])
            when = utc(stamp)
            if when[:10] != day:
                continue
            if identity:
                vessels.add(identity)
            pub = epoch(area.get(field + "Timestamp"))
            reported = label(area.get(field + "Source"))
            with_cargo = c.get("arrivalWithCargo") if field == "ata" else None
            dwell = None
            if kind == "Departure":
                arrival_times = [epoch(z.get("ata")) for z in c.get("portAreaDetails", [])]
                arrivals = [a for a in arrival_times if a is not None]
                if arrivals and min(arrivals) < stamp:
                    dwell = round((stamp - min(arrivals)) / 3600, 5)
            records.append(
                {
                    "port_id": port_id,
                    "port": port_name,
                    "region_id": "finland",
                    "mmsi": identifier,
                    "imo": identity if identity == imo else None,
                    "name": label(c.get("vesselName")),
                    "type": "Tanker",
                    "subtype": FIN_TYPES[c["vesselTypeCode"]],
                    "event": kind,
                    "time": when,
                    "confidence": "Source-reported actual",
                    "reported_at": utc(pub) if pub else None,
                    "evidence": "Portnet actual "
                    + field.upper()
                    + (" reported by " + reported if reported else "")
                    + ".",
                    "arrival_with_cargo": with_cargo if isinstance(with_cargo, bool) else None,
                    "cargo": None,
                    "quantity": None,
                    "port_call_id": str(call_id),
                    "wait_hours": None,
                    "dwell_hours": dwell,
                }
            )
    out = empty()
    out["coverage"].update(
        provider="Fintraffic / Digitraffic (Portnet)",
        region=port_name,
        source_url=FIN_URL,
        attribution="Source: Fintraffic / digitraffic.fi, licence CC BY 4.0. Velo selected tanker calls and counted actual timestamps.",
        license="CC BY 4.0",
        license_url="https://creativecommons.org/licenses/by/4.0/",
        first=day + "T00:00:00Z",
        last=day + "T23:59:59Z",
        as_of=day + "T23:59:59Z",
        available_at=fetched,
        status="Reported daily port totals" if aggregate else "Historical port reports",
        rows_scanned=len(by_call),
        rows_retained=len(records),
        total_vessels=len(vessels),
        truncated=False,
        notes="Counts reflect registered actual calls. No AIS positions, occupancy or cargo quantities. The latest 72 hours are published as aggregate counts only.",
    )
    a = sum(e["event"] == "Arrival" for e in records)
    d = len(records) - a
    p = next(p for p in out["ports"] if p["id"] == port_id)
    p.update(
        arrivals=a,
        departures=d,
        observed_vessels=len(vessels),
        status="Source-reported actuals",
        basis="Portnet actual timestamps",
        calls=[] if aggregate else sorted(records, key=lambda e: e["time"], reverse=True),
    )
    out["events"] = p["calls"]
    region = next(r for r in out["regions"] if r["id"] == "finland")
    region.update(coverage="Reporting port only", observations=len(records))
    if any(payload.get("portCalls") for payload in payloads):
        out["daily"] = [
            dict(
                port_id=port_id,
                date=day,
                observations=None,
                observed_vessels=len(vessels),
                arrivals=a,
                departures=d,
                available_at=fetched,
                basis="Actual timestamps reported to Portnet",
            )
        ]
    else:
        out["coverage"]["status"] = "No port calls returned; reporting coverage unverified"
        p.update(arrivals=None, departures=None, observed_vessels=None, status="Coverage unverified")
        region.update(coverage="No source records returned", observations=0)
    return reported_visit_statistics(out, records)


def public_day(port_id, day, clock):
    if port_id not in PORT_BY_ID or PORT_BY_ID[port_id][2] != "finland":
        raise ValueError("Choose a supported Finnish Portnet port.")
    start = datetime.combine(date.fromisoformat(day), datetime.min.time(), tzinfo=UTC)
    stop = start + timedelta(days=1)
    if start.year < 2014 or stop > clock:
        raise ValueError("Choose a completed UTC date from 2014 onward.")
    payloads = []
    for prefix in ("ata", "atd"):
        params = {
            "locode": port_id,
            prefix + "From": utc(start.timestamp()),
            prefix + "To": utc(stop.timestamp()),
        }
        request = urllib.request.Request(
            FIN_URL + "?" + urllib.parse.urlencode(params),
            headers={
                "Accept": "application/json",
                "Accept-Encoding": "gzip",
                "Digitraffic-User": "VeloTerminal/EnergyIntelligence",
                "User-Agent": "VeloTerminal-EnergyIntelligence/5.0",
            },
        )
        with urllib.request.urlopen(request, timeout=12) as response:
            if response.headers.get("Content-Encoding", "").lower() == "gzip":
                with gzip.GzipFile(fileobj=response) as gz:
                    body = gz.read(8 * 1024**2 + 1)
            else:
                body = response.read(8 * 1024**2 + 1)
            if len(body) > 8 * 1024**2:
                raise ValueError("Portnet response exceeded 8 MiB.")
            payloads.append(json.loads(body))
    return finnish_events(payloads, port_id, day, utc(clock.timestamp()), stop > clock - timedelta(hours=72))


def schema(db):
    db.execute(
        "CREATE TABLE IF NOT EXISTS energy_maritime_archive(id TEXT PRIMARY KEY, content TEXT NOT NULL, saved_at TEXT NOT NULL)"
    )
    db.execute(
        "CREATE TABLE IF NOT EXISTS energy_maritime_active(singleton INTEGER PRIMARY KEY CHECK(singleton=1), archive_id TEXT NOT NULL)"
    )
    db.execute(
        "CREATE TABLE IF NOT EXISTS energy_maritime_points(archive_id TEXT NOT NULL, mmsi TEXT NOT NULL, ts INTEGER NOT NULL, point TEXT NOT NULL, PRIMARY KEY(archive_id,mmsi,ts))"
    )
    db.execute("CREATE INDEX IF NOT EXISTS energy_maritime_time ON energy_maritime_points(archive_id, ts)")
    db.execute(
        "CREATE TABLE IF NOT EXISTS energy_maritime_days(archive_id TEXT NOT NULL,port TEXT NOT NULL,day TEXT NOT NULL,payload TEXT NOT NULL,PRIMARY KEY(archive_id,port,day))"
    )
    db.execute("CREATE INDEX IF NOT EXISTS energy_maritime_day_by_port ON energy_maritime_days(port,day)")
    db.execute(
        "CREATE TABLE IF NOT EXISTS energy_maritime_refresh(port TEXT NOT NULL, day TEXT NOT NULL, started INTEGER NOT NULL, PRIMARY KEY(port,day))"
    )


def registered_port_history(db, result):
    if "Fintraffic" not in (result["coverage"].get("provider") or "") or not result.get("daily"):
        return
    latest = result["daily"][0]
    port, day = latest["port_id"], latest["date"]
    earliest = (date.fromisoformat(day) - timedelta(days=365)).isoformat()
    other = db.execute(
        """SELECT payload FROM energy_maritime_days WHERE port=? AND day BETWEEN ? AND ?
                     AND (archive_id LIKE 'fintraffic:%' OR archive_id='example-portnet-20250501')""",
        (port, earliest, day),
    )
    days = {}
    for (raw,) in other:
        r = json.loads(raw)
        if r["date"] not in days or r["available_at"] >= days[r["date"]]["available_at"]:
            days[r["date"]] = r
    days[day] = latest
    region = next(r for r in result["regions"] if r["id"] == "finland")
    history = []
    for when, r in sorted(days.items()):
        cutoff = (date.fromisoformat(when) - timedelta(days=90)).isoformat()
        prior = [x["observed_vessels"] for x in history if x["date"] >= cutoff]
        median = statistics.median(prior) if len(prior) >= 3 else None
        n = r["observed_vessels"]
        history.append(
            dict(
                region_id="finland",
                port_id=port,
                date=when,
                observations=r["arrivals"] + r["departures"],
                observed_vessels=n,
                coverage_hours=24,
                matched_days=len(prior),
                baseline_vessels=median,
                deviation_vessels=n - median if median is not None else None,
                deviation_pct=round(100 * (n - median) / median, 2) if median else None,
                available_at=r["available_at"],
                method="Complete UTC-day queries of actual Portnet calls at the same port. Median of ≥3 previously retrieved days within 90 days. Operator reporting can be revised.",
            )
        )
    region.update(
        history=history,
        baseline_status="Matched daily port queries"
        if history[-1]["baseline_vessels"] is not None
        else "Insufficient earlier daily port queries",
        deviation_pct=history[-1]["deviation_pct"],
    )


def persist(db, archive_id, result, tracks=None, select=True):
    saved = utc(datetime.now(UTC).timestamp())
    with db:
        registered_port_history(db, result)
        db.execute(
            "INSERT OR REPLACE INTO energy_maritime_archive VALUES(?,?,?)",
            (archive_id, json.dumps(result, ensure_ascii=False, separators=(",", ":")), saved),
        )
        if tracks is not None:
            db.execute("DELETE FROM energy_maritime_points WHERE archive_id=?", (archive_id,))
            db.executemany(
                "INSERT INTO energy_maritime_points VALUES(?,?,?,?)",
                (
                    (archive_id, key, t, json.dumps(p, separators=(",", ":")))
                    for key, pts in tracks.items()
                    for t, p in pts.items()
                    if not p.get("conflict")
                ),
            )
        db.execute("DELETE FROM energy_maritime_days WHERE archive_id=?", (archive_id,))
        db.executemany(
            "INSERT INTO energy_maritime_days VALUES(?,?,?,?)",
            ((archive_id, row["port_id"], row["date"], json.dumps(row)) for row in result["daily"]),
        )
        if select:
            db.execute("INSERT OR REPLACE INTO energy_maritime_active VALUES(1,?)", (archive_id,))
    return result


def cached_archive(db, archive_id, content):
    snapshot = json.loads(content)
    if snapshot["coverage"].get("port_metrics_version") == 2:
        return snapshot
    if not archive_id.startswith(("csv:", "noaa:", "fintraffic:", "example-portnet")):
        return snapshot
    with db:
        if not db.in_transaction:
            db.execute("BEGIN IMMEDIATE")
        snapshot = json.loads(
            db.execute("SELECT content FROM energy_maritime_archive WHERE id=?", (archive_id,)).fetchone()[0]
        )
        if snapshot["coverage"].get("port_metrics_version") == 2:
            return snapshot
        if archive_id.startswith(("fintraffic:", "example-portnet")):
            if snapshot.get("events"):
                reported_visit_statistics(snapshot, snapshot["events"])
            else:
                # The old aggregate never retained paired actual timestamps.
                snapshot["coverage"]["port_metrics_version"] = 2
        else:
            coverage = snapshot["coverage"]
            tracks = defaultdict(dict)
            for mmsi, t, raw in db.execute(
                "SELECT mmsi,ts,point FROM energy_maritime_points WHERE archive_id=?", (archive_id,)
            ):
                tracks[mmsi][t] = json.loads(raw)
            if tracks and sum(len(pts) for pts in tracks.values()) == coverage.get("rows_retained"):
                snapshot = summarize(
                    tracks,
                    Counter(
                        rows_scanned=coverage.get("rows_scanned", 0), truncated=coverage.get("truncated", False)
                    ),
                    coverage.copy(),
                )
            else:
                # A rendered/decimated path cannot recover an approach wait or evidence score.
                for port in snapshot.get("ports", []):
                    dwells = [
                        e["dwell_hours"]
                        for e in port.get("calls", [])
                        if e.get("event") == "Departure" and e.get("dwell_hours") is not None
                    ]
                    if dwells:
                        measured_visit(port, dwells)
                snapshot["coverage"]["port_metrics_version"] = 2
        return persist(db, archive_id, snapshot, select=False)


def daily_export(db):
    active = db.execute(
        "SELECT id,content FROM energy_maritime_archive JOIN energy_maritime_active ON archive_id=id WHERE singleton=1"
    ).fetchone()
    if not active:
        return {"rows": [], "observations": []}
    archive, content = active
    snapshot = cached_archive(db, archive, content)
    coverage = snapshot["coverage"]
    rows = snapshot["daily"]
    # Imported footprints differ. Give each input its own series identity so sample counts
    # from unrelated geographic windows cannot appear as revisions of the same statistic.
    name = (
        "noaa_gulf_subset"
        if archive.startswith("noaa:")
        else "portnet"
        if archive.startswith(("fintraffic:", "example-portnet"))
        else "ais_" + archive.split(":")[-1][:12]
    )
    metric_units = {
        "arrivals": "reported calls" if name == "portnet" else "inferred arrivals",
        "departures": "reported calls" if name == "portnet" else "inferred departures",
        "observed_vessels": "vessels observed",
        "observations": "position reports",
        "waiting_vessels": "distinct tankers observed waiting",
        "wait_episodes": "observed wait episode-days",
        "wait_duration_sample_count": "measurable wait episode-days",
        "observed_wait_hours": "observed tanker-hours",
        "mean_wait_hours": "hours per measurable wait episode-day",
        "coverage_hours": "hours with eligible position reports",
        "completed_visit_count": "paired completed visits",
        "mean_dwell_hours": "hours per completed visit",
    }
    observations = []
    for row in rows[-1250:]:
        for metric, unit in metric_units.items():
            if row.get(metric) is None:
                continue
            observations.append(
                dict(
                    series_id=f"maritime.{name}.{row['port_id']}.{metric}",
                    period=row["date"],
                    value=row[metric],
                    unit=unit,
                    provider=coverage["provider"],
                    frequency="daily",
                    published_at=None,
                    available_at=row["available_at"],
                    known_point_in_time=False,
                    evidence=row["basis"].rstrip(". ") + ". " + coverage["notes"],
                    basis=row["basis"],
                    source_url=coverage.get("source_url"),
                )
            )
    for region in snapshot.get("regions", []):
        for r in region.get("history", []):
            registered = name == "portnet"
            footprint = name + "." + r["port_id"] if registered else name
            for metric, unit in (
                ("observed_vessels", "vessels observed"),
                ("observations", "reported port events" if registered else "position reports"),
                ("coverage_hours", "queried UTC hours" if registered else "hours with eligible reports"),
                ("deviation_pct", "percent versus matched history"),
            ):
                if r.get(metric) is not None:
                    observations.append(
                        dict(
                            series_id=f"maritime.{footprint}.region.{region['id']}.{metric}",
                            period=r["date"],
                            value=r[metric],
                            provider=coverage["provider"],
                            unit=unit,
                            frequency="daily",
                            published_at=None,
                            available_at=r.get("available_at") or coverage["available_at"],
                            known_point_in_time=False,
                            basis="Portnet actuals for one reporting port"
                            if registered
                            else "Observed tanker reports in the selected regional archive",
                            evidence=r["method"],
                            source_url=coverage.get("source_url"),
                        )
                    )
    observations.sort(key=lambda r: (r["period"], r["series_id"]))
    return {"rows": rows, "observations": observations[-5000:]}


def cargo_view(db, args, clock):
    # Use package-relative imports in tests and local imports in the bundled worker.
    if __package__:
        from . import cargo_evidence
    else:
        import cargo_evidence
    records = cargo_evidence.parse_file(args["path"], clock) if args.get("path") else {}
    with db:
        if not db.in_transaction:
            db.execute("BEGIN IMMEDIATE")
        db.execute("CREATE TABLE IF NOT EXISTS energy_maritime_cargo(key TEXT PRIMARY KEY, record TEXT NOT NULL)")
        existing = {k: json.loads(v) for k, v in db.execute("SELECT key,record FROM energy_maritime_cargo")}
        if len(existing.keys() | records.keys()) > 10_000:
            raise ValueError("Profile limit is 10,000 distinct cargo document lines.")
        if any(k in existing and existing[k] != r for k, r in records.items()):
            raise ValueError(
                "A saved document line has different values. Use an explicit revision or distinct document identifier."
            )
        db.executemany(
            "INSERT OR IGNORE INTO energy_maritime_cargo VALUES(?,?)",
            ((k, json.dumps(r)) for k, r in records.items()),
        )
        existing.update(records)
        if not existing:
            raise ValueError("Import historical cargo documents to open this view.")
        out = empty()
        routes = cargo_evidence.shipping_rows(existing.values())
        out["shipping"] = routes[:500]
        out["coverage"].update(
            provider="User-supplied custody documents",
            region="Documented ports",
            first=min(r["event_time"] for r in existing.values()),
            last=max(r["event_time"] for r in existing.values()),
            as_of=max(r["reported_at"] for r in existing.values()),
            available_at=utc(clock.timestamp()),
            status="Documentary cargo evidence",
            attribution="See the cited source on each document line.",
            license="Source-dependent",
            rows_scanned=len(existing),
            rows_retained=len(existing),
            total_vessels=len({x["imo"] or x["mmsi"] for x in existing.values()}),
            notes=f"{len(routes)} distinct document movements. The most recent 500 are displayed. Measures and conversion uncertainty come from the supplied documents.",
        )
        saved = db.execute("SELECT content FROM energy_maritime_archive WHERE id='cargo-evidence'").fetchone()
        previous_links = (
            {
                tuple(doc["key"] for doc in r["documents"]): r["movement_evidence"]
                for r in json.loads(saved[0])["shipping"]
                if "movement_evidence" in r
            }
            if saved
            else {}
        )
        prior = db.execute(
            "SELECT id,content FROM energy_maritime_archive JOIN energy_maritime_active ON archive_id=id WHERE singleton=1 AND id<>'cargo-evidence'"
        ).fetchone()
        movements = json.loads(prior[1]) if prior else None
        ais = movements["shipping"] if movements else []
        for row in out["shipping"]:
            link = previous_links.get(tuple(doc["key"] for doc in row["documents"]))
            if link:
                row["movement_evidence"] = link
            if not row["origin_id"] or not row["destination_id"]:
                continue
            for leg in ais:
                same = (row["mmsi"] and row["mmsi"] == leg.get("mmsi")) or (
                    row["imo"] and row["imo"] == leg.get("imo")
                )
                if not same or (row["origin_id"], row["destination_id"]) != (
                    leg.get("origin_id"),
                    leg.get("destination_id"),
                ):
                    continue
                departure, arrival = epoch(leg.get("departure")), epoch(leg.get("arrival"))
                if (
                    departure
                    and arrival
                    and abs(departure - epoch(row["loading_time"])) <= 86400
                    and abs(arrival - epoch(row["discharge_time"])) <= 86400
                ):
                    row["movement_evidence"] = dict(
                        archive_id=prior[0],
                        provider=movements["coverage"]["provider"],
                        departure=leg["departure"],
                        arrival=leg["arrival"],
                        evidence="Matching historical ports, vessel identity and custody dates.",
                        source_url=leg.get("source_url") or movements["coverage"].get("source_url"),
                    )
                    break
        return persist(db, "cargo-evidence", out)


def maritime_command(db, action, args):
    """Dispatch from the Energy Intelligence CLI; only maritime_fintraffic makes a network request."""
    schema(db)
    clock = datetime.now(UTC)
    if action in {"maritime", "maritime_view"}:
        row = db.execute(
            "SELECT id,content FROM energy_maritime_archive JOIN energy_maritime_active ON archive_id=id WHERE singleton=1"
        ).fetchone()
        return cached_archive(db, row[0], row[1]) if row else empty()
    if action in {"maritime_cargo_import", "maritime_cargo"}:
        if action == "maritime_cargo_import" and not args.get("path"):
            raise ValueError("Choose a cargo evidence CSV.")
        return cargo_view(db, args if action == "maritime_cargo_import" else {}, clock)
    if action == "maritime_daily":
        return daily_export(db)
    if action in {"maritime_fintraffic", "maritime_fintraffic_recent"}:
        day = str(args.get("date") or (clock.date() - timedelta(days=1)).isoformat())
        port = str(args.get("port") or "FISKV").upper()
        if port not in PORT_BY_ID or PORT_BY_ID[port][2] != "finland":
            raise ValueError("Choose a Finnish port.")
        date.fromisoformat(day)
        key = f"fintraffic:{port}:{day}"
        with db:
            claimed = db.execute(
                """INSERT INTO energy_maritime_refresh VALUES(?,?,?) ON CONFLICT(port,day) DO UPDATE
                SET started=excluded.started WHERE started<=excluded.started-120""",
                (port, day, int(clock.timestamp())),
            ).rowcount
        if not claimed:
            raise ValueError("This port and day were requested in the past two minutes.")
        result = public_day(port, day, clock)
        return persist(db, key, result)
    if action not in {"maritime_import", "maritime_archive"}:
        raise ValueError("Unknown maritime action.")
    sample = action == "maritime_archive"
    if sample and args.get("source") == "fintraffic":
        result = json.loads((ARCHIVES / "fintraffic_skoldvik_20250501.json").read_text(encoding="utf-8"))
        reported_visit_statistics(result, result["events"])
        return persist(db, "example-portnet-20250501", result)
    if sample and args.get("source") not in (None, "", "noaa"):
        raise ValueError("Unknown archive example.")
    path = ARCHIVES / "noaa_texas_20230101.csv.gz" if sample else Path(args.get("path") or "")
    tracks, stats, digest = read_archive(path, int((clock - timedelta(hours=72)).timestamp()))
    source = dict(
        provider="NOAA Marine Cadastre / USCG NAIS" if sample else "User-imported historical AIS",
        source_url=NOAA_URL if sample else None,
        region="Texas Gulf Coast" if sample else "Imported extent",
        attribution="NOAA Office for Coastal Management / USCG, Marine Cadastre; geographically filtered by Velo."
        if sample
        else "User-supplied CSV in Marine Cadastre format; publisher unverified.",
        license="CC0 1.0" if sample else "Verify original dataset licence",
        license_url="https://creativecommons.org/publicdomain/zero/1.0/" if sample else None,
        available_at="2023-05-30T16:51:51Z" if sample else utc(clock.timestamp()),
        notes="Sampled terrestrial reception. Positions do not prove cargo, congestion or a completed shipment. Vessel display is limited to the 100 most observed tracks; separate map segments preserve gaps.",
    )
    if not tracks:
        raise ValueError(
            "No eligible historical civilian tanker positions at least 72 hours old. The previous archive is still selected."
        )
    # If the same mixed-age CSV is imported later, newly eligible rows must be visible.
    key_hash = hashlib.sha256(digest.encode())
    for mmsi, points in sorted(tracks.items()):
        key_hash.update((mmsi + ":" + ",".join(str(t) for t in sorted(points))).encode())
    key = ("noaa:" if sample else "csv:") + key_hash.hexdigest()
    existing = db.execute("SELECT content FROM energy_maritime_archive WHERE id=?", (key,)).fetchone()
    if existing:
        with db:
            db.execute("INSERT OR REPLACE INTO energy_maritime_active VALUES(1,?)", (key,))
        return cached_archive(db, key, existing[0])
    return persist(db, key, summarize(tracks, stats, source), tracks)
