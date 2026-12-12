"""Velo's SPY experiment adapter. A pure replay never calls a provider or an order API."""

import csv
import hashlib
import json
from collections import Counter
from datetime import datetime, timedelta, timezone
from decimal import ROUND_HALF_UP, Decimal
from pathlib import Path
from typing import Protocol

from spy_quotes import FIELDS, Dataset, calendar, read_file, utc

ENGINE = "velo.local-spy-comparison/1.1"
EXCHANGE = "velo.replay-result/1"
FIXTURE = Path(__file__).resolve().parent / "fixtures/spy_session_sample.json"
RULES = {
    "underlying": "SPY",
    "quantity": 1,
    "starting_cash_usd": 10000,
    "decision_interval_minutes": 30,
    "first_decision_minutes_after_open": 30,
    "momentum_minutes": 5,
    "hold_minutes": 5,
    "quote_max_age_seconds": 10,
    "underlying_max_age_seconds": 10,
    "min_dte": 7,
    "target_dte": 14,
    "max_dte": 30,
    "flow_lookback_minutes": 15,
    "minimum_bullish_call_premium_usd": 250000,
    "commission_per_contract_per_side": 0.65,
    "adverse_slippage_per_share_per_side": 0.01,
    "stress_commission_per_contract_per_side": 1.30,
    "stress_slippage_per_share_per_side": 0.03,
    "embargo_minutes": 15,
    "pricing": "Buy displayed ask plus slippage; sell displayed bid less slippage.",
}
SETUP = (
    "At half-hour decisions from 10:00 New York time, a positive five-minute SPY price change buys one "
    "standard SPY call, closest to 14 calendar days then nearest the current spot. Exit five minutes later. "
    "The second arm adds a bullish-call alert of at least $250,000 in the preceding 15 minutes."
)
VARIANTS = ("baseline", "flow_filter")
SPLITS = ("train", "test")


class ReplayAdapter(Protocol):
    """A separate engine consumes the same immutable input, rules and result contract."""

    engine_id: str

    def compare(self, dataset: Dataset) -> dict: ...


def encode(o):
    return json.dumps(o, sort_keys=True, separators=(",", ":"), ensure_ascii=False, allow_nan=False)


def digest(s):
    return hashlib.sha256(s.encode("utf8")).hexdigest()


def money(value):
    return float(Decimal(str(value)).quantize(Decimal(".01"), rounding=ROUND_HALF_UP))


def timestr(row, key):
    return utc(row[key]) if row else None


def fresh(row, t, limit):
    return row is not None and 0 <= (t - row["time"]).total_seconds() <= limit


def reject_quote(q, decision):
    if q is None:
        return "missing_option_quote"
    if not fresh(q, decision, RULES["quote_max_age_seconds"]):
        return "stale_option_quote"
    if any(q[k] is None for k in ("bid", "ask", "bid_size", "ask_size")):
        return "missing_quote_side_or_size"
    if q["ask"] < q["bid"]:
        return "crossed_option_quote"
    if q["bid"] <= 0 or q["ask"] <= 0:
        return "nonpositive_option_quote"
    if any(Decimal(str(q[side])) * 100 != int(Decimal(str(q[side])) * 100) for side in ("bid", "ask")):
        return "unsupported_subcent_quote"
    if min(q["ask_size"], q["bid_size"]) < RULES["quantity"]:
        return "insufficient_displayed_size"
    return None


def pick_contract(data, session, when, spot):
    eligible = []
    for c in data.contracts.values():
        dte = (c["expiry"] - session.day).days
        if (
            c["known"] <= when
            and c["right"] == "C"
            and not c["adjusted"]
            and c["multiplier"] == 100
            and RULES["min_dte"] <= dte <= RULES["max_dte"]
            and calendar.is_trading_day(c["expiry"])
        ):
            eligible.append((abs(dte - RULES["target_dte"]), abs(c["strike"] - spot), c["symbol"]))
    if eligible:
        return data.contracts[min(eligible)[-1]]
    return None


def market_evidence(session, contract, decision, prefix):
    timeline = session.quotes.get(contract)
    q = timeline.at(decision) if timeline else None
    row = {prefix + "_quote_at": timestr(q, "time"), prefix + "_quote_known_at": timestr(q, "known")}
    for col in ("bid", "ask", "bid_size", "ask_size"):
        row[prefix + "_" + col] = q[col] if q else None
    return row, reject_quote(q, decision)


