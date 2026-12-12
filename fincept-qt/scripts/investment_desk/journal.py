"""Review the active desk ledger. Free-text notes stay private unless explicitly exported."""

import csv
import json
from datetime import datetime, timezone
from decimal import Decimal, InvalidOperation
from pathlib import Path

try:
    from . import execution
except ImportError:
    import execution

FIELDS = ("entry_reason", "invalidation", "planned_risk", "actual_risk", "lesson")
SCHEMA = """
CREATE TABLE IF NOT EXISTS desk_order_review(
 scope TEXT NOT NULL, order_id TEXT NOT NULL,
 entry_reason TEXT NOT NULL, invalidation TEXT NOT NULL, planned_risk REAL, actual_risk REAL,
 lesson TEXT NOT NULL, reviewed_at TEXT NOT NULL, revision INTEGER NOT NULL,
 PRIMARY KEY(scope,order_id))
"""


def order_row(db, scope, order_id):
    result = db.execute(
        "SELECT order_id,symbol,side,quantity,limit_price,multiplier,status,filled_quantity,created_at,updated_at "
        "FROM dex_orders WHERE scope=? AND order_id=?",
        (scope, order_id),
    ).fetchone()
    if not result:
        raise ValueError("Select an existing order from this account.")
    return dict(result)


def order_fills(db, scope, order_id):
    return [
        dict(row)
        for row in db.execute(
            "SELECT quantity,price,fee,as_of FROM dex_fills WHERE scope=? AND order_id=? ORDER BY as_of,id",
            (scope, order_id),
        )
    ]


def execution_summary(db, scope, order, fills):
    """Compare the frozen risk review with actual cash debits. A debit is not P&L."""
    stored = db.execute(
        """SELECT p.data FROM dex_previews p JOIN dex_orders o
         ON p.preview_id=o.preview_id AND p.scope=o.scope WHERE o.scope=? AND o.order_id=?""",
        (scope, order["order_id"]),
    ).fetchone()
    preview = json.loads(stored[0]) if stored else {}
    quote = preview.get("quote", {})
    fees = sum(f["fee"] for f in fills) if fills and all(f["fee"] is not None for f in fills) else None
    units = sum(f["quantity"] for f in fills)
    gross = sum(f["price"] * f["quantity"] * order["multiplier"] for f in fills)
    if abs(units - order["filled_quantity"]) > 0.00001:
        raise ValueError("Fill ledger disagrees with the order. Reconcile before reviewing.")
    amount = None
    if units and fees is not None:
        amount = round((gross if order["side"] == "SELL" else -gross) - fees, 2)
    return dict(
        quoted_at=quote.get("as_of"),
        quote_source=quote.get("source"),
        quote_status=quote.get("quality"),
        session=quote.get("session"),
        reviewed_max_loss=preview.get("max_loss"),
        estimated_fees=preview.get("estimated_fees"),
        actual_fees=round(fees, 2) if fees is not None else None,
        net_cash_flow=amount,
        filled_notional=round(gross, 2) if units else None,
        average_fill=round(gross / (units * order["multiplier"]), 6) if units else None,
    )


def view(db, mode, scope, args):
    page = int(args.get("page", 0))
    if page < 0 or page > 1_000_000:
        raise ValueError("Select a valid review page.")
    # Execution's account-specific record reader uses the same ordering as the desk.
    data = execution.record_page(db, scope, "orders", page * 100, 100)
    selected = args.get("order_id") or (data["rows"][0]["order_id"] if data["rows"] else None)
    response = {
        "orders": data["rows"],
        "total": data["total"],
        "page": page,
        "mode": mode,
        "source": "Local paper fixture" if mode == "PAPER" else "Locally retained broker records",
        "order": None,
        "review": {},
        "fills": [],
    }
    if selected:
        response["order"] = order_row(db, scope, selected)
        response["fills"] = order_fills(db, scope, selected)
        response["summary"] = execution_summary(db, scope, response["order"], response["fills"])
        entry = db.execute(
            "SELECT entry_reason,invalidation,planned_risk,actual_risk,lesson,reviewed_at,revision "
            "FROM desk_order_review WHERE scope=? AND order_id=?",
            (scope, selected),
        ).fetchone()
        if entry:
            response["review"] = dict(entry)
    return response


def bounded_risk(value):
    if value is None or value == "":
        return None
    try:
        number = Decimal(str(value))
    except InvalidOperation as exc:
        raise ValueError("Enter risk as a nonnegative USD amount, or leave it blank.") from exc
    if not number.is_finite() or number < 0 or number > 1_000_000_000:
        raise ValueError("Risk must be a finite USD amount between zero and one billion.")
    return float(number)


