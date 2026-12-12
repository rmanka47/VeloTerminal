"""Single-leg cash equity / long-option desk. One scope per venue and account.

Only an explicit exec_submit / exec_cancel can call a venue write. A durable
client identifier is committed before a live write. An unknown outcome never
permits an automatic second transmission.
"""

import hashlib
import json
import re
from pathlib import Path
import sqlite3
import uuid
from contextlib import contextmanager
from datetime import datetime, timedelta, timezone
from decimal import Decimal

try:
    from . import desk_brokers as b
except ImportError:
    import desk_brokers as b

PAPER_SCOPE = "PAPER:desk-fixture-v1"
ACTIVE = ("SENDING", "UNKNOWN", "PENDING_CANCEL", "PENDING_REPLACE", "ACCEPTED", "PARTIALLY_FILLED")
SCHEMA = """
CREATE TABLE IF NOT EXISTS dex_account(scope TEXT PRIMARY KEY, mode TEXT NOT NULL,
    identity TEXT,connected INTEGER NOT NULL DEFAULT 0,reconciled INTEGER NOT NULL DEFAULT 0,
    epoch TEXT NOT NULL DEFAULT '',rev INTEGER NOT NULL DEFAULT 0,tick INTEGER NOT NULL DEFAULT 0,
    disabled INTEGER NOT NULL DEFAULT 0,max_quantity INTEGER NOT NULL DEFAULT 10,
    max_notional REAL NOT NULL DEFAULT 10000,max_loss REAL NOT NULL DEFAULT 2500,
    snapshot TEXT NOT NULL DEFAULT '{}',positions TEXT NOT NULL DEFAULT '[]',checked TEXT)
;
CREATE TABLE IF NOT EXISTS dex_quotes(scope TEXT NOT NULL,symbol TEXT NOT NULL,quote TEXT NOT NULL,
    instrument TEXT NOT NULL, PRIMARY KEY(scope,symbol))
;
CREATE TABLE IF NOT EXISTS dex_previews(preview_id TEXT PRIMARY KEY,scope TEXT NOT NULL,epoch TEXT NOT NULL,
    created TEXT NOT NULL,data TEXT NOT NULL)
;
CREATE TABLE IF NOT EXISTS dex_orders(order_id TEXT PRIMARY KEY,scope TEXT NOT NULL,preview_id TEXT NOT NULL UNIQUE,
    broker_id TEXT, symbol TEXT NOT NULL,asset TEXT NOT NULL,multiplier INTEGER NOT NULL,side TEXT NOT NULL,
    quantity INTEGER NOT NULL,limit_price REAL NOT NULL,fee_per_unit REAL NOT NULL,filled_quantity INTEGER NOT NULL DEFAULT 0,
    status TEXT NOT NULL,created_at TEXT NOT NULL,replaces TEXT,updated_at TEXT NOT NULL)
;
CREATE INDEX IF NOT EXISTS dex_orders_account ON dex_orders(scope,created_at)
;
CREATE TABLE IF NOT EXISTS dex_fills(id TEXT NOT NULL,scope TEXT NOT NULL,order_id TEXT NOT NULL,quantity REAL NOT NULL,
    price REAL NOT NULL,fee REAL,as_of TEXT NOT NULL, PRIMARY KEY(scope,id))
;
CREATE INDEX IF NOT EXISTS dex_fills_account ON dex_fills(scope,order_id)
;
CREATE TABLE IF NOT EXISTS dex_audit(seq INTEGER PRIMARY KEY,scope TEXT NOT NULL,as_of TEXT NOT NULL,action TEXT NOT NULL,
    status TEXT NOT NULL,order_id TEXT,reason TEXT NOT NULL)
;
CREATE INDEX IF NOT EXISTS dex_audit_account ON dex_audit(scope,seq)
;
CREATE TABLE IF NOT EXISTS dex_sim_orders(scope TEXT NOT NULL,client_id TEXT NOT NULL,broker_id TEXT NOT NULL,
    symbol TEXT NOT NULL,side TEXT NOT NULL,quantity INTEGER NOT NULL,limit_price REAL NOT NULL,status TEXT NOT NULL,
    filled_quantity INTEGER NOT NULL, PRIMARY KEY(scope,client_id))
;
CREATE TABLE IF NOT EXISTS dex_sim_fills(id TEXT NOT NULL,scope TEXT NOT NULL,client_id TEXT NOT NULL,quantity INTEGER NOT NULL,
    price REAL NOT NULL,fee REAL NOT NULL,as_of TEXT NOT NULL, PRIMARY KEY(scope,id))
"""


def init(db):
    db.row_factory = sqlite3.Row
    for ddl in SCHEMA.strip().split("\n;\n"):
        db.execute(ddl)


@contextmanager
def transaction(db):
    db.execute("BEGIN IMMEDIATE")
    try:
        yield
    except BaseException:
        db.rollback()
        raise
    else:
        db.commit()


def fingerprint(value):
    return hashlib.sha256(str(value).encode()).hexdigest()


def scope_for(a):
    mode = a.get("mode", "PAPER")
    if mode == "PAPER":
        if a.get("_broker") or a.get("scope_account_id"):
            raise ValueError("Paper fixture may not receive brokerage credentials or a live account.")
        return mode, PAPER_SCOPE, "paper-fixture"
    if mode != "LIVE":
        raise ValueError("Select the PAPER or LIVE desk explicitly.")
    auth = a.get("_broker") or {}
    id_ = a.get("scope_account_id") or auth.get("account_id")
    if not id_ or len(str(id_)) > 128 or (auth and id_ != auth.get("account_id")):
        raise ValueError("Select one specific connected brokerage account.")
    return mode, "LIVE:" + fingerprint(id_), str(a.get("session_id") or "")[:128]