def mark_snapshot(session, contract, when):
    result = {}
    for name in FIELDS:
        index = session.marks.get((contract, name))
        m = index.at(when) if index else None
        if m:
            result[name] = {"value": m["value"], "timestamp": utc(m["time"]), "available_at": utc(m["known"])}
    return result


def candidates(data):
    """Create identical clocks, setup inputs and selected contracts for both arms."""
    for s in data.sessions:
        when = s.open + timedelta(minutes=RULES["first_decision_minutes_after_open"])
        while when + timedelta(minutes=RULES["hold_minutes"]) < s.close:
            exit_at = when + timedelta(minutes=RULES["hold_minutes"])
            split = "train" if when < data.cut else "test"
            row = {
                "session": s.day.isoformat(),
                "split": split,
                "decision_at": utc(when),
                "planned_exit_at": utc(exit_at),
                "contract": None,
            }
            window_start = when - timedelta(minutes=RULES["flow_lookback_minutes"])
            flow, flow_evidence, flow_count = s.flow_at(
                window_start, when, RULES["minimum_bullish_call_premium_usd"]
            )
            row.update(flow_qualified=flow, flow_evidence=flow_evidence, flow_match_count=flow_count)
            past_at = when - timedelta(minutes=RULES["momentum_minutes"])
            past, spot = s.spots.at(past_at), s.spots.at(when)
            row.update(
                spot_at=timestr(spot, "time"),
                spot_known_at=timestr(spot, "known"),
                spot=spot["price"] if spot else None,
                reference_at=timestr(past, "time"),
                reference_known_at=timestr(past, "known"),
                reference_spot=past["price"] if past else None,
            )
            if when < data.cut <= exit_at or when >= data.cut and window_start < data.cut:
                row["reason"] = "split_embargo"
            elif not all(
                fresh(item, at, RULES["underlying_max_age_seconds"])
                for item, at in ((past, past_at), (spot, when))
            ):
                row["reason"] = "missing_or_stale_underlying"
            elif spot["price"] <= past["price"]:
                row["reason"] = "fixed_setup_not_triggered"
            else:
                c = pick_contract(data, s, when, spot["price"])
                if c is None:
                    row["reason"] = "no_eligible_standard_call"
                else:
                    row.update(
                        contract=c["symbol"],
                        strike=c["strike"],
                        expiry=c["expiry"].isoformat(),
                        multiplier=c["multiplier"],
                        contract_known_at=utc(c["known"]),
                        entry_analytics=mark_snapshot(s, c["symbol"], when),
                    )
                    entry, reason = market_evidence(s, c["symbol"], when, "entry")
                    row.update(entry)
                    if reason:
                        row["reason"] = reason
                    else:
                        exit_data, exit_reason = market_evidence(s, c["symbol"], exit_at, "exit")
                        # Outcome lookup is separate from selection and only attached
                        # after a simulated entry. Missing exits remain unresolved.
                        row["_outcome"] = (exit_data, exit_reason)
            yield row
            when += timedelta(minutes=RULES["decision_interval_minutes"])


