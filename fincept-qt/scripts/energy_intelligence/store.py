"""Versioned local energy observations. All times are UTC. Uses Python's SQLite."""

import csv
import math
import sqlite3
from contextlib import nullcontext
from datetime import date, datetime, timedelta, timezone
from pathlib import Path

UTC = timezone.utc
SCHEMA = 3


def now():
    return datetime.now(UTC).isoformat(timespec="seconds").replace("+00:00", "Z")


def utc_stamp(value):
    d = datetime.fromisoformat(str(value).replace("Z", "+00:00"))
    if d.tzinfo is None:
        raise ValueError("Time must include a timezone or Z.")
    return d.astimezone(UTC).isoformat(timespec="seconds").replace("+00:00", "Z")


def connect(path):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    db = sqlite3.connect(path, timeout=15)
    db.row_factory = sqlite3.Row
    db.execute("PRAGMA busy_timeout=15000")
    db.execute("PRAGMA journal_mode=WAL")
    db.execute("PRAGMA foreign_keys=ON")
    version = db.execute("PRAGMA user_version").fetchone()[0]
    if version > SCHEMA:
        db.close()
        raise ValueError("This energy database requires a newer Velo version.")
    if version == 0:
        db.executescript("""
        BEGIN IMMEDIATE;
        CREATE TABLE IF NOT EXISTS observations(
          series_id TEXT NOT NULL,period TEXT NOT NULL,value REAL NOT NULL,unit TEXT NOT NULL,
          provider TEXT NOT NULL,published_at TEXT,ingested_at TEXT NOT NULL,available_at TEXT NOT NULL,
          frequency TEXT NOT NULL,evidence TEXT NOT NULL, basis TEXT NOT NULL,
          PRIMARY KEY(series_id,period,available_at));
        CREATE INDEX IF NOT EXISTS obs_vintage ON observations(series_id,available_at,period);
        CREATE TABLE IF NOT EXISTS health(source TEXT PRIMARY KEY,last_try TEXT,last_ok TEXT,
          next_try TEXT,error TEXT NOT NULL DEFAULT '',count INTEGER NOT NULL DEFAULT 0);
        CREATE TABLE IF NOT EXISTS settings(name TEXT PRIMARY KEY,value TEXT NOT NULL);
        CREATE TABLE IF NOT EXISTS rules(id INTEGER PRIMARY KEY,series_id TEXT NOT NULL,metric TEXT NOT NULL,
          op TEXT NOT NULL,threshold REAL NOT NULL,cooldown INTEGER NOT NULL,notify INTEGER NOT NULL,
          enabled INTEGER NOT NULL DEFAULT 1);
        CREATE TABLE IF NOT EXISTS alerts(id INTEGER PRIMARY KEY,rule_id INTEGER NOT NULL,series_id TEXT NOT NULL,
          period TEXT NOT NULL,available_at TEXT NOT NULL,detected_at TEXT NOT NULL,source TEXT NOT NULL,
          evidence TEXT NOT NULL,notified INTEGER NOT NULL DEFAULT 0, UNIQUE(rule_id,period,available_at));
        PRAGMA user_version=1;
        COMMIT;
        """)
    if version < 2:
        db.executescript("""
        BEGIN IMMEDIATE;
        CREATE TABLE IF NOT EXISTS alert_cursor(rule_id INTEGER PRIMARY KEY, period TEXT NOT NULL,
            available_at TEXT NOT NULL, detected_at TEXT NOT NULL);
        INSERT OR IGNORE INTO alert_cursor SELECT rule_id,period,available_at,detected_at
            FROM alerts WHERE id IN (SELECT max(id) FROM alerts GROUP BY rule_id);
        PRAGMA user_version=2;
        COMMIT;
        """)
    if version < 3:
        db.executescript("""
        BEGIN IMMEDIATE;
        CREATE TABLE IF NOT EXISTS observation_provenance(series_id TEXT NOT NULL,period TEXT NOT NULL,
            available_at TEXT NOT NULL,release_date TEXT,provider_updated_at TEXT,source_asof TEXT,
            PRIMARY KEY(series_id,period,available_at),
            FOREIGN KEY(series_id,period,available_at) REFERENCES observations(series_id,period,available_at));
        PRAGMA user_version=3;
        COMMIT;
        """)
    return db