def account_row(db, scope):
    return dict(db.execute("SELECT * FROM dex_account WHERE scope=?", (scope,)).fetchone())


def log(db, scope, action, status, reason, order=None):
    db.execute(
        "INSERT INTO dex_audit(scope,as_of,action,status,order_id,reason) VALUES(?,?,?,?,?,?)",
        (scope, b.ts(), action, status, order, str(reason)[:400]),
    )


def venue(db, acc, auth):
    return (
        b.PaperBroker(db, acc["scope"], acc["tick"]) if acc["mode"] == "PAPER" else b.AlpacaBroker(auth or {})
    )


def age(iso):
    return (datetime.now(timezone.utc) - b.instant(iso)).total_seconds()


def all_open(db, scope):
    return [
        dict(r)
        for r in db.execute(
            "SELECT * FROM dex_orders WHERE scope=? AND status IN (?,?,?,?,?,?)", (scope, *ACTIVE)
        )
    ]


def record_page(db, scope, kind, offset, limit, order_id=None):
    tables = {
        "orders": ("dex_orders", "created_at DESC,order_id"),
        "fills": ("dex_fills", "as_of DESC,id"),
        "audit": ("dex_audit", "seq DESC"),
    }
    if kind not in tables:
        raise ValueError("Select orders, fills or audit records.")
    table, order = tables[kind]
    where = " WHERE scope=?"
    args = [scope]
    if order_id:
        where += " AND order_id=?"
        args.append(str(order_id))
    rows = [
        dict(r)
        for r in db.execute(
            "SELECT * FROM " + table + where + " ORDER BY " + order + " LIMIT ? OFFSET ?",
            (*args, limit, offset),
        )
    ]
    total = db.execute("SELECT count(*) FROM " + table + where, args).fetchone()[0]
    mode = "PAPER" if scope == PAPER_SCOPE else "LIVE"
    if kind == "fills" and rows:
        ids = list({r["order_id"] for r in rows})
        contracts = {
            r["order_id"]: r
            for r in db.execute(
                "SELECT order_id,symbol,side FROM dex_orders WHERE scope=? AND order_id IN ("
                + ",".join("?" for _ in ids)
                + ")",
                (scope, *ids),
            )
        }
        for fill in rows:
            order = contracts[fill["order_id"]]
            fill.update(symbol=order["symbol"], side=order["side"])
    for r in rows:
        for private in ("scope", "broker_id", "epoch"):
            r.pop(private, None)
        if mode == "LIVE" and kind == "fills":
            r["id"] = fingerprint(r["id"])[:24]
        r["mode"] = mode
    return {"rows": rows, "total": total}


def state(db, scope, epoch):
    acc = account_row(db, scope)
    mode = acc["mode"]
    snap = json.loads(acc["snapshot"])
    current = bool(
        acc["reconciled"]
        and acc["epoch"] == epoch
        and (mode == "PAPER" or (acc["checked"] and 0 <= age(acc["checked"]) <= 90))
    )
    quality = (
        "SAMPLE" if mode == "PAPER" else "LIVE" if current else "STALE" if acc["checked"] else "UNVERIFIED"
    )
    positions = json.loads(acc["positions"])
    if mode == "LIVE" and not current:
        for p in positions:
            p["quality"] = "STALE"
    instruments = (
        b.instrument_list()
        if mode == "PAPER"
        else [
            json.loads(r[0]) for r in db.execute("SELECT instrument FROM dex_quotes WHERE scope=?", (scope,))
        ]
    )
    limits = dict(
        max_quantity=acc["max_quantity"], max_notional=acc["max_notional"], max_loss=acc["max_loss"]
    )
    return dict(
        mode=mode,
        account_alias="Workflow paper fixture" if mode == "PAPER" else "Selected live brokerage",
        source=b.PaperBroker.source if mode == "PAPER" else b.AlpacaBroker.source,
        as_of=snap.get("as_of"),
        received_at=acc["checked"],
        session=snap.get("session", "UNVERIFIED"),
        quality=quality,
        connected=bool(acc["connected"]),
        reconciled=current,
        disable_new=bool(acc["disabled"]),
        limits=limits,
        instruments=instruments,
        buying_power=snap.get("buying_power"),
        positions=positions,
        orders=record_page(db, scope, "orders", 0, 100)["rows"],
        fills=record_page(db, scope, "fills", 0, 100)["rows"],
        audit=record_page(db, scope, "audit", 0, 100)["rows"],
    )