def price_arm(events, variant, stressed=False):
    fee = RULES["stress_commission_per_contract_per_side" if stressed else "commission_per_contract_per_side"]
    slip = RULES["stress_slippage_per_share_per_side" if stressed else "adverse_slippage_per_share_per_side"]
    trades, skipped, unresolved = [], [], []
    summaries = []
    for split in SPLITS:
        cash = peak = RULES["starting_cash_usd"]
        drawdown = 0.0
        blocked = False
        for event in (e for e in events if e["split"] == split):
            row = {k: v for k, v in event.items() if k != "_outcome"}
            row.update(variant=variant, mode="BACKTEST")
            reason = row.get("reason")
            if blocked:
                reason = "prior_unresolved_position"
            elif reason is None and variant == "flow_filter" and row["flow_qualified"] is not True:
                reason = "flow_coverage_unknown" if row["flow_qualified"] is None else "no_qualifying_flow"
            if reason:
                skipped.append(dict(row, status="SKIPPED", reason=reason))
                continue
            buy = money(row["entry_ask"] + slip)
            debit = money(buy * row["multiplier"] + fee)
            if debit > cash:
                skipped.append(dict(row, status="SKIPPED", reason="insufficient_replay_cash"))
                continue
            out, exit_reason = event["_outcome"]
            row.update(
                out,
                entry_price=buy,
                entry_debit_usd=debit,
                contracts=1,
                entry_commission=fee,
                entry_spread_per_share=money(row["entry_ask"] - row["entry_bid"]),
            )
            if exit_reason or row["exit_bid"] - slip <= 0:
                unresolved.append(
                    dict(row, status="UNRESOLVED", reason=exit_reason or "slippage_exceeds_bid")
                )
                blocked = True
                continue
            sell = money(row["exit_bid"] - slip)
            pnl = money(sell * row["multiplier"] - fee - debit)
            cash = money(cash + pnl)
            peak = max(peak, cash)
            drawdown = max(drawdown, peak - cash)
            trades.append(
                dict(
                    row,
                    status="CLOSED",
                    exit_price=sell,
                    exit_commission=fee,
                    commissions_usd=money(2 * fee),
                    slippage_usd=money(2 * slip * row["multiplier"]),
                    net_pnl=pnl,
                    exit_spread_per_share=money(row["exit_ask"] - row["exit_bid"]),
                    spread_cost_vs_mid_usd=money(
                        (row["entry_ask"] - row["entry_bid"] + row["exit_ask"] - row["exit_bid"])
                        * row["multiplier"]
                        / 2
                    ),
                    trade_return_pct=round(100 * pnl / debit, 4),
                )
            )
        completed = [r for r in trades if r["split"] == split]
        lost = [r for r in unresolved if r["split"] == split]
        realized = money(cash - RULES["starting_cash_usd"])
        summaries.append(
            {
                "variant": variant,
                "split": split,
                "trades": len(completed),
                "skipped": sum(r["split"] == split for r in skipped),
                "unresolved": len(lost),
                "net_pnl": realized if not lost and completed else None,
                "net_return_pct": round(100 * realized / RULES["starting_cash_usd"], 4)
                if not lost and completed
                else None,
                "realized_pnl_usd": realized,
                "drawdown_usd": money(drawdown) if completed else None,
                "drawdown_basis": "Closed-trade equity from $10,000; intratrade excursions excluded.",
            }
        )
    return summaries, trades, skipped, unresolved


