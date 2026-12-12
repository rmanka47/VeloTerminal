"""Profile-local filing and investment journal. Only an explicit SEC refresh uses the network."""

import argparse
from copy import deepcopy
import hashlib
import json
import re
import sqlite3
import sys
import time
import urllib.error
from datetime import date, datetime, timezone
from pathlib import Path
from urllib.parse import urlparse

# The isolated Windows runtime does not add script folders to the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

from filings import LABELS, STAGES, refresh, supplement_annual_filing, utc
from valuation import ASSUMPTION_METHOD, DEFAULTS, NAMES, SPECS, evaluate

SEED = Path(__file__).with_name("sec_annual_extracts.json")


def digest(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def insert_filing(db, f):
    # A correction creates a new version. The user's earlier valuation remains tied to its original inputs.
    fields = {k: v for k, v in f.items() if k not in ("received", "milestones")}
    fields = supplement_annual_filing(deepcopy(fields))
    key = digest(fields)
    db.execute(
        "INSERT OR IGNORE INTO filings VALUES(?,?,?,?,?,?,?)",
        (key, f["symbol"], f["accession"], f["period"], f["filed"], f["received"], json.dumps(fields)),
    )
    for milestone in f.get("milestones", []):
        db.execute(
            "INSERT OR IGNORE INTO public_events VALUES(?,?,?)",
            (f["accession"], digest(milestone), json.dumps(milestone)),
        )
    return key


def connect(path):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    db = sqlite3.connect(str(path), timeout=12)
    db.row_factory = sqlite3.Row
    db.execute("PRAGMA journal_mode=WAL")
    db.executescript("""
        CREATE TABLE IF NOT EXISTS filings(id TEXT PRIMARY KEY,symbol TEXT NOT NULL,accession TEXT NOT NULL,
            period TEXT NOT NULL,filed TEXT NOT NULL,received TEXT NOT NULL,body TEXT NOT NULL);
        CREATE INDEX IF NOT EXISTS issuer_annual ON filings(symbol,period DESC,filed DESC,received DESC);
        CREATE TABLE IF NOT EXISTS public_events(accession TEXT NOT NULL,id TEXT NOT NULL,body TEXT NOT NULL,
            PRIMARY KEY(accession,id));
        CREATE TABLE IF NOT EXISTS revisions(symbol TEXT NOT NULL,filing TEXT NOT NULL,version INTEGER NOT NULL,
            saved TEXT NOT NULL,body TEXT NOT NULL,PRIMARY KEY(symbol,filing,version));
        CREATE TABLE IF NOT EXISTS desk_meta(key TEXT PRIMARY KEY,value TEXT NOT NULL);
    """)
    with db:
        if not db.execute("SELECT 1 FROM desk_meta WHERE key='seed-v1'").fetchone():
            for f in json.loads(SEED.read_text(encoding="utf-8")):
                insert_filing(db, f)
            db.execute("INSERT OR IGNORE INTO desk_meta VALUES('seed-v1','1')")
    return db


def text_field(value, limit):
    if not isinstance(value, str) or len(value) > limit:
        raise ValueError("Text field is invalid or too long.")
    return value.strip()


def validate_plan(plan):
    if not isinstance(plan, dict):
        raise ValueError("Expected thesis and assumptions.")
    journal = {k: text_field(plan.get(k, ""), 12000) for k in ("thesis", "invalidates", "next_evidence")}
    ms = []
    if not isinstance(plan.get("milestones", []), list) or len(plan.get("milestones", [])) > 150:
        raise ValueError("Maximum 150 user milestones per filing.")
    for r in plan.get("milestones", []):
        if not isinstance(r, dict):
            raise ValueError("Invalid milestone.")
        row = {
            k: text_field(r.get(k, ""), 2000)
            for k in ("project", "stage", "evidence_date", "due", "source", "note")
        }
        if not any(v for k, v in row.items() if k != "stage"):
            continue
        if not row["project"] or row["stage"] not in STAGES:
            raise ValueError("Choose the project and stage for each milestone.")
        for k in ("evidence_date", "due"):
            if row[k]:
                date.fromisoformat(row[k])
        link = urlparse(row["source"])
        if row["source"] and (link.scheme != "https" or not link.hostname or link.username is not None):
            raise ValueError("Milestone sources must be HTTPS URLs without credentials.")
        if bool(row["source"]) != bool(row["evidence_date"]):
            raise ValueError("Documented milestones need both a source and its date.")
        if not row["source"] and not row["due"]:
            raise ValueError("For an open milestone, enter the next review date.")
        row["basis"] = "User-documented evidence" if row["source"] else "User tracking question"
        ms.append(row)
    ref = plan.get("reference")
    ref_asof = text_field(plan.get("reference_asof", ""), 80)
    basis = text_field(plan.get("reference_basis", "MANUAL"), 24)
    source = text_field(plan.get("reference_source", ""), 210)
    if basis not in ("MANUAL", "SCREEN", "WHAT_IF") or (source and basis != "SCREEN"):
        raise ValueError("Choose a dated reference or an explicitly hypothetical price.")
    if basis == "SCREEN" and (ref is None or not source):
        raise ValueError("Copied prices require an observed quote and its source.")
    if basis == "WHAT_IF":
        if ref_asof:
            raise ValueError("A what-if price cannot have a market observation timestamp.")
    elif ref is not None:
        try:
            dt = datetime.fromisoformat(ref_asof.replace("Z", "+00:00"))
        except ValueError:
            raise ValueError("Enter an ISO timestamp with timezone for the reference price.") from None
        if not dt.tzinfo:
            raise ValueError("Reference price timestamp requires a timezone.")
        if dt > datetime.now(timezone.utc):
            raise ValueError("Reference price timestamp cannot be in the future.")
    elif ref_asof:
        raise ValueError("Enter a reference price or clear its timestamp.")
    o = plan.get("overrides", {})
    if not isinstance(o, dict) or set(o) - {"revenue", "debt", "cash", "shares"}:
        raise ValueError("Unknown valuation override.")
    return dict(
        journal,
        scenarios=plan["scenarios"],
        overrides=o,
        reference=ref,
        reference_asof=ref_asof,
        reference_basis=basis,
        reference_source=source,
        milestones=ms,
    )


def default_plan():
    return {
        "scenarios": deepcopy(DEFAULTS),
        "overrides": {},
        "thesis": "",
        "invalidates": "",
        "next_evidence": "",
        "milestones": [],
        "reference": None,
        "reference_asof": "",
        "reference_basis": "MANUAL",
        "reference_source": "",
    }


def fmt(v):
    return "Unavailable" if v is None else f"{v:,.4f}".rstrip("0").rstrip(".")


def memo(f, plan, vals, events):
    lines = [
        f"# {f['symbol']} investment research memorandum",
        "",
        f"Prepared {utc()} · INVESTMENT RESEARCH · HISTORICAL SEC EDGAR · Session N/A",
        "",
        f"{f['name']} · {f['form']} filed {f['filed']} · reporting period ended {f['period']}",
        "",
        f"Accession [{f['accession']}]({f['document']}) · [SEC Companyfacts]({f['source']}) · retrieved {f['received']}",
        "",
        "## Filed financial evidence",
        "",
    ]
    for key, label in LABELS.items():
        r = f["metrics"].get(key)
        if r:
            period = f"{r['start']} to {r['end']}" if r.get("start") else f"as of {r['end']}"
            lines.append(
                f"- {label} — {fmt(r['value'])} {r['unit']} ({r['basis']}, {period}, {r['label']}, {', '.join(r['tags'])}, filings {', '.join(r['filings'])})"
            )
        else:
            lines.append(f"- {label} — unavailable in supported consolidated facts.")
    if f.get("filing_note"):
        lines.extend(["", f"**Filing context and analyst caution** — {f['filing_note']}"])
    lines.extend(
        [
            "",
            "## Investment journal",
            "",
            f"**Thesis** — {plan['thesis'] or 'Unwritten'}",
            "",
            f"**Invalidation** — {plan['invalidates'] or 'Unwritten'}",
            "",
            f"**Next evidence** — {plan['next_evidence'] or 'Unwritten'}",
            "",
            "## Milestones",
            "",
        ]
    )
    if not events and not plan["milestones"]:
        lines.append("No milestone evidence recorded for this filing.")
    for r in [*events, *plan["milestones"]]:
        lines.append(
            f"- {r['project']} · {r['stage']} · {r['basis']} · {r['note']} · Evidence {r['evidence_date'] or 'unavailable'} {r['source']} · Review {r['due'] or 'unscheduled'}"
        )
    lines.extend(
        [
            "",
            "## My assumptions and valuation",
            "",
            ASSUMPTION_METHOD,
            "",
            (
                f"HYPOTHETICAL price assumption (USD/share) {fmt(plan['reference'])} · No market observation"
                if plan.get("reference_basis") == "WHAT_IF"
                else f"Copied Equity Research price (USD/share) {fmt(plan['reference'])} · {plan['reference_asof']} · {plan['reference_source']}"
                if plan.get("reference_basis") == "SCREEN"
                else f"User reference price (USD/share) {fmt(plan['reference'])} · {plan['reference_asof'] or 'No dated reference entered'}"
            ),
            "",
            f"User overrides in USD millions or millions of shares — {json.dumps(plan['overrides'], sort_keys=True) if plan['overrides'] else 'None'}",
            "",
        ]
    )
    for name, scenario, r in zip(NAMES, plan["scenarios"], vals):

        def percent(key):
            return fmt(r[key]) + "%" if r.get(key) is not None else "Unavailable"

        lines.extend(
            [
                f"### {name} · {fmt(r.get('value'))} USD/share",
                "",
                f"Raw equity per share {fmt(r.get('residual'))} USD · Change to reference {percent('upside')} · Implied revenue growth {percent('implied_growth')}",
                "",
            ]
        )
        if r["reason"]:
            lines.extend([r["reason"], ""])
        lines.extend([", ".join(f"{SPECS[k][0]} = {scenario[k]:g}" for k in SPECS), ""])
    lines.extend(
        [
            "",
            "Consensus estimates are unavailable in this filing workflow. This memo contains public filing data and explicit user/model assumptions.",
        ]
    )
    return "\n".join(lines) + "\n"


def dispatch(db, q):
    symbol = str(q.get("symbol", "")).strip().upper()
    if not re.fullmatch(r"[A-Z0-9][A-Z0-9.-]{0,14}", symbol):
        raise ValueError("Choose a listed US stock ticker.")
    action = q["action"]
    if action == "refresh":
        now = time.time()
        with db:
            db.execute("BEGIN IMMEDIATE")
            last = db.execute("SELECT value FROM desk_meta WHERE key='sec-next'").fetchone()
            if last and float(last[0]) > now:
                raise ValueError("SEC refresh cooldown active. Previously saved filings remain available.")
            db.execute("INSERT OR REPLACE INTO desk_meta VALUES('sec-next',?)", (str(now + 90),))
        try:
            filings = refresh(symbol, q.get("contact", ""))
        except urllib.error.HTTPError as exc:
            exc.close()
            if exc.code in (403, 429):
                with db:
                    db.execute("INSERT OR REPLACE INTO desk_meta VALUES('sec-next',?)", (str(now + 600),))
            raise ValueError(
                f"SEC returned HTTP {exc.code}. Existing filings retained. Retry later."
            ) from None
        with db:
            for f in filings:
                insert_filing(db, f)
    elif action not in {"view", "calculate", "save", "memo"}:
        raise ValueError("Unknown investment research action.")
    filings = [
        dict(r)
        for r in db.execute(
            "SELECT id,period,filed,accession,received FROM filings WHERE symbol=? ORDER BY period DESC,filed DESC,received DESC",
            (symbol,),
        )
    ]
    key = q.get("filing") or (filings[0]["id"] if filings else "")
    if not key:
        if action not in ("view", "refresh"):
            raise ValueError("Select a supported filing before saving or valuing this company.")
        return {
            "symbol": symbol,
            "filings": [],
            "message": "No saved annual filing for this issuer. Fetch SEC filings to research a supported US issuer.",
        }
    r = db.execute("SELECT body,received FROM filings WHERE id=? AND symbol=?", (key, symbol)).fetchone()
    if not r:
        raise ValueError("Selected filing does not match the company.")
    f = json.loads(r["body"])
    f["received"] = r["received"]
    events = [
        json.loads(r[0])
        for r in db.execute("SELECT body FROM public_events WHERE accession=? ORDER BY id", (f["accession"],))
    ]
    existing = db.execute(
        "SELECT version,body FROM revisions WHERE symbol=? AND filing=? ORDER BY version DESC LIMIT 1",
        (symbol, key),
    ).fetchone()
    version = existing["version"] if existing else 0
    plan = json.loads(existing["body"]) if existing else default_plan()
    if action in ("calculate", "save", "memo"):
        plan = validate_plan(q["plan"])
    vals = evaluate(f["metrics"], plan["scenarios"], plan["overrides"], plan["reference"])
    if action == "calculate":
        return {"valuations": vals}
    if action == "memo":
        return {"memo": memo(f, plan, vals, events)}
    if action == "save":
        if any(r["reason"].startswith(("Terminal", "Equity funding", "Delay requires")) for r in vals):
            raise ValueError("Correct invalid case assumptions before saving.")
        with db:
            db.execute("BEGIN IMMEDIATE")
            current = db.execute(
                "SELECT coalesce(max(version),0) FROM revisions WHERE symbol=? AND filing=?", (symbol, key)
            ).fetchone()[0]
            if current != q.get("version"):
                raise ValueError("Another window saved a newer revision. Reload the filing before saving.")
            version = current + 1
            db.execute(
                "INSERT INTO revisions VALUES(?,?,?,?,?)",
                (symbol, key, version, utc(), json.dumps(plan, allow_nan=False)),
            )
    history = [
        dict(r)
        for r in db.execute(
            "SELECT version,saved,body FROM revisions WHERE symbol=? AND filing=? ORDER BY version DESC LIMIT 30",
            (symbol, key),
        )
    ]
    for r in history:
        draft = json.loads(r.pop("body"))
        r.update(
            thesis=draft["thesis"], invalidates=draft["invalidates"], next_evidence=draft["next_evidence"]
        )
    return dict(
        symbol=symbol,
        filings=filings,
        filing=key,
        report=f,
        labels=LABELS,
        plan=plan,
        events=events,
        valuations=vals,
        version=version,
        stages=STAGES,
        specs=SPECS,
        method=ASSUMPTION_METHOD,
        history=history,
    )


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--db", required=True)
    args = p.parse_args()
    db = None
    try:
        q = json.loads(sys.stdin.buffer.read(2 * 1024 * 1024))
        db = connect(args.db)
        print(json.dumps(dispatch(db, q), allow_nan=False))
    except (UnicodeError, OSError):
        print(
            json.dumps(
                {
                    "research_error": "Unable to read the filing source or local store. Existing filings retained."
                }
            )
        )
    except (ValueError, KeyError, TypeError, sqlite3.Error, OverflowError) as e:
        print(json.dumps({"research_error": str(e)[:400]}))
    finally:
        if db:
            db.close()