def paper_book(db, scope):
    cash = 100000.0
    book = {}
    rows = db.execute(
        """SELECT f.quantity,f.price,f.fee,o.side,o.symbol FROM dex_sim_fills f
        JOIN dex_sim_orders o ON o.scope=f.scope AND o.client_id=f.client_id WHERE f.scope=? ORDER BY f.as_of,f.rowid""",
        (scope,),
    )
    for r in rows:
        sym, qty, px, fee = r["symbol"], r["quantity"], r["price"], r["fee"]
        mult = b.instrument_fixture(sym)["multiplier"]
        p = book.setdefault(sym, dict(symbol=sym, quantity=0, avg_cost=0, realized_pnl=0))
        if r["side"] == "BUY":
            cost = p["avg_cost"] * p["quantity"] + px * qty + fee / mult
            p["quantity"] += qty
            p["avg_cost"] = cost / p["quantity"]
            cash -= qty * px * mult + fee
        else:
            if qty > p["quantity"]:
                raise ValueError("Fixture position mismatch: reconcile required.")
            p["quantity"] -= qty
            p["realized_pnl"] += qty * (px - p["avg_cost"]) * mult - fee
            if not p["quantity"]:
                p["avg_cost"] = 0
            cash += qty * px * mult - fee
    positions = []
    for sym, p in book.items():
        q = db.execute("SELECT quote FROM dex_quotes WHERE scope=? AND symbol=?", (scope, sym)).fetchone()
        q = json.loads(q[0]) if q else {}
        mark = q.get("bid")
        mult = b.instrument_fixture(sym)["multiplier"]
        p.update(
            mark=mark,
            market_value=b.money(mark * p["quantity"] * mult) if mark is not None else None,
            unrealized_pnl=b.money((mark - p["avg_cost"]) * p["quantity"] * mult)
            if mark is not None
            else None,
            realized_pnl=b.money(p["realized_pnl"]),
            as_of=q.get("as_of"),
            source=b.PaperBroker.source,
            quality="SAMPLE",
            delta=p["quantity"] if mult == 1 else None,
            gamma=None,
            theta=None,
            vega=None,
            greeks_as_of=None,
            currency="USD",
            multiplier=mult,
        )
        if q.get("greeks"):
            p.update({greek: round(value * p["quantity"] * mult, 6) for greek, value in q["greeks"].items()})
            p.update(
                greeks_as_of=q["greeks_as_of"],
                greeks_source=q["greeks_source"],
                greeks_basis="Position totals in USD and share-equivalents",
            )
        positions.append(p)
    return b.money(cash), positions


def block(db, scope, why):
    with transaction(db):
        db.execute("UPDATE dex_account SET reconciled=0,connected=0,rev=rev+1 WHERE scope=?", (scope,))
        log(db, scope, "RECONCILE", "BLOCKED", why)


def matches(order, v):
    return (
        v["client_id"] == order["order_id"]
        and v["symbol"] == order["symbol"]
        and v["side"] == order["side"]
        and v["quantity"] == order["quantity"]
        and v["limit_price"] is not None
        and Decimal(str(v["limit_price"])) == Decimal(str(order["limit_price"]))
        and (not order["broker_id"] or order["broker_id"] == v["broker_id"])
        and order["filled_quantity"] <= v["filled_quantity"] <= order["quantity"]
        and (v["status"] != "FILLED" or v["filled_quantity"] == order["quantity"])
    )


