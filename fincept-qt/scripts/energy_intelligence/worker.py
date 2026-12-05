"""Request-scoped bridge used by Velo's PythonRunner. No listening port or daemon."""

import argparse
import csv
import hashlib
import json
import sqlite3
import sys
from datetime import date, datetime, timedelta, timezone
from pathlib import Path

# Embedded Windows CPython intentionally ignores PYTHONPATH.
sys.path.insert(0, str(Path(__file__).resolve().parent))
import alerts
import store
import weather

SPREAD = "wti_minus_brent"
DEFAULT_SERIES = "commercial_crude_stocks"


def metadata(db):
    import fundamentals as f

    entries = {r["series_id"]: dict(r) for r in f.list_series()}
    entries[SPREAD] = {
        "series_id": SPREAD,
        "name": "WTI minus Brent (matched spot dates)",
        "frequency": "daily",
        "unit": "USD/barrel",
        "provider": "EIA · derived",
        "kind": "price",
        "geography": "US / Europe",
        "source_url": "https://www.eia.gov/dnav/pet/pet_pri_spt_s1_d.htm",
    }
    for r in db.execute("SELECT series_id,unit,frequency,provider FROM observations GROUP BY series_id"):
        if r["series_id"] not in entries:
            entries[r["series_id"]] = dict(r, name=r["series_id"])
    return entries


def seed(db):
    import fundamentals as f

    s = f.seed_metadata()
    seed_tag = s["retrieved_at"] + ":provenance1"
    if store.setting(db, "seed_release", "") == seed_tag:
        return
    for r in f.seed_archive_inventory():
        store.ingest(db, [r], archived=True, evidence=r.get("source_url", ""))
    for m in f.list_series():
        key = m["series_id"]
        data = f.seed_series(key)
        if data:
            source = s["series"][key]
            for row in data:
                row["source_asof"] = source.get("source_asof")
            store.ingest(
                db,
                data,
                snapshot_at=source.get("retrieved_at") or s["retrieved_at"],
                evidence=f"{m['source_url']} · bundled snapshot {s.get('retrieved_at', '')}",
            )
    store.set_setting(db, "seed_release", seed_tag)


def series_rows(db, key, as_of=None, vintages=False):
    if key != SPREAD:
        return store.history(db, key, as_of, vintages)
    # Temporal intersection: a later revision to either leg creates a new spread vintage.
    legs = {}
    for leg in ("wti_spot", "brent_spot"):
        for r in store.history(db, leg, as_of, True):
            legs.setdefault(r["period"], []).append(r)
    out = []
    for day, updates in sorted(legs.items()):
        by_time = {}
        for row in updates:
            by_time.setdefault(row["available_at"], []).append(row)
        seen = {}
        day_rows = []
        for stamp, changes in sorted(by_time.items()):
            for change in changes:
                seen[change["series_id"]] = change
            if len(seen) == 2:
                w, b = seen["wti_spot"], seen["brent_spot"]
                day_rows.append(
                    dict(
                        w,
                        series_id=SPREAD,
                        value=w["value"] - b["value"],
                        provider="EIA · derived",
                        unit="USD/barrel",
                        published_at=None,
                        available_at=stamp,
                        ingested_at=max(w["ingested_at"], b["ingested_at"]),
                        evidence=w["evidence"] + " | " + b["evidence"],
                        basis="latest available of both legs",
                    )
                )
        out.extend(day_rows if vintages else day_rows[-1:])
    return out


def provider_ready(db, group):
    row = db.execute("SELECT next_try,error FROM health WHERE source=?", ("Limit:" + group,)).fetchone()
    if row and row["next_try"] > store.now():
        raise ValueError(f"{group} is cooling down until {row['next_try']}. Existing local data is available.")


def provider_denied(db, group, exc):
    if getattr(exc, "code", None) not in (403, 429):
        return
    wait = 3600
    hint = exc.headers.get("Retry-After", "") if exc.headers else ""
    if hint.isdigit():
        wait = max(wait, int(hint))
    else:
        from email.utils import parsedate_to_datetime

        try:
            wait = max(wait, int((parsedate_to_datetime(hint) - datetime.now(timezone.utc)).total_seconds()))
        except (ValueError, TypeError, OverflowError):
            pass
    name = "Limit:" + group
    store.claim(db, name, wait)
    store.record_health(db, name, wait, 0, f"HTTP {exc.code}; all {group} requests paused.")