def save(db, mode, scope, args):
    order_id = args.get("order_id")
    text = []
    for field in ("entry_reason", "invalidation", "lesson"):
        value = args.get(field, "")
        if not isinstance(value, str) or len(value) > 4000:
            raise ValueError("Each journal note can contain up to 4,000 characters.")
        text.append(value.strip())
    risk = [bounded_risk(args.get(field)) for field in ("planned_risk", "actual_risk")]
    with execution.transaction(db):
        order_row(db, scope, order_id)
        row = db.execute(
            "SELECT revision FROM desk_order_review WHERE scope=? AND order_id=?", (scope, order_id)
        ).fetchone()
        revision = row[0] if row else 0
        if args.get("expected_revision") != revision:
            raise ValueError("This review changed in another window. Reopen it before saving.")
        db.execute(
            """INSERT INTO desk_order_review VALUES(?,?,?,?,?,?,?,?,?)
            ON CONFLICT(scope,order_id) DO UPDATE SET entry_reason=excluded.entry_reason,invalidation=excluded.invalidation,
                planned_risk=excluded.planned_risk,actual_risk=excluded.actual_risk,lesson=excluded.lesson,
                reviewed_at=excluded.reviewed_at,revision=excluded.revision""",
            (
                scope,
                order_id,
                text[0],
                text[1],
                *risk,
                text[2],
                datetime.now(timezone.utc).isoformat(),
                revision + 1,
            ),
        )
    return view(db, mode, scope, args)


def csv_safe(value):
    if isinstance(value, str) and value.lstrip().startswith(("=", "+", "-", "@")):
        return "'" + value
    return value


def export(db, mode, scope, args):
    target = Path(args.get("path", ""))
    if target.suffix.lower() != ".csv":
        raise ValueError("Choose a new .csv file.")
    notes = args.get("include_notes", False)
    if not isinstance(notes, bool):
        raise ValueError("Select whether to include your notes.")
    source = "Local deterministic paper fixture" if mode == "PAPER" else "Locally retained broker records"
    fields = [
        "mode",
        "source",
        "record",
        "order_id",
        "symbol",
        "side",
        "quantity",
        "limit_price",
        "multiplier",
        "status",
        "filled_quantity",
        "fill_price",
        "fee",
        "timestamp",
        "timestamp_basis",
        "action",
        "planned_risk",
        "actual_risk",
        "quoted_at",
        "quote_source",
        "quote_status",
        "session",
        "reviewed_max_loss",
        "estimated_fees",
        "actual_fees",
        "net_cash_flow",
        "filled_notional",
        "average_fill",
        "reviewed_at",
        "revision",
    ]
    if notes:
        fields += ["entry_reason", "invalidation", "lesson"]
    count = 0
    # Reserve a new file. Remove our incomplete copy if the SQLite read or write fails.
    try:
        handle = target.open("x", encoding="utf-8-sig", newline="")
    except FileExistsError as exc:
        raise ValueError("That trade log already exists. Choose a new file.") from exc
    try:
        with handle, db:
            db.execute("BEGIN")
            writer = csv.DictWriter(handle, fieldnames=fields, extrasaction="ignore")
            writer.writeheader()

            def write(kind, row):
                nonlocal count
                clock = "Local workflow UTC"
                if kind == "fill":
                    clock = "Simulated venue clock UTC" if mode == "PAPER" else "Broker execution UTC"
                writer.writerow(
                    {
                        k: csv_safe(v)
                        for k, v in dict(
                            row, mode=mode, source=source, record=kind, timestamp_basis=clock
                        ).items()
                    }
                )
                count += 1

            for r in db.execute(
                """SELECT o.order_id,o.symbol,o.side,o.quantity,o.limit_price,o.multiplier,o.status,
                   o.filled_quantity,o.created_at AS timestamp,j.planned_risk,j.actual_risk,j.entry_reason,j.invalidation,j.lesson,j.reviewed_at,j.revision
                FROM dex_orders o LEFT JOIN desk_order_review j ON j.scope=o.scope AND j.order_id=o.order_id
                WHERE o.scope=? ORDER BY o.created_at,o.order_id""",
                (scope,),
            ):
                order = dict(r)
                order.update(execution_summary(db, scope, order, order_fills(db, scope, r["order_id"])))
                write("order", order)
            for r in db.execute(
                """SELECT f.order_id,o.symbol,o.side,f.quantity,f.price AS fill_price,
                   o.multiplier,f.fee,f.as_of AS timestamp FROM dex_fills f
                   JOIN dex_orders o ON o.scope=f.scope AND o.order_id=f.order_id
                   WHERE f.scope=? ORDER BY f.as_of,f.id""",
                (scope,),
            ):
                write("fill", dict(r))
            # Event codes and statuses identify rejects. Exclude raw remote/broker text, external IDs and balances.
            for r in db.execute(
                "SELECT order_id,as_of AS timestamp,action,status FROM dex_audit WHERE scope=? ORDER BY seq",
                (scope,),
            ):
                write("audit", dict(r))
    except BaseException:
        target.unlink(missing_ok=True)
        raise
    return {"mode": mode, "source": source, "rows": count, "include_notes": notes}


def dispatch(db, action, args):
    if "_broker" in args:
        raise ValueError("The journal is local and accepts no broker credentials.")
    mode, scope, _ = execution.scope_for(args)
    execution.init(db)
    db.execute(SCHEMA)
    if action == "journal_state":
        return view(db, mode, scope, args)
    if action == "journal_save":
        return save(db, mode, scope, args)
    if action == "journal_export":
        return export(db, mode, scope, args)
    raise ValueError("Unknown journal operation.")