def reconcile(db, scope, epoch, v):
    if not epoch:
        raise ValueError("Open a fresh broker session and reconcile it.")
    acc = account_row(db, scope)
    try:
        snap = v.account()
        fp = fingerprint(snap.pop("identity"))
        if acc["identity"] and acc["identity"] != fp:
            raise ValueError("Broker account identity changed. Select the matching Velo account.")
        remote = v.open_orders()
        own = all_open(db, scope)
        # Discover today's acknowledged desk orders even when the accept response was lost.
        owned = {o["order_id"] for o in own}
        if any(r["client_id"] not in owned for r in remote):
            raise ValueError(
                "Broker has working orders outside this desk. Reconcile those at the broker before enabling new orders."
            )
        snapshot = {r["client_id"]: r for r in remote}
        if len(snapshot) != len(remote) or len({r["broker_id"] for r in remote}) != len(remote):
            raise ValueError("Ambiguous broker order identities. Reconciliation required.")
        updates = []
        for o in own:
            r = snapshot.get(o["order_id"]) or v.lookup(o["order_id"])
            if not r or not matches(o, r) or r["status"] == "UNKNOWN":
                raise ValueError(
                    "Unmatched or unsupported broker order. Inspect the broker before placing another order."
                )
            updates.append((o, r))
        # Query pending/since-last synchronization, with overlap and immutable execution IDs.
        first = db.execute("SELECT min(created_at) FROM dex_orders WHERE scope=?", (scope,)).fetchone()[0]
        prior = acc["checked"]
        since = min(first, prior) if first and prior else first
        if prior and first and prior >= first:
            since = b.ts(max(b.instant(first), b.instant(prior) - timedelta(days=1)))
        fills = v.fills(since)
        if v.mode == "PAPER":
            snap["buying_power"], positions = paper_book(db, scope)
        else:
            positions = v.positions()
        with transaction(db):
            if account_row(db, scope)["rev"] != acc["rev"]:
                raise ValueError("Account changed during reconciliation. Reconcile again.")
            for o, r in updates:
                db.execute(
                    "UPDATE dex_orders SET broker_id=?,status=?,filled_quantity=?,updated_at=? WHERE scope=? AND order_id=?",
                    (r["broker_id"], r["status"], r["filled_quantity"], b.ts(), scope, o["order_id"]),
                )
                if o["status"] != r["status"] or o["filled_quantity"] != r["filled_quantity"]:
                    log(
                        db,
                        scope,
                        "RECONCILE",
                        r["status"],
                        "Matched venue order by stable client reference.",
                        o["order_id"],
                    )
            changes = {}
            for f in fills:
                if v.mode == "PAPER":
                    client = f["client_id"]
                else:
                    hit = db.execute(
                        "SELECT order_id,symbol,side,limit_price FROM dex_orders WHERE scope=? AND broker_id=?",
                        (scope, f["broker_id"]),
                    ).fetchone()
                    if not hit:
                        continue  # externally placed prior executions are represented by broker positions
                    client = hit[0]
                    if (
                        hit["symbol"] != f["symbol"]
                        or hit["side"] != f["side"]
                        or (
                            (f["price"] > hit["limit_price"])
                            if hit["side"] == "BUY"
                            else (f["price"] < hit["limit_price"])
                        )
                    ):
                        raise ValueError("Broker execution conflicts with confirmed symbol, side or limit.")
                values = (f["id"], scope, client, f["quantity"], f["price"], f["fee"], f["as_of"])
                old = db.execute(
                    "SELECT * FROM dex_fills WHERE scope=? AND id=?", (scope, f["id"])
                ).fetchone()
                if old and tuple(old) != values:
                    raise ValueError("Broker reported a corrected execution. Manual reconciliation required.")
                if not old and v.mode == "LIVE":
                    sym = f["symbol"]
                    changes[sym] = changes.get(sym, 0) + f["quantity"] * (1 if f["side"] == "BUY" else -1)
                db.execute("INSERT OR IGNORE INTO dex_fills VALUES(?,?,?,?,?,?,?)", values)
            if changes:
                before = {p["symbol"]: p["quantity"] for p in json.loads(acc["positions"])}
                after = {p["symbol"]: p["quantity"] for p in positions}
                for sym, change in changes.items():
                    if abs(before.get(sym, 0) + change - after.get(sym, 0)) > 0.00001:
                        raise ValueError(
                            "Broker position change does not match newly observed fills. Verify the account."
                        )
            mismatch = db.execute(
                """SELECT o.order_id FROM dex_orders o LEFT JOIN dex_fills f ON f.scope=o.scope AND f.order_id=o.order_id
                                   WHERE o.scope=? GROUP BY o.order_id HAVING abs(o.filled_quantity-coalesce(sum(f.quantity),0))>0.00001 LIMIT 1""",
                (scope,),
            ).fetchone()
            if mismatch:
                raise ValueError("Venue executions and cumulative order fills disagree. Reconcile again.")
            db.execute(
                """UPDATE dex_account SET connected=1,reconciled=1,identity=?,epoch=?,snapshot=?,positions=?,
                          checked=?,rev=rev+1 WHERE scope=?""",
                (fp, epoch, json.dumps(snap), json.dumps(positions), b.ts(), scope),
            )
            log(
                db,
                scope,
                "RECONCILE",
                "MATCHED",
                "Venue account, working orders, executions and positions checked.",
            )
    except (ValueError, KeyError, TypeError, AttributeError, OverflowError) as e:
        why = (
            str(e)
            if isinstance(e, ValueError)
            else "Broker response omitted required account, order or fill fields."
        )
        block(db, scope, why)
        raise ValueError(why) from None


def validated_quote(q, mode, clock):
    if q.get("quality") != ("SAMPLE" if mode == "PAPER" else "LIVE") or not str(
        q.get("session", "")
    ).startswith("REGULAR"):
        raise ValueError("Quote source, freshness or market session is ineligible.")
    bid, ask = b.number(q.get("bid")), b.number(q.get("ask"))
    b.integer(q.get("bid_size"))
    b.integer(q.get("ask_size"))
    if ask < bid:
        raise ValueError("Crossed bid/ask; order blocked.")
    observed = b.instant(q["as_of"])
    if mode == "LIVE" and not -1 <= (b.venue_now() - observed).total_seconds() <= 15:
        raise ValueError("Stale or invalid broker quote time. Refresh and preview again.")
    delta = (clock - observed).total_seconds()
    if not -1 <= delta <= 15 or not -1 <= age(q["received_at"]) <= (120 if mode == "PAPER" else 15):
        raise ValueError("Stale quote. Refresh the selected instrument and preview again.")
    return q


def load_quote(db, scope, symbol, v, clock):
    r = db.execute("SELECT * FROM dex_quotes WHERE scope=? AND symbol=?", (scope, symbol)).fetchone()
    if not r:
        raise ValueError("No executable quote. Look up the instrument and request its bid/ask.")
    return json.loads(r["instrument"]), validated_quote(json.loads(r["quote"]), v.mode, clock)


def require_session(acc, epoch, armed, *, new=True):
    if not acc["connected"] or not acc["reconciled"] or not epoch or acc["epoch"] != epoch:
        raise ValueError("Disconnected or unreconciled session. Reconcile before placing orders.")
    if acc["mode"] == "LIVE" and (not acc["checked"] or not 0 <= age(acc["checked"]) <= 90):
        raise ValueError("Account snapshot stale. Reconcile again.")
    if new and (acc["disabled"] or (acc["mode"] == "LIVE" and armed is not True)):
        raise ValueError("New orders disabled. Enable the selected account explicitly.")


def limit_price(v):
    px = b.number(v)
    if Decimal(str(px)) != Decimal(str(px)).quantize(Decimal("0.01")):
        raise ValueError("The desk supports positive whole-cent limit prices.")
    return px