def refresh(db, key):
    import fundamentals as f

    info = f.get_series_metadata(key)
    group = "BLS" if key == "oil_gas_employment" else "EIA"
    provider_ready(db, group)
    bulk = info.get("provider_series_id", "").startswith("INTL.")
    lease = "EIA international bulk" if bulk else key
    if not store.claim(db, lease, 180):
        return "Cached. The next eligible request is listed under source status."
    try:
        batch = f.fetch_group(key)
        n = 0
        if not batch or any(not rows for rows in batch.values()):
            raise ValueError("Provider returned no observations.")
        with db:
            db.execute("BEGIN IMMEDIATE")
            for series, rows in batch.items():
                m = f.get_series_metadata(series)
                n += store.ingest(db, rows, evidence=m["source_url"], in_transaction=True)
        seconds = (
            86400 if info["frequency"] == "daily" else 2419200 if info["frequency"] == "annual" else 604800
        )
        for series, rows in batch.items():
            if series != lease:
                store.claim(db, series, seconds)
            store.record_health(db, series, seconds, len(rows))
        total = sum(len(rows) for rows in batch.values())
        if bulk:
            store.record_health(db, lease, seconds, total)
        return f"Fetched {total:,} observations from {len(batch)} series. Stored {n:,} new or revised records."
    except Exception as exc:
        provider_denied(db, group, exc)
        store.record_health(db, lease, 900, 0, str(exc))
        raise


def catalog_info(db):
    return [
        {
            "id": k,
            "name": v.get("label") or v.get("name") or k,
            "frequency": v.get("frequency", ""),
            "unit": v.get("unit", ""),
            "provider": v.get("provider", ""),
        }
        for k, v in metadata(db).items()
    ]


def overview(db):
    import fundamentals as f

    meta = metadata(db)
    health = {r["source"]: dict(r) for r in db.execute("SELECT * FROM health")}
    latest = store.latest(db)
    covered = {r["series_id"]: r for r in latest}
    common = db.execute("""SELECT MAX(period) FROM (SELECT period FROM observations WHERE series_id IN ('wti_spot','brent_spot')
                         GROUP BY period HAVING COUNT(DISTINCT series_id)=2)""").fetchone()[0]
    if common:
        legs = [
            db.execute(
                "SELECT * FROM observations WHERE period=? AND series_id=? ORDER BY available_at DESC LIMIT 1",
                (common, key),
            ).fetchone()
            for key in ("wti_spot", "brent_spot")
        ]
        covered[SPREAD] = dict(
            legs[0],
            value=legs[0]["value"] - legs[1]["value"],
            available_at=max(r["available_at"] for r in legs),
            ingested_at=max(r["ingested_at"] for r in legs),
            published_at=None,
        )
    rows = []
    for key, m in meta.items():
        h = health.get(key, {})
        val = covered.get(key, {})
        rows.append(
            {
                "dataset": m.get("label") or m.get("name") or key,
                "period": val.get("period"),
                "value": val.get("value"),
                "unit": m.get("unit"),
                "classification": (
                    "ESTIMATED" if key.startswith(("REL:", "AIS:")) or key == SPREAD else "HISTORICAL"
                )
                if val
                else "UNAVAILABLE",
                "source": m.get("provider"),
                "last_success": h.get("last_ok"),
                "last_ingestion": val.get("ingested_at"),
                "coverage": m.get("geography"),
                "cadence": m.get("frequency"),
                "publication_schedule": m.get("release_schedule"),
                "known_available": val.get("available_at"),
                "publication_time": val.get("published_at"),
                "next_request": h.get("next_try"),
                "error": h.get("error"),
                "terms": m.get("rights"),
                "evidence": m.get("source_url"),
            }
        )
    wx = json.loads(store.setting(db, "weather", "{}"))
    return {
        "catalog": catalog_info(db),
        "rows": rows,
        "weather": wx.get("rows", []),
        "weather_asof": wx.get("updated"),
        "health": list(health.values()),
        "sources": source_register(db),
        "receipt": f.seed_metadata().get("retrieved_at"),
        "schedule": store.setting(db, "schedule_minutes", "0"),
        "retention_days": int(store.setting(db, "retention_days", "0")),
    }