def ingest(db, observations, at=None, evidence="", archived=False, snapshot_at=None, *, in_transaction=False):
    """Store changed observations atomically. A download of revised history is known on receipt."""
    at = utc_stamp(at or now())
    changed = 0
    identities = {}
    if in_transaction and not db.in_transaction:
        raise ValueError("An active transaction is required.")
    with nullcontext() if in_transaction else db:
        if not in_transaction:
            db.execute("BEGIN IMMEDIATE")
        for r in observations:
            key = str(r["series_id"]).strip()
            period = date.fromisoformat(r["period"]).isoformat()
            if not key or len(key) > 160 or period > at[:10]:
                raise ValueError("Invalid series or observation period.")
            if key not in identities:
                original = db.execute(
                    "SELECT provider,unit,frequency FROM observations WHERE series_id=? LIMIT 1", (key,)
                ).fetchone()
                identities[key] = tuple(original) if original else (r["provider"], r["unit"], r["frequency"])
            if identities[key] != (r["provider"], r["unit"], r["frequency"]):
                raise ValueError("The source, units and frequency must remain consistent under one series ID.")
            val = float(r["value"])
            if not math.isfinite(val) or not str(r["provider"]).strip() or not str(r["unit"]).strip():
                raise ValueError("Observation must have a finite value, units and source.")
            pub = utc_stamp(r["published_at"]) if r.get("published_at") else None
            src = str(r.get("evidence") or evidence).strip()
            if pub and (pub > at or pub[:10] < period):
                raise ValueError("Release time falls outside the observation-to-ingestion window.")
            bound = (
                utc_stamp(r["available_at"])
                if archived and r.get("known_point_in_time") and r.get("available_at")
                else pub
            )
            if bound and (bound > at or bound[:10] < period or (pub and pub > bound)):
                raise ValueError("Invalid public availability bound.")
            if archived and (not bound or not src):
                raise ValueError("An original publication timestamp and evidence are required for a vintage.")
            known = bound if archived else utc_stamp(snapshot_at) if snapshot_at else at
            if known > at or known[:10] < period:
                raise ValueError("Snapshot availability falls outside the observation window.")
            basis = (
                ("release archive" if pub else "archive · conservative next-day bound")
                if archived
                else ("bundled snapshot receipt" if snapshot_at else "first observed locally")
            )
            prev = db.execute(
                """SELECT * FROM observations WHERE series_id=? AND period=? AND
                                available_at<=? ORDER BY available_at DESC LIMIT 1""",
                (key, period, known),
            ).fetchone()
            if prev and (prev["unit"], prev["provider"]) != (r["unit"], r["provider"]):
                raise ValueError("Units or source changed under the same series ID.")
            provenance = (r.get("release_date"), r.get("provider_last_modified"), r.get("source_asof"))
            if prev and prev["value"] == val:
                if prev["available_at"] == known and any(provenance):
                    db.execute(
                        "INSERT OR IGNORE INTO observation_provenance VALUES(?,?,?,?,?,?)",
                        (key, period, known, *provenance),
                    )
                continue
            if prev and prev["available_at"] == known:
                raise ValueError("Conflicting values for the same release time.")
            db.execute(
                "INSERT INTO observations VALUES (?,?,?,?,?,?,?,?,?,?,?)",
                (key, period, val, r["unit"], r["provider"], pub, at, known, r["frequency"], src, basis),
            )
            if any(provenance):
                db.execute(
                    "INSERT INTO observation_provenance VALUES(?,?,?,?,?,?)", (key, period, known, *provenance)
                )
            changed += 1
    return changed


def history(db, series, as_of=None, vintages=False):
    cutoff = utc_stamp(as_of or now())
    rows = [
        dict(r)
        for r in db.execute(
            """SELECT o.*, p.release_date, p.provider_updated_at, p.source_asof FROM observations o
               LEFT JOIN observation_provenance p USING(series_id,period,available_at)
               WHERE o.series_id=? AND o.available_at<=? ORDER BY o.period,o.available_at""",
            (series, cutoff),
        )
    ]
    if vintages:
        return rows
    return list({r["period"]: r for r in rows}.values())


def latest(db):
    return [
        dict(r)
        for r in db.execute("""SELECT * FROM (SELECT *,row_number() OVER (
       PARTITION BY series_id ORDER BY period DESC,available_at DESC) AS rn FROM observations) WHERE rn=1
       ORDER BY series_id""")
    ]


def import_vintages(db, path):
    path = Path(path)
    if path.stat().st_size > 32 * 1024 * 1024:
        raise ValueError("Vintage CSV exceeds 32 MiB.")
    with path.open(encoding="utf-8-sig", newline="") as file:
        reader = csv.DictReader(file)
        required = {"series_id", "period", "value", "unit", "frequency", "provider", "published_at", "evidence"}
        if not required.issubset(reader.fieldnames or []):
            raise ValueError("Required vintage CSV headers: " + ", ".join(sorted(required)))
        data = []
        for row in reader:
            if "stlouisfed.org" in row["evidence"].lower() or row["provider"].strip().lower() in (
                "fred",
                "alfred",
            ):
                raise ValueError(
                    "Use the transient FRED viewer. Import original agency files with their own terms."
                )
            data.append(row)
            if len(data) > 100000:
                raise ValueError("Split files larger than 100,000 records.")
    if not data or len(data) > 100_000:
        raise ValueError("Choose a CSV with 1–100,000 original release records.")
    return ingest(db, sorted(data, key=lambda r: utc_stamp(r["published_at"])), archived=True)


def claim(db, source, seconds):
    """A single worker may refresh this series. Interrupted refreshes expire."""
    at = now()
    with db:
        db.execute("BEGIN IMMEDIATE")
        previous = db.execute("SELECT next_try FROM health WHERE source=?", (source,)).fetchone()
        if previous and previous[0] and previous[0] > at:
            return False
        until = (
            (datetime.now(UTC) + timedelta(seconds=seconds))
            .isoformat(timespec="seconds")
            .replace("+00:00", "Z")
        )
        db.execute(
            """INSERT INTO health(source,last_try,next_try) VALUES(?,?,?)
         ON CONFLICT(source) DO UPDATE SET last_try=excluded.last_try,next_try=excluded.next_try""",
            (source, at, until),
        )
    return True


def record_health(db, source, seconds, count, error=""):
    at = now()
    until = (
        (datetime.now(UTC) + timedelta(seconds=seconds)).isoformat(timespec="seconds").replace("+00:00", "Z")
    )
    with db:
        if error:
            db.execute("UPDATE health SET next_try=?,error=? WHERE source=?", (until, error[:500], source))
        else:
            db.execute(
                "UPDATE health SET last_ok=?,next_try=?,error='',count=? WHERE source=?",
                (at, until, count, source),
            )


def setting(db, name, default):
    row = db.execute("SELECT value FROM settings WHERE name=?", (name,)).fetchone()
    return row[0] if row else default


def set_setting(db, name, value):
    with db:
        db.execute("INSERT OR REPLACE INTO settings VALUES (?,?)", (name, str(value)))