def order_inputs(a):
    symbol = b.symbol_text(a.get("symbol"))
    side = a.get("side")
    if side not in ("BUY", "SELL"):
        raise ValueError("Choose BUY or SELL.")
    if (
        a.get("order_type", "LIMIT") != "LIMIT"
        or a.get("legs") is not None
        or a.get("time_in_force", "DAY") != "DAY"
    ):
        raise ValueError("Only single-leg DAY limit orders are supported.")
    return symbol, side, b.integer(a.get("quantity")), limit_price(a.get("limit_price"))


def payoff_review(ins, qty, price, fees, side):
    """Scenario values for this proposed long lot only, never a fill or forecast."""
    if side != "BUY":
        return dict(
            payoff=[],
            payoff_basis="Closing an existing long reduces future exposure. The exit fee is incremental risk, not the position's realized loss.",
        )
    option = ins["asset"] == "OPTION"
    sign = -1 if ins.get("right") == "PUT" else 1
    strike = ins["strike"] if option else 0
    units = qty * ins["multiplier"]
    per_unit = price + fees / units
    break_even = strike + sign * per_unit
    if option:
        prices = [strike + factor * per_unit for factor in (-3, -2, -1, 0, 1, 2, 3)]
        basis = "At expiration, assuming a full entry at the limit and modeled fees. Intrinsic value only. Exercise, assignment, financing, exit fees and taxes excluded. A scenario is not a forecast."
    else:
        prices = [price * factor for factor in (0, 0.75, 0.9, 1, 1.1, 1.25, 1.5)] + [break_even]
        basis = "Long shares at the assumed limit including entry fees, before exit costs, dividends and taxes. No time horizon or probability is implied."
    rows = []
    for spot in sorted(set(round(max(0, p), 6) for p in prices)):
        unit_value = max(0, (spot - strike) * sign) if option else spot
        pnl = b.money((unit_value - price) * units - fees)
        rows.append(
            dict(
                underlying_usd=spot,
                unit_value_usd=round(unit_value, 6),
                lot_value_usd=b.money(unit_value * units),
                net_pl_usd=pnl,
                outcome="Break-even" if pnl == 0 else "Gain" if pnl > 0 else "Loss",
            )
        )
    return dict(payoff=rows, payoff_basis=basis, break_even=round(break_even, 6) if break_even >= 0 else None)


def price_risk(db, acc, symbol, side, qty, px, ins, quote, replace=None, live_snapshot=None):
    snap = live_snapshot or json.loads(acc["snapshot"])
    if not snap.get("open") or not snap.get("permissions"):
        raise ValueError("Regular market session or verified trading permission unavailable.")
    if ins["asset"] == "OPTION":
        if snap.get("options_level", 0) < 2:
            raise ValueError("Verified permission for long options is missing.")
        if b.instant(quote["as_of"]).date().isoformat() >= ins["expiry"]:
            raise ValueError("Expired and same-day expiry contracts are unsupported.")
    positions = json.loads(acc["positions"])
    held = next((float(p["quantity"]) for p in positions if p["symbol"] == symbol), 0)
    if held < 0:
        raise ValueError("Short or adjusted positions require a different broker workflow.")
    if acc["mode"] == "LIVE" and side == "SELL":
        position = next((p for p in positions if p["symbol"] == symbol), {})
        available = position.get("available")
        if available is None or available < qty:
            raise ValueError("Broker has insufficient verified units available to close.")
    open_ = all_open(db, acc["scope"])
    if any(o["status"] in {"UNKNOWN", "SENDING", "PENDING_REPLACE", "PENDING_CANCEL"} for o in open_):
        raise ValueError("An earlier instruction has an unresolved broker outcome. Reconcile first.")
    if replace:
        orig = next((r for r in open_ if r["order_id"] == replace), None)
        if (
            not orig
            or orig["filled_quantity"]
            or orig["symbol"] != symbol
            or orig["side"] != side
            or orig["quantity"] != qty
        ):
            raise ValueError(
                "Replace only the limit price of an unfilled working order. Cancel the remainder after a partial fill."
            )
    open_ = [o for o in open_ if o["order_id"] != replace]
    if (
        side == "SELL"
        and qty
        + sum(
            o["quantity"] - o["filled_quantity"]
            for o in open_
            if o["symbol"] == symbol and o["side"] == "SELL"
        )
        > held
    ):
        raise ValueError(
            "Sell-to-close exceeds unreserved holdings. Short sales and written options are unsupported."
        )
    mult = ins["multiplier"]
    fee = 0.65 if ins["asset"] == "OPTION" else 0.0
    fees = b.money(qty * fee)
    notional = b.money(qty * px * mult)
    max_loss = b.money(notional + fees) if side == "BUY" else fees
    # A live broker already reserves its working buys in buying power. Additional
    # local reservation is conservative against cash and conflicting submissions.
    reserved = sum(
        (o["quantity"] - o["filled_quantity"]) * (o["limit_price"] * o["multiplier"] + o["fee_per_unit"])
        for o in open_
        if o["side"] == "BUY"
    )
    capacity = float(snap["buying_power"])
    if acc["mode"] == "LIVE" and ins["asset"] == "OPTION" and side == "BUY":
        if snap.get("options_buying_power") is None:
            raise ValueError("Verified option buying power unavailable.")
        capacity = min(capacity, float(snap["options_buying_power"]))
    bp = max(0, capacity - reserved)
    if qty > acc["max_quantity"] or notional > acc["max_notional"] or max_loss > acc["max_loss"]:
        raise ValueError("Order exceeds the configured quantity, notional or incremental max-loss limit.")
    if side == "BUY" and max_loss > bp:
        raise ValueError("Insufficient unreserved cash buying power.")
    return dict(
        symbol=symbol,
        asset=ins["asset"],
        side=side,
        quantity=qty,
        limit_price=px,
        multiplier=mult,
        notional=notional,
        estimated_fees=fees,
        fee_per_unit=fee,
        max_loss=max_loss,
        buying_power=b.money(bp),
        currency="USD",
        position_effect="OPEN/ADD LONG" if side == "BUY" else "CLOSE/REDUCE LONG",
        risk_basis="Incremental loss includes long principal or premium and estimated entry fees. Closing adds fees only. Exercise, settlement exposure and prior losses are excluded.",
        quote=quote,
        instrument=ins,
        replace_order_id=replace,
        displayed_size=quote["ask_size" if side == "BUY" else "bid_size"],
        **payoff_review(ins, qty, px, fees, side),
    )