def source_register(db):
    audit_path = Path(__file__).with_name("sources.json")
    entries = json.loads(audit_path.read_text(encoding="utf-8"))
    groups = {
        "EIA": "SELECT * FROM health WHERE source NOT IN ('NWS Gulf','FIN','NOAA','UW','AV','USER','oil_gas_employment','Limit:BLS') ORDER BY last_try DESC LIMIT 1",
        "BLS": "SELECT * FROM health WHERE source IN ('oil_gas_employment','Limit:BLS') ORDER BY last_try DESC LIMIT 1",
        "NWS": "SELECT * FROM health WHERE source='NWS Gulf'",
    }
    for e in entries:
        query = groups.get(e.get("id"))
        h = (
            db.execute(query).fetchone()
            if query
            else db.execute("SELECT * FROM health WHERE source=?", (e["id"],)).fetchone()
        )
        if h:
            e["connection"] = "ERROR · cache retained" if h["error"] else "OK"
            e.update({"last_success": h["last_ok"], "last_attempt": h["last_try"], "error": h["error"]})
    return entries


def fundamental_view(db, args):
    import fundamentals as f

    meta = metadata(db)
    key = args.get("series_id", DEFAULT_SERIES)
    if key not in meta:
        raise ValueError("Unknown series.")
    rows = series_rows(db, key, args.get("as_of"))
    freq = args.get("frequency", "native")
    if key in {r["series_id"] for r in f.list_series()} and freq != "native":
        rows = f.rollup(key, rows, freq)
    elif freq != "native":
        raise ValueError("This series supports its native frequency.")
    # One row per native period remains accessible in the database. Charts are bounded.
    return {
        "catalog": catalog_info(db),
        "metadata": meta[key],
        "rows": rows[-16000:],
        "total": len(rows),
        "vintages": len(series_rows(db, key, args.get("as_of"), True)),
        "frequency": freq,
        "health": dict(h)
        if (h := db.execute("SELECT * FROM health WHERE source=?", (key,)).fetchone())
        else {},
    }


def market_prices(db, symbol, as_of=None):
    if symbol in ("WTI", "BRENT"):
        key = "wti_spot" if symbol == "WTI" else "brent_spot"
        return [{"date": r["period"], "close": r["value"]} for r in store.history(db, key, as_of)]
    import markets

    return markets.market_history(db, symbol, as_of=as_of)


def quote_rows(path):
    p = Path(path)
    if p.stat().st_size > 16 * 1024 * 1024:
        raise ValueError("Quote file exceeds 16 MiB.")
    with p.open(encoding="utf-8-sig", newline="") as file:
        rows = list(csv.DictReader(file))
    if not rows or len(rows) > 100000:
        raise ValueError("Choose 1–100,000 timestamped quote rows.")
    return rows


def research_result(db, args):
    import research

    key = args.get("series_id", DEFAULT_SERIES)
    asset = str(args.get("asset", "WTI")).strip().upper()
    data = series_rows(db, key, args.get("as_of"), True)
    prices = market_prices(db, asset, args.get("as_of"))
    cfg = dict(
        args,
        series_id=key,
        asset=asset,
        tradable=bool(args.get("tradable", False)) and asset not in ("WTI", "BRENT"),
    )
    quotes = quote_rows(args["quote_file"]) if args.get("quote_file") else None
    result = research.analyze(data, prices, cfg, quotes)
    result.update(
        {
            "series_id": key,
            "asset": asset,
            "prices": len(prices),
            "observations": len(data),
            "catalog": catalog_info(db),
        }
    )
    return result


def derived_signal(db, result, args):
    # A recorded estimate keeps its fitted configuration and when the user could first see it.
    latest = result.get("latest")
    if not latest or args.get("as_of") or str(result["series_id"]).startswith("REL:"):
        return
    cfg = {k: args.get(k) for k in ("window", "transform", "min_history", "threshold", "tail", "horizon")}
    fingerprint = hashlib.sha256(json.dumps(cfg, sort_keys=True).encode()).hexdigest()[:8]
    rows = []
    for r in result.get("correlations", []):
        if not isinstance(r.get("pearson"), (float, int)) or r.get("n", 0) < 8:
            continue
        sid = f"REL:{result['series_id']}:{result['asset']}:lag{r['lag_sessions']}:{fingerprint}"
        if len(sid) > 120:
            continue
        rows.append(
            {
                "series_id": sid,
                "period": latest["period"],
                "value": r["pearson"],
                "unit": "Pearson correlation",
                "provider": "Velo research calculation",
                "frequency": "on evaluation",
                "published_at": None,
                "evidence": f"Underlying series {result['series_id']}, prices {result['asset']}, lag {r['lag_sessions']} sessions, N={r['n']}, configuration {cfg}",
            }
        )
    if rows:
        store.ingest(db, rows)


