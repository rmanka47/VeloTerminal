"""Normalize annual consolidated SEC Companyfacts against their own EDGAR accessions."""

import json
import math
import re
import time
import urllib.parse
import urllib.request
from datetime import date, datetime, timezone
from pathlib import Path

TICKERS = {"BWXT": 1486957, "GEV": 1996810, "OKLO": 1849056, "SMR": 1822966}
FACTS = "https://data.sec.gov/api/xbrl/companyfacts/CIK{:010d}.json"
SUBMISSIONS = "https://data.sec.gov/submissions/CIK{:010d}.json"
METRICS = {
    "revenue": (
        "Revenue",
        ["RevenueFromContractWithCustomerExcludingAssessedTax", "Revenues", "SalesRevenueNet"],
        "flow",
    ),
    "cfo": ("Operating cash flow", ["NetCashProvidedByUsedInOperatingActivities"], "flow"),
    "capex": (
        "Capital expenditure",
        ["PaymentsToAcquirePropertyPlantAndEquipment", "PaymentsToAcquireProductiveAssets"],
        "flow",
    ),
    "cash": ("Cash and equivalents", ["CashAndCashEquivalentsAtCarryingValue"], "stock"),
    "debt_current": (
        "Current long-term debt",
        ["LongTermDebtCurrent", "LongTermDebtAndFinanceLeaseObligationsCurrent"],
        "stock",
    ),
    "debt_long": (
        "Noncurrent borrowings",
        ["LongTermDebtNoncurrent", "LongTermDebtAndFinanceLeaseObligationsNoncurrent"],
        "stock",
    ),
    "short_borrowings": ("Short-term borrowings", ["ShortTermBorrowings"], "stock"),
    "shares": (
        "Common shares outstanding",
        ["CommonStockSharesOutstanding", "EntityCommonStockSharesOutstanding"],
        "shares",
    ),
}
LABELS = dict((k, v[0]) for k, v in METRICS.items())
LABELS.update(fcf="Free cash flow", debt="Reported borrowings", share_change="Share count change")
STAGES = [
    "Announcement",
    "Design approval",
    "Site approval / permit",
    "Binding order",
    "Final investment decision",
    "Funded construction",
    "Commercial operation",
    "Corporate event",
]


# Issuer text checked against the primary annual documents. Never roll these
# disclosures into another reporting period, amendment or similarly named issuer.
def supplement_annual_filing(filing):
    if filing.get("form") != "10-K" or filing.get("period") != "2025-12-31":
        return filing
    key = filing["symbol"], filing["accession"], filing["filed"]
    if key == ("SMR", "0001822966-26-000018", "2026-02-26"):
        filing["metrics"].setdefault(
            "debt",
            {
                "value": 0,
                "unit": "USD",
                "end": filing["period"],
                "start": None,
                "label": "Issuer explicitly reports no debt in its December 31 liquidity discussion. Other liabilities remain.",
                "basis": "10-K TEXT",
                "tags": ["Item 7 · Liquidity"],
                "filings": [filing["accession"]],
            },
        )
        filing["filing_note"] = (
            "10-K, consolidated balance sheets · Class A increased from 122,842,474 to 318,480,601 shares and "
            "Class B fell from 154,254,663 to 19,413,185 between Dec 2024 and Dec 2025. "
            "Review the related LLC units and exchanges before entering an economic share count. "
            "Class A growth alone can overstate dilution."
        )
    elif key == ("GEV", "0001996810-26-000015", "2026-01-29"):
        filing["filing_note"] = (
            "10-K, Note 14 · Short-term borrowings were $63 million. Finance lease liabilities and other long-term "
            "borrowings were $265 million combined. Check current lease classifications before estimating total debt. "
            "The model leaves that input open."
        )
    elif key == ("OKLO", "0001628280-26-018698", "2026-03-17"):
        filing["filing_note"] = (
            "10-K, income taxes and balance sheet · Oklo reports no revenue yet from powerhouse electricity or "
            "radioisotope sales. Marketable debt securities are assets. Check liabilities separately and supply "
            "a launch revenue assumption before modeling a delay."
        )
    return filing


def utc():
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


def usable_fact(companyfacts, names, kind, accn, end, filed):
    unit = "shares" if kind == "shares" else "USD"
    for tag in names:
        ns = "dei" if tag == "EntityCommonStockSharesOutstanding" else "us-gaap"
        data = companyfacts.get("facts", {}).get(ns, {}).get(tag, {})
        valid = []
        for r in data.get("units", {}).get(unit, []):
            if r.get("accn") != accn or r.get("filed") != filed or r.get("form") not in ("10-K", "10-K/A"):
                continue
            stop, start = r.get("end", ""), r.get("start")
            if tag == "EntityCommonStockSharesOutstanding":
                if not end <= stop <= filed:
                    continue
            elif stop != end:
                continue
            if kind == "flow":
                if not start or not 345 <= (date.fromisoformat(stop) - date.fromisoformat(start)).days <= 380:
                    continue
            elif start:
                continue
            if (
                isinstance(r.get("val"), (float, int))
                and not isinstance(r["val"], bool)
                and math.isfinite(r["val"])
            ):
                valid.append((stop, start, r["val"]))
        if valid:
            latest = sorted(valid)[-1]
            if len({v[2] for v in valid if v[:2] == latest[:2]}) != 1:
                continue
            return {
                "label": data.get("label", tag),
                "value": latest[2],
                "unit": unit,
                "start": latest[1],
                "end": latest[0],
                "basis": "REPORTED",
                "tags": [f"{ns}:{tag}"],
                "filings": [accn],
            }
    return None