def preview(db, scope, epoch, a, v):
    acc = account_row(db, scope)
    require_session(acc, epoch, a.get("operator_armed"))
    symbol, side, qty, px = order_inputs(a)
    if acc["mode"] == "LIVE" and not a.get("_broker"):
        raise ValueError("Broker credentials unavailable in this session.")
    clock = v.clock()
    with transaction(db):
        acc = account_row(db, scope)
        require_session(acc, epoch, a.get("operator_armed"))
        ins, q = load_quote(db, scope, symbol, v, clock)
        data = price_risk(db, acc, symbol, side, qty, px, ins, q, a.get("replace_order_id"))
        pid = "P" + uuid.uuid4().hex
        db.execute(
            "INSERT INTO dex_previews VALUES(?,?,?,?,?)", (pid, scope, epoch, b.ts(), json.dumps(data))
        )
        log(
            db,
            scope,
            "PREVIEW",
            "READY",
            f"{side} {qty} {symbol} limit {px:.2f}; estimated maximum additional loss {data['max_loss']:.2f}.",
        )
    return {**data, "preview_id": pid}


def confirmed(a):
    if a.get("confirmed") is not True:
        raise ValueError("Explicit operator confirmation is required.")


def consume_live_confirmation(db, pid, epoch):
    """Consume the one-use operator approval immediately before reserving a live write.

    Qt deletes this marker on disarm, account changes or an emergency stop,
    including while a fresh broker snapshot is being fetched by this process.
    The path is derived locally. Neither credentials nor account IDs go into it.
    """
    location = db.execute("PRAGMA database_list").fetchone()[2]
    if not location or not re.fullmatch(r"P[0-9a-f]{32}", pid):
        raise ValueError("Missing local operator confirmation.")
    approval = Path(location).with_name("approval-" + pid)
    try:
        with approval.open("rb") as f:
            approved = f.read(129)
        approval.unlink()
    except OSError:
        raise ValueError("Live approval revoked or missing. Reconcile and preview again.") from None
    if approved != epoch.encode("utf-8"):
        raise ValueError("Live approval is for another session.")