def record_access(db, provider, error=None):
    at = store.now()
    with db:
        db.execute(
            """INSERT INTO health(source,last_try,last_ok,error,count) VALUES(?,?,?,?,?)
           ON CONFLICT(source) DO UPDATE SET last_try=excluded.last_try,
           last_ok=coalesce(excluded.last_ok,health.last_ok),error=excluded.error,count=health.count+excluded.count""",
            (provider, at, at if error is None else None, str(error or "")[:360], int(error is None)),
        )


def dispatch(db, action, a):
    if action.startswith("maritime"):
        import maritime

        tracked = (
            "FIN"
            if action.startswith("maritime_fintraffic")
            or (action == "maritime_archive" and any(x in str(a).lower() for x in ("fin", "skold", "portnet")))
            else "NOAA"
            if action == "maritime_archive"
            else ""
        )
        try:
            result = maritime.maritime_command(db, action, a)
        except Exception as exc:
            if tracked:
                record_access(db, tracked, exc)
            raise
        if tracked:
            record_access(db, tracked)
        if action not in ("maritime", "maritime_view", "maritime_daily"):
            sync_shipping(db)
            result["notifications"] = alerts.evaluate(db, lambda x: series_rows(db, x))
        return result
    if action.startswith("market_"):
        import markets

        tracked = {"market_options": "UW", "market_fetch_prices": "AV", "market_import": "USER"}.get(action)
        try:
            result = markets.market_command(db, action, a)
        except Exception as exc:
            if tracked:
                record_access(db, tracked, exc)
            raise
        if tracked:
            record_access(db, tracked)
        if action in ("market_fetch_prices", "market_import", "market_options"):
            result["notifications"] = alerts.evaluate(db, lambda x: series_rows(db, x))
        return result
    if action == "overview":
        return overview(db)
    if action == "weather":
        weather.refresh(db)
        return overview(db)
    if action == "fundamentals":
        return fundamental_view(db, a)
    if action == "refresh":
        key = a.get("series_id", DEFAULT_SERIES)
        try:
            if key == SPREAD:
                note = " ".join(refresh(db, leg) for leg in ("wti_spot", "brent_spot"))
            else:
                note = refresh(db, key)
        except (OSError, ValueError, sqlite3.Error) as exc:
            note = f"Provider unavailable: {exc}. Showing the local historical record, if present."
        result = fundamental_view(db, a)
        result.update(note=note, notifications=alerts.evaluate(db, lambda x: series_rows(db, x)))
        return result
    if action == "agency_import":
        import fundamentals as f

        key = a["series_id"]
        rows = f.import_history(key, a["path"])
        m = f.get_series_metadata(key)
        n = store.ingest(db, rows, evidence=m["source_url"] + " · user-supplied original agency file")
        return dict(
            fundamental_view(db, a),
            note=f"{len(rows):,} verified rows in the agency file; {n:,} new local versions.",
        )
    if action == "archive_release":
        import fundamentals as f

        day = date.fromisoformat(a["release_date"])
        if day >= date.today():
            raise ValueError("Choose a completed historical EIA publication day.")
        provider_ready(db, "EIA")
        lease = "WPSR:" + day.isoformat()
        if not store.claim(db, lease, 180):
            raise ValueError("This archive date is cached or cooling down.")
        try:
            rows = f.fetch_archive_inventory(day.isoformat())
            n = 0
            for row in rows:
                n += store.ingest(
                    db, [row], archived=bool(row.get("known_point_in_time")), evidence=row.get("source_url", "")
                )
            store.record_health(db, lease, 86400, len(rows))
        except Exception as exc:
            provider_denied(db, "EIA", exc)
            store.record_health(db, lease, 900, 0, str(exc))
            raise
        return dict(
            fundamental_view(db, a), note=f"Read {len(rows)} original release measures; {n} new versions."
        )
    if action == "vintage_import":
        n = store.import_vintages(db, a["path"])
        return dict(fundamental_view(db, a), note=f"Stored {n} release vintages.")
    if action == "schedule":
        minutes = int(a["minutes"])
        if minutes not in (0, 60, 360, 1440):
            raise ValueError("Choose a supported check interval.")
        retention = int(a.get("retention_days", store.setting(db, "retention_days", "0")))
        if retention not in (0, 90, 365):
            raise ValueError("Unsupported alert retention.")
        store.set_setting(db, "schedule_minutes", minutes)
        store.set_setting(db, "retention_days", retention)
        prune_alerts(db)
        return overview(db)
    if action == "scheduled":
        # One due dataset per visible-workspace tick, no paid endpoints.
        import fundamentals as f

        for row in f.list_series():
            key = row["series_id"]
            due = db.execute("SELECT next_try FROM health WHERE source=?", (key,)).fetchone()
            group = "BLS" if key == "oil_gas_employment" else "EIA"
            block = db.execute("SELECT next_try FROM health WHERE source=?", ("Limit:" + group,)).fetchone()
            if block and block[0] > store.now():
                continue
            if row.get("seeded") and (not due or due[0] <= store.now()):
                refresh(db, key)
                break
        return {"notifications": alerts.evaluate(db, lambda x: series_rows(db, x))}
    if action in ("signals", "research"):
        result = research_result(db, a)
        derived_signal(db, result, a)
        result["notifications"] = alerts.evaluate(db, lambda x: series_rows(db, x))
        if action == "signals":
            import scanner

            key = result["series_id"]
            result["universe"] = scanner.physical_universe(
                db, a, metadata(db), lambda series: series_rows(db, series, a.get("as_of"), True)
            )
            result["scanner"] = scanner.assess(
                db,
                series_rows(db, key, a.get("as_of"), True),
                key,
                lambda sym: market_prices(db, sym, a.get("as_of")),
                a,
            )
        return result
    if action in ("alerts", "rule_add", "rule_remove", "evaluate"):
        if action == "rule_add":
            alerts.add_rule(db, a, metadata(db))
        if action == "rule_remove":
            with db:
                db.execute("DELETE FROM rules WHERE id=?", (int(a["id"]),))
        notes = alerts.evaluate(db, lambda x: series_rows(db, x)) if action == "evaluate" else []
        return dict(alerts.view(db), catalog=catalog_info(db), notifications=notes)
    raise ValueError("Unknown Energy Intelligence action.")


