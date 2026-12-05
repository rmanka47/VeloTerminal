"""Private energy watchlist, licensed CSV histories and optional read-only options datasets."""

import csv
import math
import re
from datetime import date
from itertools import pairwise
from pathlib import Path
from statistics import stdev

import store

ALPHA_SOURCE = "Alpha Vantage compact daily"
SEC = "https://www.sec.gov/files/company_tickers_exchange.json"
CMB = "https://cmb.tech/investors/share-information/nyse"
GROUPS = {
    "Commodity funds": [
        (
            "USO",
            "United States Oil Fund",
            "WTI crude futures; rolling the futures position affects returns.",
            "https://www.uscfinvestments.com/uso",
        ),
        (
            "BNO",
            "United States Brent Oil Fund",
            "Brent crude futures and contract rolls.",
            "https://www.uscfinvestments.com/bno",
        ),
        (
            "UNG",
            "United States Natural Gas Fund",
            "Henry Hub natural gas futures and contract rolls.",
            "https://www.uscfinvestments.com/ung",
        ),
    ],
    "Equity funds": [
        (
            "XLE",
            "State Street Energy Select Sector SPDR ETF",
            "Large-cap S&P 500 energy companies.",
            "https://www.ssga.com/us/en/institutional/etfs/state-street-energy-select-sector-spdr-etf-xle",
        ),
        (
            "XOP",
            "State Street SPDR S&P Oil & Gas Exploration & Production ETF",
            "US exploration, production, integrated and refining equities.",
            "https://www.ssga.com/us/en/intermediary/etfs/state-street-spdr-sp-oil-gas-exploration-production-etf-xop",
        ),
        (
            "OIH",
            "VanEck Oil Services ETF",
            "US-listed oilfield equipment and services equities.",
            "https://www.vaneck.com/us/en/investments/oil-services-etf-oih/",
        ),
    ],
    "Producers and integrated": [
        ("XOM", "ExxonMobil", "Integrated oil, gas, refining and chemicals."),
        ("CVX", "Chevron", "Integrated upstream production and downstream refining."),
        ("COP", "ConocoPhillips", "Upstream oil and gas production."),
        ("OXY", "Occidental Petroleum", "Oil and gas production and midstream exposure."),
        ("EOG", "EOG Resources", "Upstream oil, natural gas and liquids."),
        (
            "DVN",
            "Devon Energy",
            "US shale oil and gas. Coterra joined Devon in May 2026; DVN continued.",
            "https://www.sec.gov/Archives/edgar/data/1090012/000119312526211971/d799973dex991.htm",
        ),
        ("FANG", "Diamondback Energy", "Permian Basin oil and gas production."),
        ("APA", "APA Corporation", "Upstream oil and gas exploration and production."),
    ],
    "Tanker and shipping equities": [
        ("FRO", "Frontline", "Crude and product tanker freight, fleet utilization and charter rates."),
        ("STNG", "Scorpio Tankers", "Refined petroleum product tanker freight."),
        ("DHT", "DHT Holdings", "Very large crude carrier (VLCC) tanker freight."),
        ("INSW", "International Seaways", "Crude and refined product tanker freight."),
        ("TRMD", "TORM", "Refined petroleum product tanker freight."),
        (
            "CMBT",
            "CMB.TECH (formerly Euronav)",
            "Mixed maritime fleet, including tankers and dry bulk. Former symbol EURN.",
            CMB,
        ),
    ],
    "Refiners": [
        ("VLO", "Valero Energy", "Refining margins and renewable fuels."),
        ("MPC", "Marathon Petroleum", "Refining margins, logistics and midstream."),
        ("PSX", "Phillips 66", "Refining, midstream, chemicals and marketing."),
    ],
    "Equipment and services": [
        ("SLB", "SLB", "Oilfield services and energy technology."),
        ("HAL", "Halliburton", "Drilling, evaluation, completion and production services."),
        ("BKR", "Baker Hughes", "Oilfield services, equipment and industrial energy technology."),
    ],
}
ADJUSTMENTS = ("Unadjusted", "Split-adjusted", "Split and dividend-adjusted", "Unknown")
DEFAULTS = {
    row[0]: (row[1], group, row[2], row[3] if len(row) == 4 else SEC)
    for group, members in GROUPS.items()
    for row in members
}