def submit(db, scope, epoch, a, v):
    confirmed(a)
    pid = str(a.get("preview_id", ""))
    r = db.execute(
        "SELECT * FROM dex_previews WHERE preview_id=? AND scope=? AND epoch=?", (pid, scope, epoch)
    ).fetchone()
    if not r:
        raise ValueError("No matching preview for this account and session.")
    duplicate = db.execute(
        "SELECT order_id FROM dex_orders WHERE scope=? AND preview_id=?", (scope, pid)
    ).fetchone()
    if duplicate:
        return dict(
            order_id=duplicate[0],
            duplicate=True,
            message="This preview was already submitted. No new instruction sent.",
        )
    acc = account_row(db, scope)
    require_session(acc, epoch, a.get("operator_armed"))
    data = json.loads(r["data"])
    if not 0 <= age(r["created"]) <= (120 if v.mode == "PAPER" else 30):
        raise ValueError("Order preview expired. Refresh and preview again.")
    if v.mode == "LIVE":
        reconcile(db, scope, epoch, v)
    clock = v.clock()
    old_q = data["quote"]
    validated_quote(old_q, v.mode, clock)
    fresh = old_q
    if v.mode == "LIVE":
        if v.instrument(data["symbol"]) != data["instrument"]:
            raise ValueError("Instrument changed since preview. Refresh and preview again.")
        refreshed = v.quote(data["symbol"])
        clock = v.clock()
        fresh = validated_quote(refreshed, v.mode, clock)
        if fresh["symbol"] != data["symbol"]:
            raise ValueError("Quote and order symbols disagree.")
    with transaction(db):
        duplicate = db.execute(
            "SELECT order_id FROM dex_orders WHERE scope=? AND preview_id=?", (scope, pid)
        ).fetchone()
        if duplicate:
            return dict(order_id=duplicate[0], duplicate=True, message="Matching preview already submitted.")
        acc = account_row(db, scope)
        require_session(acc, epoch, a.get("operator_armed"))
        load_quote(db, scope, data["symbol"], v, clock)
        curr = price_risk(
            db,
            acc,
            data["symbol"],
            data["side"],
            data["quantity"],
            data["limit_price"],
            data["instrument"],
            fresh,
            data["replace_order_id"],
        )
        if v.mode == "LIVE":
            validated_quote(fresh, v.mode, clock)
            validated_quote(old_q, v.mode, clock)
            if not 0 <= age(r["created"]) <= 30:
                raise ValueError("Live preview expired during broker checks. Refresh and preview again.")
            consume_live_confirmation(db, pid, epoch)
        dt = b.ts()
        oid = "VD" + uuid.uuid4().hex
        db.execute(
            """INSERT INTO dex_orders(order_id,scope,preview_id,symbol,asset,multiplier,side,quantity,
                      limit_price,fee_per_unit,status,created_at,replaces,updated_at) VALUES(?,?,?,?,?,?,?,?,?,?,'SENDING',?,?,?)""",
            (
                oid,
                scope,
                pid,
                curr["symbol"],
                curr["asset"],
                curr["multiplier"],
                curr["side"],
                curr["quantity"],
                curr["limit_price"],
                curr["fee_per_unit"],
                dt,
                curr["replace_order_id"],
                dt,
            ),
        )
        parent = None
        if curr["replace_order_id"]:
            parent = dict(
                db.execute(
                    "SELECT * FROM dex_orders WHERE scope=? AND order_id=?", (scope, curr["replace_order_id"])
                ).fetchone()
            )
            db.execute(
                "UPDATE dex_orders SET status='PENDING_REPLACE',updated_at=? WHERE scope=? AND order_id=?",
                (dt, scope, parent["order_id"]),
            )
        db.execute("UPDATE dex_account SET rev=rev+1 WHERE scope=?", (scope,))
        log(
            db,
            scope,
            "REPLACE" if parent else "SUBMIT",
            "SENDING",
            "Confirmed limit instruction persisted before venue transmission.",
            oid,
        )
    order = {**curr, "order_id": oid, "broker_id": None, "filled_quantity": 0}
    try:
        response = v.replace(parent, order) if parent else v.submit(order)
        if not matches(order, response):
            raise b.BrokerUnavailable(
                "Venue acknowledged different order terms; reconcile before proceeding."
            )
        db.execute(
            "UPDATE dex_orders SET broker_id=?,status='ACCEPTED',updated_at=? WHERE order_id=? AND status IN ('UNKNOWN','SENDING')",
            (response["broker_id"], b.ts(), oid),
        )
        log(db, scope, "ACK", "ACCEPTED", "Venue acknowledged the stable client reference.", oid)
        db.commit()
    except b.BrokerRejected as e:
        db.rollback()
        with transaction(db):
            db.execute("UPDATE dex_orders SET status='REJECTED',updated_at=? WHERE order_id=?", (b.ts(), oid))
            log(db, scope, "SUBMIT", "REJECTED", str(e), oid)
        if parent:
            block(db, scope, "Replacement rejected. Reconcile original before new orders.")
        return dict(order_id=oid, message=str(e))
    except (ValueError, TypeError, KeyError, OSError, sqlite3.DatabaseError):
        db.rollback()
        with transaction(db):
            db.execute(
                "UPDATE dex_orders SET status='UNKNOWN',updated_at=? WHERE order_id=? AND status='SENDING'",
                (b.ts(), oid),
            )
            db.execute("UPDATE dex_account SET connected=0,reconciled=0,rev=rev+1 WHERE scope=?", (scope,))
            log(
                db,
                scope,
                "SUBMIT",
                "UNKNOWN",
                "Transmission outcome unknown. Reconciliation required; never resubmit this preview.",
                oid,
            )
        return dict(
            order_id=oid, message="Venue outcome unknown. Check the broker and reconcile. No automatic retry."
        )
    try:
        reconcile(db, scope, epoch, v)
    except ValueError:
        return dict(
            order_id=oid, message="Venue acknowledged order; reconciliation incomplete. Inspect the broker."
        )
    return dict(order_id=oid, message="Confirmed venue instruction reconciled.")


def cancel(db, scope, epoch, a, v):
    confirmed(a)
    if v.mode == "LIVE":
        acc = account_row(db, scope)
        if not acc["identity"] or fingerprint(v.identity()) != acc["identity"]:
            raise ValueError("Broker account identity mismatch; cancellation blocked.")
    oid = str(a.get("order_id", ""))
    with transaction(db):
        row = db.execute("SELECT * FROM dex_orders WHERE scope=? AND order_id=?", (scope, oid)).fetchone()
        if not row or not row["broker_id"]:
            raise ValueError("Select an acknowledged order from this account.")
        if row["status"] in b.FINAL or row["status"] == "PENDING_CANCEL":
            return dict(
                order_id=oid, message="Order terminal or cancel already pending. Reconcile for latest status."
            )
        db.execute(
            "UPDATE dex_orders SET status='PENDING_CANCEL',updated_at=? WHERE scope=? AND order_id=?",
            (b.ts(), scope, oid),
        )
        db.execute("UPDATE dex_account SET rev=rev+1 WHERE scope=?", (scope,))
        log(db, scope, "CANCEL", "PENDING_CANCEL", "Operator requested cancellation.", oid)
    try:
        v.cancel(dict(row))
        db.commit()
        reconcile(db, scope, epoch, v)
        return dict(order_id=oid, message="Cancellation sent. See the reconciled venue status.")
    except (ValueError, KeyError, TypeError, OSError):
        db.rollback()
        block(db, scope, "Cancellation unresolved or rejected. Check broker orders and reconcile.")
        return dict(
            order_id=oid, message="Cancellation unresolved or rejected. Check the broker and reconcile."
        )