def sync_shipping(db):
    import maritime

    result = maritime.maritime_command(db, "maritime_daily", {})
    for row in result.get("observations", []):
        store.ingest(db, [row], evidence=row.get("source_url") or "Historical AIS archive")


def prune_alerts(db):
    days = int(store.setting(db, "retention_days", "0"))
    if days in (90, 365):
        cutoff = (
            (datetime.now(timezone.utc) - timedelta(days=days))
            .isoformat(timespec="seconds")
            .replace("+00:00", "Z")
        )
        with db:
            db.execute("DELETE FROM alerts WHERE detected_at<?", (cutoff,))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--db", required=True)
    args = parser.parse_args()
    request = json.load(sys.stdin)
    if request["action"] == "fred_snapshot":
        import fundamentals

        params = request["args"]
        try:
            result = fundamentals.fred_snapshot(params["series_id"], params["key"], params.get("vintage_date"))
        except Exception:  # noqa: BLE001 -- every error on this credentialed boundary must be sanitized
            # urllib errors can contain the request URL. Never expose a FRED token.
            raise ValueError(
                "FRED lookup failed. Verify your personal API key, series entitlement and date."
            ) from None
        print(json.dumps(result, allow_nan=False, separators=(",", ":")))
        return
    db = store.connect(args.db)
    try:
        seed(db)
        if request["action"] in ("overview", "scheduled", "alerts"):
            prune_alerts(db)
        payload = dispatch(db, request["action"], request.get("args", {}))
        print(json.dumps(payload, allow_nan=False, separators=(",", ":")))
    finally:
        db.close()


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:  # noqa: BLE001 -- one JSON error envelope across the process boundary
        # Provider failures stay visible while the last successful snapshot is retained.
        print(json.dumps({"energy_error": f"{type(exc).__name__}: {exc}"[:650]}))