class LocalSingleLeg:
    engine_id = ENGINE

    def compare(self, dataset):
        events = list(candidates(dataset))
        summaries, trades, skipped, unresolved, sensitivity = [], [], [], [], []
        for variant in VARIANTS:
            summary, fills, skips, open_trades = price_arm(events, variant)
            summaries.extend(summary)
            trades.extend(fills)
            skipped.extend(skips)
            unresolved.extend(open_trades)
            sensitivity.extend(price_arm(events, variant, stressed=True)[0])
        for row in summaries + sensitivity + trades + skipped + unresolved:
            row.update(mode="BACKTEST", data_class=dataset.data_class)
        held = {r["variant"]: r for r in summaries if r["split"] == "test"}
        # Zero completed trades can mean intentionally staying flat. Count as a
        # zero return only for this paired contrast when eligibility is observed.
        test_days = {r["session"] for r in events if r["split"] == "test"}
        incomplete_reasons = {
            "missing_or_stale_underlying",
            "flow_coverage_unknown",
            "missing_option_quote",
            "stale_option_quote",
            "crossed_option_quote",
            "missing_quote_side_or_size",
            "nonpositive_option_quote",
            "unsupported_subcent_quote",
            "insufficient_displayed_size",
            "no_eligible_standard_call",
        }
        missing = any(r["split"] == "test" and r["reason"] in incomplete_reasons for r in skipped)
        unresolved_test = any(r["split"] == "test" for r in unresolved)
        difference = (
            None
            if unresolved_test
            else money(held["flow_filter"]["realized_pnl_usd"] - held["baseline"]["realized_pnl_usd"])
        )
        reasons = []
        if dataset.data_class == "SAMPLE":
            reasons.append("Synthetic observations demonstrate workflow only.")
        if len(test_days) < 20:
            reasons.append("Fewer than 20 held-out sessions.")
        if held["baseline"]["trades"] < 10 or held["flow_filter"]["trades"] < 10:
            reasons.append("Fewer than 10 completed held-out trades in at least one arm.")
        if missing or unresolved_test:
            reasons.append("Held-out decisions include data gaps or unresolved positions.")
        return {
            "schema": EXCHANGE,
            "engine": self.engine_id,
            "mode": "BACKTEST",
            "data_class": dataset.data_class,
            "source": dataset.source,
            "setup": SETUP,
            "parameters": dict(RULES),
            "coverage": dataset.coverage(),
            "split": {
                "holdout_start": utc(dataset.cut),
                "test_sessions": len(test_days),
                "method": "Declared cutoff, fixed recipe; no fitted parameters. Trades crossing cutoff and test windows overlapping train are purged. Arms restart at the cutoff.",
            },
            "verdict": ("Inconclusive. " + " ".join(reasons))
            if reasons
            else "Descriptive held-out comparison. Replicate on a new untouched period before judging an edge.",
            "comparison": {
                "heldout_filtered_minus_baseline_realized_usd": difference,
                "matched_opportunity_clocks": len(events),
                "baseline": "Same fixed setup without the unusual-flow filter.",
            },
            "flow_definition": dataset.flow_definition,
            "summary": summaries,
            "trades": trades,
            "skipped": skipped,
            "unresolved": unresolved,
            "sensitivity": sensitivity,
            "skip_reasons": dict(Counter(r["reason"] for r in skipped)),
            "assumptions": [
                "Buy ask plus adverse slippage and sell bid less adverse slippage, one contract with displayed size on both sides.",
                "Whole-cent SPY quotes only. Input times with nanosecond precision are rounded up to microseconds, conflicts excluded.",
                "Quotes are the source's declared historical top of book; displayed liquidity does not guarantee execution or queue position.",
                "Fee and slippage sensitivity uses the same observed decisions, contracts and sizes.",
                "Positive-flow alerts must have been received by the decision. Missing feed coverage is unknown.",
                "Single long standard calls only. No adjusted deliverables, leverage, short legs, exercise, assignment or expiry entries. A missing exit freezes later entries in that split.",
                "Net returns use $10,000 starting cash per split and arm; drawdown measures closed-trade equity. Unresolved positions have no fabricated exit value.",
            ],
        }


def schema(db):
    db.execute("""CREATE TABLE IF NOT EXISTS desk_replay_holdout(
        observation_set TEXT PRIMARY KEY, holdout_start TEXT NOT NULL)""")
    db.execute("""CREATE TABLE IF NOT EXISTS desk_replay_dataset(
        data_version TEXT PRIMARY KEY, source TEXT NOT NULL, data_class TEXT NOT NULL, input_json TEXT NOT NULL)""")
    db.execute("""CREATE TABLE IF NOT EXISTS desk_replay_run(
        run_id TEXT PRIMARY KEY, data_version TEXT NOT NULL REFERENCES desk_replay_dataset(data_version),
        engine TEXT NOT NULL, recorded_at TEXT NOT NULL, result_json TEXT NOT NULL)""")


def saved_run(db, run_id):
    row = db.execute("SELECT result_json FROM desk_replay_run WHERE run_id=?", (str(run_id),)).fetchone()
    if not row:
        raise ValueError("Select a saved replay run in this profile.")
    return json.loads(row[0])