def dispatch(db, action, a):
    """One explicit action; no credentials are written to SQLite, stdout or argv."""
    init(db)
    mode, scope, epoch = scope_for(a)
    db.execute("INSERT OR IGNORE INTO dex_account(scope,mode) VALUES(?,?)", (scope, mode))
    db.commit()
    acc = account_row(db, scope)
    new = {}
    try:
        if action == "exec_state":
            pass
        elif action == "exec_records":
            records = record_page(
                db,
                scope,
                a.get("kind", "orders"),
                b.integer(a.get("offset", 0), 0, 1_000_000_000),
                b.integer(a.get("limit", 500), 1, 1000),
                a.get("order_id"),
            )
            return {**records, "mode": mode}
        elif action == "exec_disconnect":
            block(db, scope, "Session disconnected. Explicit reconciliation required.")
        elif action == "exec_limits":
            qty = b.integer(a.get("max_quantity", acc["max_quantity"]))
            notional = b.number(a.get("max_notional", acc["max_notional"]))
            loss = b.number(a.get("max_loss", acc["max_loss"]))
            disabled = a.get("disable_new", bool(acc["disabled"]))
            if not isinstance(disabled, bool):
                raise ValueError("New-orders switch must be a boolean.")
            with transaction(db):
                db.execute(
                    "UPDATE dex_account SET disabled=?,max_quantity=?,max_notional=?,max_loss=?,rev=rev+1 WHERE scope=?",
                    (int(disabled), qty, notional, loss, scope),
                )
                log(
                    db,
                    scope,
                    "RISK_LIMITS",
                    "CHANGED",
                    f"New orders {'disabled' if disabled else 'permitted subject to controls'}; quantity {qty}, notional {notional:g}, additional loss {loss:g}.",
                )
        else:
            v = venue(db, acc, a.get("_broker"))
            if action == "exec_reconcile":
                reconcile(db, scope, epoch, v)
            elif action == "exec_quote":
                if mode == "LIVE" and (not acc["connected"] or acc["epoch"] != epoch):
                    raise ValueError("Reconcile the selected live account first.")
                symbol = b.symbol_text(a.get("symbol"))
                # Drop the matching old quote before contacting the source. A failed
                # refresh cannot leave an apparently tradable older quote.
                with transaction(db):
                    db.execute("DELETE FROM dex_quotes WHERE scope=? AND symbol=?", (scope, symbol))
                ins = v.instrument(symbol)
                q = validated_quote(v.quote(symbol), mode, v.clock())
                if q["symbol"] != symbol or ins["symbol"] != symbol:
                    raise ValueError("Instrument and quotation disagree.")
                with transaction(db):
                    db.execute(
                        "INSERT OR REPLACE INTO dex_quotes VALUES(?,?,?,?)",
                        (scope, symbol, json.dumps(q), json.dumps(ins)),
                    )
                new.update(quote=q, instrument=ins)
            elif action == "exec_preview":
                new["preview"] = preview(db, scope, epoch, a, v)
            elif action == "exec_submit":
                new.update(submit(db, scope, epoch, a, v))
            elif action == "exec_cancel":
                new.update(cancel(db, scope, epoch, a, v))
            elif action == "exec_advance":
                if mode != "PAPER":
                    raise ValueError("Manual fixture events are available only in PAPER.")
                if not acc["connected"]:
                    raise ValueError("Reconnect and reconcile the fixture first.")
                oid = str(a.get("order_id", ""))
                with transaction(db):
                    r = db.execute(
                        "SELECT * FROM dex_orders WHERE scope=? AND order_id=?", (scope, oid)
                    ).fetchone()
                    if not r or r["status"] not in ("ACCEPTED", "PARTIALLY_FILLED"):
                        raise ValueError("Select a working fixture order.")
                    db.execute("UPDATE dex_account SET tick=tick+1,rev=rev+1 WHERE scope=?", (scope,))
                    v = b.PaperBroker(db, scope, acc["tick"] + 1)
                    if a.get("fixture_response", "BOOK") == "REJECT":
                        if r["filled_quantity"]:
                            raise ValueError("Fixture rejection requires an unfilled order.")
                        db.execute(
                            "UPDATE dex_sim_orders SET status='REJECTED' WHERE scope=? AND client_id=?",
                            (scope, oid),
                        )
                        log(
                            db,
                            scope,
                            "FIXTURE",
                            "REJECTED",
                            "Operator selected the fixture's venue rejection scenario.",
                            oid,
                        )
                    else:
                        v.advance(dict(r))
                reconcile(db, scope, epoch, v)
            else:
                raise ValueError("Unknown execution action.")
    except (ValueError, KeyError, TypeError, AttributeError, OverflowError) as e:
        db.rollback()
        why = str(e) if isinstance(e, ValueError) else "Required data unavailable."
        # Exceptions from external HTTP/JSON are sanitized in desk_brokers. All
        # persisted audit messages originating from the adapter use fixed text.
        if mode == "LIVE" and isinstance(e, b.BrokerUnavailable):
            block(db, scope, why)
        if action not in ("exec_state", "exec_records"):
            with transaction(db):
                log(db, scope, action, "BLOCKED", why)
        raise ValueError(why) from None
    return {**state(db, scope, epoch), **new}