def checked_symbol(value):
    symbol = str(value or "").strip().upper()
    if not re.fullmatch(r"[A-Z][A-Z0-9]*(?:[.\-][A-Z0-9]+)?", symbol) or len(symbol) > 15:
        raise ValueError("Enter one US-listed ticker, such as USO or XOM.")
    if symbol == "EURN":
        raise ValueError("Euronav now trades as CMBT. Historical EURN prices must stay separate from CMBT.")
    return symbol


def init(db):
    db.execute("""CREATE TABLE IF NOT EXISTS market_watch(symbol TEXT PRIMARY KEY, name TEXT NOT NULL,
        category TEXT NOT NULL, exposure TEXT NOT NULL, reference TEXT NOT NULL, visible INTEGER NOT NULL DEFAULT 1)""")
    db.execute("""CREATE TABLE IF NOT EXISTS market_bars(symbol TEXT NOT NULL,date TEXT NOT NULL,
        open REAL NOT NULL,high REAL NOT NULL,low REAL NOT NULL,close REAL NOT NULL,volume REAL,
        source TEXT NOT NULL,adjustment TEXT NOT NULL,updated_at TEXT NOT NULL,PRIMARY KEY(symbol,date))""")
    with db:
        db.execute("""CREATE TABLE IF NOT EXISTS market_bar_revisions(symbol TEXT NOT NULL,date TEXT NOT NULL,
            open REAL NOT NULL,high REAL NOT NULL,low REAL NOT NULL,close REAL NOT NULL,volume REAL,
            source TEXT NOT NULL,adjustment TEXT NOT NULL,updated_at TEXT NOT NULL,
            PRIMARY KEY(symbol,date,updated_at))""")
        db.execute("""INSERT OR IGNORE INTO market_bar_revisions SELECT * FROM market_bars m
          WHERE NOT EXISTS(SELECT 1 FROM market_bar_revisions r WHERE r.symbol=m.symbol AND r.date=m.date AND r.updated_at=m.updated_at)""")
        db.executemany(
            """INSERT INTO market_watch(symbol,name,category,exposure,reference) VALUES(?,?,?,?,?)
            ON CONFLICT(symbol) DO NOTHING""",
            [(s, *v) for s, v in DEFAULTS.items()],
        )


def market_watchlist(db):
    init(db)
    return [
        dict(r)
        for r in db.execute("""SELECT w.*, b.date AS last_session,b.close,b.source,b.adjustment,
        b.updated_at FROM market_watch w LEFT JOIN market_bars b ON b.symbol=w.symbol AND b.date=(
        SELECT MAX(date) FROM market_bars WHERE symbol=w.symbol) WHERE w.visible=1 ORDER BY w.category,w.symbol""")
    ]


def market_history(db, symbol, as_of=None):
    init(db)
    symbol = checked_symbol(symbol)
    if as_of:
        return [
            dict(r)
            for r in db.execute(
                """SELECT r.* FROM market_bar_revisions r JOIN (
            SELECT date,MAX(updated_at) at FROM market_bar_revisions WHERE symbol=? AND updated_at<=?
            GROUP BY date) known ON known.date=r.date AND known.at=r.updated_at WHERE r.symbol=? ORDER BY r.date""",
                (symbol, store.utc_stamp(as_of), symbol),
            )
        ]
    return [dict(r) for r in db.execute("SELECT * FROM market_bars WHERE symbol=? ORDER BY date", (symbol,))]