def compare_and_save(db, raw, adapter: ReplayAdapter):
    ds = Dataset(raw)
    canonical = encode(raw)
    version = digest(canonical)
    run_id = digest(encode([version, adapter.engine_id, RULES]))
    prior = db.execute("SELECT result_json FROM desk_replay_run WHERE run_id=?", (run_id,)).fetchone()
    if prior:
        return json.loads(prior[0])
    result = adapter.compare(ds)
    now = utc(datetime.now(timezone.utc))
    result.update(run_id=run_id, data_version=version, recorded_at=now)
    # Lock the first cutoff for these observation contents (independent of file or
    # provider label and row ordering). The original record survives subsequent runs.
    sessions = []
    for sess in raw["sessions"]:
        sessions.append(
            {
                key: sorted(encode(row) for row in values) if key != "date" else values
                for key, values in sess.items()
            }
        )
    observation_set = digest(
        encode([sorted(encode(c) for c in raw["contracts"]), sorted(encode(s) for s in sessions)])
    )
    db.execute("SAVEPOINT desk_save_replay")
    try:
        db.execute("INSERT OR IGNORE INTO desk_replay_holdout VALUES(?,?)", (observation_set, utc(ds.cut)))
        cutoff = db.execute(
            "SELECT holdout_start FROM desk_replay_holdout WHERE observation_set=?", (observation_set,)
        ).fetchone()[0]
        if cutoff != utc(ds.cut):
            raise ValueError(
                "The first holdout boundary is sealed for these observations. Restore the original cutoff."
            )
        db.execute(
            "INSERT OR IGNORE INTO desk_replay_dataset VALUES(?,?,?,?)",
            (version, ds.source, ds.data_class, canonical),
        )
        db.execute(
            "INSERT OR IGNORE INTO desk_replay_run VALUES(?,?,?,?,?)",
            (run_id, version, adapter.engine_id, now, encode(result)),
        )
    except Exception:
        db.execute("ROLLBACK TO desk_save_replay")
        raise
    finally:
        db.execute("RELEASE desk_save_replay")
    return saved_run(db, run_id)


def clean_cell(v):
    if v is None:
        return ""
    if isinstance(v, (dict, list)):
        return encode(v)
    if isinstance(v, str) and v.lstrip().startswith(("=", "+", "-", "@")):
        return "'" + v
    return v


def export(db, args, request=False):
    run = saved_run(db, args["run_id"])
    target = Path(args["path"])
    extension = ".json" if request else ".csv"
    if target.suffix.lower() != extension:
        raise ValueError("Choose a new " + extension + " export file.")
    # Exclusive creation avoids overwriting any source, database or earlier evidence.
    from contextlib import ExitStack

    # If serialization or the disk write fails, discard this incomplete new export.
    with ExitStack() as cleanup:
        out = target.open("x", encoding="utf-8", newline="")
        cleanup.callback(target.unlink, missing_ok=True)
        cleanup.enter_context(out)
        if request:
            raw = db.execute(
                "SELECT input_json FROM desk_replay_dataset WHERE data_version=?", (run["data_version"],)
            ).fetchone()[0]
            out.write(
                encode(
                    {
                        "schema": "velo.replay-request/1",
                        "result_schema": EXCHANGE,
                        "mode": "BACKTEST",
                        "data_class": run["data_class"],
                        "run_id": run["run_id"],
                        "reference_engine": run["engine"],
                        "parameters": run["parameters"],
                        "setup": run["setup"],
                        "data_version": run["data_version"],
                        "dataset": json.loads(raw),
                    }
                )
            )
        else:
            rows = run["trades"] + run["skipped"] + run["unresolved"]
            common = {k: run[k] for k in ("run_id", "data_version", "source", "engine")}
            cols = list(common) + [
                "mode",
                "data_class",
                "variant",
                "split",
                "decision_at",
                "status",
                "reason",
            ]
            cols += sorted({k for r in rows for k in r} - set(cols))
            writer = csv.DictWriter(out, fieldnames=cols)
            writer.writeheader()
            for row in sorted(rows, key=lambda r: (r["decision_at"], r["variant"])):
                writer.writerow({k: clean_cell(v) for k, v in {**row, **common}.items()})
        out.close()
        cleanup.pop_all()
    return {"run_id": run["run_id"], "path": str(target), "mode": "BACKTEST", "data_class": run["data_class"]}


def dispatch(db, action, args):
    schema(db)
    if action in ("replay_fixture", "replay_import"):
        return compare_and_save(
            db, read_file(FIXTURE if action == "replay_fixture" else args["path"]), LocalSingleLeg()
        )
    if action == "replay_open":
        return saved_run(db, args["run_id"])
    if action == "replay_runs":
        rows = db.execute("""SELECT run_id,r.data_version,recorded_at,source,data_class,engine FROM desk_replay_run r
                         JOIN desk_replay_dataset d USING(data_version) ORDER BY recorded_at DESC,run_id""")
        keys = ("run_id", "data_version", "recorded_at", "source", "data_class", "engine")
        return {"mode": "BACKTEST", "runs": [dict(zip(keys, row)) for row in rows]}
    if action in ("replay_export", "replay_export_request"):
        return export(db, args, request=action == "replay_export_request")
    raise ValueError("Unknown replay action.")