def calculated(label, value, unit, operands):
    return {
        "label": label,
        "value": value,
        "unit": unit,
        "end": max(f["end"] for f in operands),
        "start": min((f["start"] for f in operands if f.get("start")), default=None),
        "basis": "DERIVED",
        "tags": list(dict.fromkeys(t for f in operands for t in f["tags"])),
        "filings": list(dict.fromkeys(a for f in operands for a in f["filings"])),
    }


def normalize(symbol, companyfacts, submissions, received):
    cik = int(submissions["cik"])
    if cik != int(companyfacts["cik"]) or symbol not in submissions.get("tickers", []):
        raise ValueError("EDGAR filing identity does not match the selected US ticker.")
    recent = submissions["filings"]["recent"]
    rows = []
    fields = ["form", "accessionNumber", "reportDate", "filingDate", "primaryDocument"]
    for form, acc, period, filed, document in zip(*(recent[k] for k in fields), strict=True):
        if form not in ("10-K", "10-K/A") or not period or not re.fullmatch(r"\d{10}-\d{2}-\d{6}", acc):
            continue
        if "/" in document or not document.lower().endswith((".htm", ".html")):
            continue
        entry = {
            "symbol": symbol,
            "cik": cik,
            "name": submissions["name"],
            "accession": acc,
            "form": form,
            "period": period,
            "filed": filed,
            "received": received,
            "document": f"https://www.sec.gov/Archives/edgar/data/{cik}/{acc.replace('-', '')}/{urllib.parse.quote(document)}",
            "source": FACTS.format(cik),
            "metrics": {},
            "milestones": [],
        }
        m = entry["metrics"]
        for key, (_, tags, kind) in METRICS.items():
            f = usable_fact(companyfacts, tags, kind, acc, period, filed)
            if f:
                m[key] = f
        if not (m.keys() - {"shares"}):  # a cover-page share count alone cannot stand in for an annual filing
            continue
        if "cash" not in m:
            # GEV combines restricted and unrestricted cash on its balance sheet.
            # Only bridge to spendable cash if both dated, consolidated inputs exist.
            def at_period_end(tag):
                return usable_fact(companyfacts, [tag], "stock", acc, period, filed)

            total = at_period_end("CashCashEquivalentsRestrictedCashAndRestrictedCashEquivalents")
            restricted = at_period_end("RestrictedCash")
            if total and restricted and total["value"] >= restricted["value"] >= 0:
                m["cash"] = calculated(
                    "Combined cash less restricted cash",
                    total["value"] - restricted["value"],
                    "USD",
                    [total, restricted],
                )
        if "cfo" in m and "capex" in m and m["cfo"]["start"] == m["capex"]["start"]:
            m["fcf"] = calculated(
                "Operating cash flow less capital expenditures",
                m["cfo"]["value"] - m["capex"]["value"],
                "USD",
                [m["cfo"], m["capex"]],
            )
        if "debt_current" in m and "debt_long" in m:
            components = [m[k] for k in ("debt_current", "debt_long", "short_borrowings") if k in m]
            m["debt"] = calculated(
                "Reported current + noncurrent borrowings; review lease and financing disclosures",
                sum(r["value"] for r in components),
                "USD",
                components,
            )
        rows.append(entry)
    rows.sort(key=lambda r: (r["period"], r["filed"], r["accession"]))
    for r in rows:
        m = r["metrics"]
        prior = [
            p
            for p in rows
            if 345 <= (date.fromisoformat(r["period"]) - date.fromisoformat(p["period"])).days <= 380
            and p["filed"] <= r["filed"]
            and "shares" in p["metrics"]
        ]
        if prior and "shares" in m:
            old, new = prior[-1]["metrics"]["shares"], m["shares"]
            if old["tags"] == new["tags"] and old["value"] > 0:
                m["share_change"] = calculated(
                    "Change from prior annual filing share count",
                    100 * (new["value"] / old["value"] - 1),
                    "%",
                    [old, new],
                )
                m["share_change"]["start"] = old["end"]
    return rows


def fetch_json(url, identity):
    req = urllib.request.Request(url, headers={"User-Agent": identity, "Accept": "application/json"})
    with urllib.request.urlopen(req, timeout=25) as response:
        data = response.read(36 * 1024 * 1024 + 1)
    if len(data) > 36 * 1024 * 1024:
        raise ValueError("SEC response exceeds 36 MiB.")
    return json.loads(data)


def refresh(symbol, identity):
    import sys

    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    from velo_sec_identity import resolve_sec_identity

    ua = resolve_sec_identity(identity)
    cik = TICKERS.get(symbol)
    if not cik:
        listed = fetch_json("https://www.sec.gov/files/company_tickers.json", ua)
        cik = next((int(v["cik_str"]) for v in listed.values() if v["ticker"] == symbol), None)
        if not cik:
            raise ValueError("US ticker absent from the SEC directory.")
        time.sleep(0.25)
    submissions = fetch_json(SUBMISSIONS.format(cik), ua)
    time.sleep(0.25)
    facts = fetch_json(FACTS.format(cik), ua)
    rows = normalize(symbol, facts, submissions, utc())
    if not rows:
        raise ValueError("No supported consolidated annual facts were returned. Existing filings retained.")
    return rows