def valid_bar(session, o, h, l, c, v, updated):
    if session != date.fromisoformat(session).isoformat() or session > updated[:10]:
        raise ValueError("Invalid or future daily trade date.")
    if not all(math.isfinite(n) and n > 0 for n in (o, h, l, c)) or not (l <= min(o, c) <= max(o, c) <= h):
        raise ValueError("Inconsistent or nonpositive OHLC.")
    if v is not None and (not math.isfinite(v) or v < 0):
        raise ValueError("Invalid volume.")


def check_basis(db, symbol, source, adjustment):
    existing = db.execute(
        "SELECT source,adjustment FROM market_bars WHERE symbol=? LIMIT 1", (symbol,)
    ).fetchone()
    if existing and tuple(existing) != (source, adjustment):
        raise ValueError(
            "This symbol already has a price source and adjustment basis. Match them to avoid mixing histories."
        )


def save_bars(db, symbol, source, adjustment, rows, updated):
    with db:
        db.execute("BEGIN IMMEDIATE")
        check_basis(db, symbol, source, adjustment)
        changed = set()
        for r in rows:
            prev = db.execute(
                "SELECT * FROM market_bars WHERE symbol=? AND date=?", (symbol, r[1])
            ).fetchone()
            if prev and tuple(prev)[:-1] == r[:-1]:
                continue
            if prev and prev["updated_at"] >= updated:
                raise ValueError(
                    "A conflicting price revision was already observed at this time. Retry after one second."
                )
            db.execute("INSERT INTO market_bar_revisions VALUES(?,?,?,?,?,?,?,?,?,?)", r)
            db.execute("INSERT OR REPLACE INTO market_bars VALUES(?,?,?,?,?,?,?,?,?,?)", r)
            changed.add(r[1])
        if not changed:
            return 0
        closes = list(
            db.execute("SELECT date,close FROM market_bars WHERE symbol=? ORDER BY date", (symbol,))
        )
        signals = []

        def append(field, day, value, unit):
            signals.append(
                {
                    "series_id": f"MARKET:{symbol}:{field}",
                    "period": day,
                    "value": value,
                    "unit": unit,
                    "frequency": "daily",
                    "provider": source,
                    "evidence": f"{symbol} daily OHLC | {source} | {adjustment}",
                }
            )

        for i, (day, close) in enumerate(closes):
            if day in changed:
                append("CLOSE", day, close, "USD/share")
            if i < 20:
                continue
            window = closes[i - 20 : i + 1]
            if any(r[0] in changed for r in window):
                returns = [math.log(b[1]) - math.log(a[1]) for a, b in pairwise(window)]
                append("RV20", day, stdev(returns) * math.sqrt(252) * 100, "% annualized")
        store.ingest(db, signals, at=updated, in_transaction=True)
    return len(changed)


def import_bars(db, args):
    symbol = checked_symbol(args.get("symbol"))
    if not db.execute("SELECT 1 FROM market_watch WHERE visible=1 AND symbol=?", (symbol,)).fetchone():
        raise ValueError("Add this symbol to the watchlist before importing prices.")
    source = str(args.get("source") or "").strip()
    adjustment = args.get("adjustment")
    if not source or len(source) > 140 or adjustment not in ADJUSTMENTS:
        raise ValueError(
            "Provide the licensed price source and select the corporate-action adjustment basis."
        )
    path = Path(args.get("path") or "")
    if not path.is_file() or path.stat().st_size > 8 * 1024 * 1024:
        raise ValueError("Select a daily price CSV under 8 MiB.")
    rows = {}
    updated = store.now()
    with path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream)
        names = [n.strip().lower() for n in reader.fieldnames or []]
        if len(set(names)) != len(names) or not {"date", "open", "high", "low", "close"}.issubset(names):
            raise ValueError(
                "CSV requires unique date, open, high, low and close columns. Volume and symbol are optional."
            )
        reader.fieldnames = names
        for n, row in enumerate(reader, 2):
            if len(rows) >= 25000:
                raise ValueError("Import at most 25,000 daily sessions per file.")
            try:
                session = date.fromisoformat(row["date"]).isoformat()
                if row["date"] != session or session in rows or None in row:
                    raise ValueError()
                if "symbol" in row and checked_symbol(row["symbol"]) != symbol:
                    raise ValueError()
                if "currency" in row and row["currency"].strip().upper() != "USD":
                    raise ValueError()
                if "adjustment" in row and row["adjustment"].strip().lower() != adjustment.lower():
                    raise ValueError()
                o, h, l, c = (float(row[k]) for k in ("open", "high", "low", "close"))
                v = None if not row.get("volume", "").strip() else float(row["volume"])
                valid_bar(session, o, h, l, c, v, updated)
            except (ValueError, TypeError, AttributeError) as exc:
                raise ValueError(
                    f"Invalid or conflicting daily USD bar at CSV line {n}. Check date, ticker, OHLC and volume."
                ) from exc
            rows[session] = (symbol, session, o, h, l, c, v, source, adjustment, updated)
    if not rows:
        raise ValueError("The price CSV has no rows.")
    save_bars(db, symbol, source, adjustment, rows.values(), updated)
    return len(rows)


def market_command(db, action, args):
    from energy_options import fetch_through_gateway, operations, record_daily_options

    init(db)
    message = ""
    if action == "market_options":
        result = fetch_through_gateway(args)
        record_daily_options(db, result)
        return result
    if action == "market_add":
        symbol = checked_symbol(args.get("symbol"))
        name = str(args.get("name") or symbol).strip()[:120] or symbol
        exposure = str(
            args.get("exposure") or "User-added security; verify its listing and exposure."
        ).strip()[:240]
        with db:
            db.execute(
                """INSERT INTO market_watch VALUES(?,?, 'Custom',?,'',1)
                ON CONFLICT(symbol) DO UPDATE SET visible=1""",
                (symbol, name, exposure),
            )
        message = f"{symbol} added to your watchlist."
    elif action == "market_remove":
        symbol = checked_symbol(args.get("symbol"))
        with db:
            db.execute("UPDATE market_watch SET visible=0 WHERE symbol=?", (symbol,))
        message = f"{symbol} hidden. Imported history is retained."
    elif action == "market_import":
        count = import_bars(db, args)
        message = f"Imported {count} daily USD price rows."
    elif action == "market_fetch_prices":
        from daily_prices import fetch_prices

        symbol = checked_symbol(args.get("symbol"))
        if not db.execute("SELECT 1 FROM market_watch WHERE symbol=? AND visible=1", (symbol,)).fetchone():
            raise ValueError("Select an active watchlist symbol.")
        check_basis(db, symbol, ALPHA_SOURCE, "Unadjusted")
        result = fetch_prices(symbol)
        # Receipt by this profile can follow the gateway's cached upstream snapshot.
        at = store.now()
        rows = []
        for bar in result["bars"]:
            session = bar["date"]
            o, h, l, c, v = (float(bar[k]) for k in ("open", "high", "low", "close", "volume"))
            valid_bar(session, o, h, l, c, v, at)
            rows.append((symbol, session, o, h, l, c, v, ALPHA_SOURCE, "Unadjusted", at))
        n = save_bars(db, symbol, ALPHA_SOURCE, "Unadjusted", rows, at)
        message = f"Alpha Vantage returned {len(rows)} end-of-day bars. {n} prices or revisions saved."
    elif action == "market_history":
        history = market_history(db, args.get("symbol"))
        return {"symbol": checked_symbol(args.get("symbol")), "rows": history[-4000:], "total": len(history)}
    elif action != "market_overview":
        raise ValueError("Unknown energy market action.")
    return {"watchlist": market_watchlist(db), "operations": operations(), "message": message}
