"""Point-in-time research on one fundamental series and one explicitly selected asset."""

from bisect import bisect_left, bisect_right, insort
from collections import Counter, defaultdict
from datetime import date, datetime, time, timedelta, timezone
from itertools import groupby
from math import comb, erfc, isfinite, sqrt
from random import Random
from statistics import fmean, median, stdev

UTC = timezone.utc  # noqa: UP017 - Python 3.10 workers are supported
HORIZONS = (1, 3, 5, 10, 20)
LAGS = (-5, -1, 0, 1, 3, 5, 10, 20)


def _stamp(value):
    t = datetime.fromisoformat(str(value).replace("Z", "+00:00"))  # noqa: FURB162 - Python 3.10
    if t.tzinfo is None:
        raise ValueError("Timestamps require UTC or an explicit offset.")
    return t.astimezone(UTC)


def _day(value):
    return date.fromisoformat(str(value))


def _num(value):
    if isinstance(value, bool):
        raise TypeError("Boolean is not a numeric quote or observation.")
    x = float(value)
    if not isfinite(x):
        raise ValueError("Values must be finite.")
    return x


def _z(value, prior):
    deviation = stdev(prior) if len(prior) > 1 else 0
    return (value - fmean(prior)) / deviation if deviation > 0 else None


def _pct(n, d):
    return 100 * n / d if d else None


def _feature(dates, snapshot, period, c):
    i = bisect_left(dates, period)
    transform = c["transform"]

    def transformed(j):
        value = snapshot[dates[j]]["value"]
        if transform == "level":
            return value
        if not j:
            return None
        current, previous = dates[j], dates[j - 1]
        gap = (current - previous).days
        frequency = snapshot[current]["frequency"].lower()
        months = (current.year - previous.year) * 12 + current.month - previous.month
        if (
            (frequency.startswith("week") and not 6 <= gap <= 8)
            or (frequency.startswith("month") and months != 1)
            or (frequency.startswith("year") and not 364 <= gap <= 367)
            or (frequency.startswith("day") or frequency == "daily")
            and gap > 4
        ):
            return None
        prev = snapshot[previous]["value"]
        if transform == "change":
            return value - prev
        return 100 * (value / prev - 1) if prev > 0 else None

    value = transformed(i)
    sample = [v for j in range(max(0, i - c["window"]), i) if (v := transformed(j)) is not None]
    pct = zscore = seasonal = None
    if len(sample) >= c["min_history"] and value is not None:
        zscore = _z(value, sample)
        pct = 100 * (sum(x < value for x in sample) + 0.5 * sum(x == value for x in sample)) / len(sample)
    # Look for prior years in the same calendar month for monthly series or the
    # same part of the year (+/- 15 calendar days) for daily/weekly observations.
    row = snapshot[period]
    seasonal_sample, years = [], set()
    for j in range(i - 1, -1, -1):
        d = dates[j]
        if d.year < period.year - 10:
            break
        if d.year == period.year:
            continue
        if row["frequency"].lower().startswith("month"):
            near = d.month == period.month
        else:
            distance = abs((date(2000, d.month, d.day) - date(2000, period.month, period.day)).days)
            near = min(distance, 366 - distance) <= 15
        if near and (x := transformed(j)) is not None:
            seasonal_sample.append(x)
            years.add(d.year)
    if len(years) >= 3 and len(seasonal_sample) >= 5 and value is not None:
        seasonal = _z(value, seasonal_sample)
    regime = (
        "insufficient history" if pct is None else "high" if pct >= 80 else "low" if pct <= 20 else "middle"
    )
    return {
        "period": period.isoformat(),
        "value": row["value"],
        "feature_value": value,
        "available_at": row["known"].isoformat(),
        "unit": row["unit"],
        "transform": transform,
        "zscore": zscore,
        "percentile": pct,
        "seasonal_zscore": seasonal,
        "seasonal_n": len(seasonal_sample),
        "history_n": len(sample),
        "regime": regime,
        "positive_anomaly": zscore is not None and zscore >= c["threshold"],
        "negative_anomaly": zscore is not None and zscore <= -c["threshold"],
        "basis": row["basis"],
    }


def _timeline(observations, c, diag):
    rows = []
    identity = set()
    for item in observations:
        if item.get("series_id") != c["series_id"]:
            continue
        known = _stamp(item["available_at"])
        if known > c["as_of"]:
            continue
        period = _day(item["period"])
        pub = _stamp(item["published_at"]) if item.get("published_at") else None
        ingest = _stamp(item["ingested_at"]) if item.get("ingested_at") else None
        basis = item.get("basis") or "first observed locally"
        if basis == "release archive":
            if not pub or not item.get("evidence"):
                raise ValueError("Original-release records require a publication timestamp and evidence.")
            if known < pub:
                raise ValueError("A release cannot be known before publication.")
        elif basis in (
            "archive · conservative next-day bound",
            "latest available of both legs",
            "bundled snapshot receipt",
        ):
            if not item.get("evidence"):
                raise ValueError("Point-in-time derived dates require a source and availability evidence.")
        elif not ingest or known < ingest:
            raise ValueError("Revised or undated history cannot be backdated before local ingestion.")
        if (pub and known < pub) or period > known.date():
            raise ValueError("Observation period or publication falls after its availability.")
        identity.add((item["unit"], item["provider"], item["frequency"]))
        rows.append(
            {
                "period": period,
                "known": known,
                "value": _num(item["value"]),
                "unit": item["unit"],
                "basis": basis,
                "frequency": item["frequency"],
            }
        )
    if len(identity) > 1:
        raise ValueError("A series cannot mix units, providers or frequencies.")
    rows.sort(key=lambda r: (r["known"], r["period"]))
    records, snapshot, dates = [], {}, []
    earliest = None
    for known, batch in groupby(rows, key=lambda r: r["known"]):
        prev_latest = dates[-1] if dates else None
        changes = {}
        for r in batch:
            if r["period"] in changes and changes[r["period"]]["value"] != r["value"]:
                raise ValueError("Conflicting values for the same period and vintage.")
            changes[r["period"]] = r
        for period, r in changes.items():
            if period not in snapshot:
                insort(dates, period)
            snapshot[period] = r
        # A backfill with many years at one timestamp can yield at most one
        # current decision. Corrections to older periods update future baselines.
        if prev_latest is None or dates[-1] > prev_latest or dates[-1] in changes:
            point = _feature(dates, snapshot, dates[-1], c)
            point["available_at"] = known.isoformat()
            records.append(point)
            earliest = earliest or known
    diag.update(
        observations=len(rows),
        periods=len(dates),
        release_decisions=len(records),
        earliest_decision=earliest.isoformat() if earliest else None,
    )
    latest = _feature(dates, snapshot, dates[-1], c) if dates else {}
    if latest:
        latest["observation_available_at"] = latest["available_at"]
        latest["available_at"] = rows[-1]["known"].isoformat()
        latest["as_of"] = c["as_of"].isoformat()
    return latest, records


def _bars(prices, c):
    out = {}
    asset = c["asset"]
    providers = set()
    for row in prices:
        if row.get("symbol") and str(row["symbol"]).upper() != asset.upper():
            raise ValueError("The price history contains a different asset.")
        d = _day(row["date"])
        # A date alone has no guaranteed close time. A same-day partial bar
        # cannot be treated as a historical close during an intraday replay.
        if row.get("close_at"):
            close_at = _stamp(row["close_at"])
            if close_at > c["as_of"]:
                continue
        elif d >= c["as_of"].date():
            continue
        providers.add((row.get("source"), row.get("adjustment")))
        if len(providers) > 1:
            raise ValueError("The price series mixes data sources or corporate-action adjustment bases.")
        b = {
            k: (_num(row[k]) if row.get(k) not in ("", None) else None)
            for k in ("open", "high", "low", "close")
        }
        if b["close"] is None:
            raise ValueError("A price bar requires a close.")
        vals = [x for x in (b["open"], b["close"]) if x is not None]
        if (b["high"] is not None and b["high"] < max(vals)) or (
            b["low"] is not None and b["low"] > min(vals)
        ):
            raise ValueError("OHLC bounds are inconsistent.")
        if d in out and out[d] != b:
            raise ValueError("Conflicting daily bars for one date.")
        out[d] = b
    dates = sorted(out)
    return dates, [out[d] for d in dates]


def _entries(records, dates, c):
    # Always wait for a following calendar date, even for premarket releases,
    # because dates in daily OHLC do not identify an executable timestamp.
    entries = {}
    missing = 0
    for r in records:
        if r["zscore"] is None:
            continue
        known = _stamp(r["available_at"]).date()
        i = bisect_right(dates, known)
        if i == len(dates) or (dates[i] - known).days > c["max_entry_delay_days"]:
            missing += 1
            continue
        entries[i] = r  # one position opportunity per session, latest available signal
    return sorted(entries.items()), missing


def _outcome(i, h, bars, dates, side, max_gap):
    use_open = bars[i]["open"] is not None
    start = bars[i]["open"] if use_open else bars[i]["close"]
    end = i + h - 1 if use_open else i + h
    if (
        end >= len(bars)
        or start <= 0
        or any((dates[k] - dates[k - 1]).days > max_gap for k in range(i + 1, end + 1))
    ):
        return None
    if any(bars[k]["close"] <= 0 for k in range(i, end + 1)):
        return None
    route = bars[i if use_open else i + 1 : end + 1]
    high_low = bool(route) and all(b["high"] is not None and b["low"] is not None for b in route)
    mfe = mae = None
    if high_low:
        hi = max([start] + [b["high"] for b in route])
        lo = min([start] + [b["low"] for b in route])
        moves = [100 * side * (x / start - 1) for x in (hi, lo)]
        mfe, mae = max(moves), min(moves)
    return {
        "i": i,
        "end": end,
        "entry": start,
        "close_entry": not use_open,
        "return_pct": 100 * side * (bars[end]["close"] / start - 1),
        "mfe": mfe,
        "mae": mae,
    }


def _nonoverlap(events):
    kept = []
    for x in events:
        if not kept or x["i"] > kept[-1]["end"]:
            kept.append(x)
    return kept


def _sign_p(returns):
    valid = [x for x in returns if x != 0]
    n = len(valid)
    if n < 5:
        return None
    k = sum(x > 0 for x in valid)
    k = min(k, n - k)
    if n > 500:
        return min(1.0, erfc((n / 2 - k - 0.5) / sqrt(n / 2)))
    return min(1.0, 2 * sum(comb(n, j) for j in range(k + 1)) / (2**n))


def _holm(rows):
    eligible = sorted((r["p_value"], i) for i, r in enumerate(rows) if r["p_value"] is not None)
    max_so_far = 0.0
    for j, (p, i) in enumerate(eligible):
        max_so_far = max(max_so_far, min(1.0, (len(eligible) - j) * p))
        rows[i]["adjusted_p"] = max_so_far


def _ci(values):
    if len(values) < 8:
        return None, None
    rng = Random(27019)
    # Circular blocks retain local dependence among the non-overlapping events.
    n = len(values)
    block = max(2, round(n ** (1 / 3)))
    samples = []
    for _ in range(399):
        total = 0.0
        for first in range(0, n, block):
            start = rng.randrange(n)
            total += sum(values[(start + j) % n] for j in range(min(block, n - first)))
        samples.append(total / n)
    samples.sort()
    return samples[9], samples[389]


def _trigger(r, c, threshold):
    z = r["zscore"]
    return (
        z >= threshold
        if c["tail"] == "high"
        else z <= -threshold
        if c["tail"] == "low"
        else abs(z) >= threshold
    )


def _event_studies(entries, dates, bars, c):
    groups = []
    for h in HORIZONS:
        raw = []
        for i, r in entries:
            if _trigger(r, c, c["threshold"]):
                outcome = _outcome(i, h, bars, dates, c["direction"], c["max_entry_delay_days"])
                if outcome:
                    raw.append(outcome)
        kept = _nonoverlap(raw)
        ret = [e["return_pct"] for e in kept]
        low, high = _ci(ret)
        fav = [e["mfe"] for e in kept if e["mfe"] is not None]
        adv = [e["mae"] for e in kept if e["mae"] is not None]
        groups.append(
            {
                "horizon": h,
                "n": len(ret),
                "overlapping_n": len(raw) - len(kept),
                "mean_return_pct": fmean(ret) if ret else None,
                "median_return_pct": median(ret) if ret else None,
                "hit_rate_pct": _pct(sum(v > 0 for v in ret), len(ret)),
                "ci95_low_pct": low,
                "ci95_high_pct": high,
                "mfe_pct": fmean(fav) if fav else None,
                "mae_pct": fmean(adv) if adv else None,
                "excursion_n": len(fav),
                "p_value": _sign_p(ret),
                "adjusted_p": None,
            }
        )
    return groups


def _correlations(entries, dates, bars, c):
    results = []
    for lag in LAGS:
        x, y = [], []
        for i, r in entries:
            j = i + lag
            if 0 <= j < len(bars):
                out = _outcome(j, 1, bars, dates, 1, c["max_entry_delay_days"])
                if out:
                    x.append(r["zscore"])
                    y.append(out["return_pct"])
        n = len(x)
        corr = p = None
        if n >= 8:
            mean_x, mean_y = fmean(x), fmean(y)
            a = [v - mean_x for v in x]
            b = [v - mean_y for v in y]
            denominator = sqrt(sum(v * v for v in a) * sum(v * v for v in b))
            if denominator:
                corr = max(-1.0, min(1.0, sum(u * v for u, v in zip(a, b)) / denominator))
                shifts = list(range(1, n))
                if len(shifts) > 199:
                    shifts = Random(291).sample(shifts, 199)
                extremes = sum(
                    abs(sum(v * b[(j + k) % n] for j, v in enumerate(a)) / denominator) >= abs(corr) - 1e-12
                    for k in shifts
                )
                p = (extremes + 1) / (len(shifts) + 1)
        results.append(
            {
                "lag_sessions": lag,
                "n": n,
                "pearson": corr,
                "p_value": p,
                "adjusted_p": None,
            }
        )
    return results


def _net(trade, bars, c):
    # Fees and slippage are charged on both entry and exit notionals.
    cost = (c["fee_bps"] + c["slippage_bps"]) / 10000
    ratio = bars[trade["end"]]["close"] / trade["entry"]
    return (trade["return_pct"] - 100 * cost * (1 + ratio)) / (1 + cost)


def _metrics(trades, bars, begin, end, c):
    equity = peak = 1.0
    worst = 0.0
    daily = []
    trade_net = []
    starts = {t["i"]: t for t in trades}
    active = None
    exposure = 0
    cost = (c["fee_bps"] + c["slippage_bps"]) / 10000
    for i in range(begin, end):
        previous = equity
        if i in starts:
            active = starts[i]
            capital = equity
        if active:
            ratio = bars[i]["close"] / active["entry"]
            at_exit = i == active["end"]
            net = (c["direction"] * (ratio - 1) - cost * (1 + ratio * at_exit)) / (1 + cost)
            equity = max(0.0, capital * (1 + net))
            exposure += 1
            if at_exit or equity == 0:
                trade_net.append(100 * (equity / capital - 1))
                active = None
        daily.append(equity / previous - 1 if previous else 0.0)
        peak = max(peak, equity)
        worst = min(worst, equity / peak - 1)
        if equity == 0:
            break
    profits = sum(v for v in trade_net if v > 0)
    losses = -sum(v for v in trade_net if v < 0)
    sd = stdev(daily) if len(daily) > 1 else 0.0
    downside = sqrt(fmean(min(0.0, v) ** 2 for v in daily)) if daily else 0.0
    annual = c["annual_sessions"]
    return {
        "trades": len(trade_net),
        "sessions": len(daily),
        "total_return_pct": 100 * (equity - 1),
        "win_rate_pct": _pct(sum(v > 0 for v in trade_net), len(trade_net)),
        "expectancy_pct": fmean(trade_net) if trade_net else None,
        "profit_factor": profits / losses if losses else None,
        "max_drawdown_pct": 100 * worst,
        "sharpe": sqrt(annual) * fmean(daily) / sd if sd else None,
        "sortino": sqrt(annual) * fmean(daily) / downside if downside else None,
        "exposure_pct": _pct(exposure, len(daily)),
        "fee_bps_per_side": c["fee_bps"],
        "slippage_bps_per_side": c["slippage_bps"],
        "ending_equity_multiple": equity,
    }


def _walk_forward(entries, dates, bars, c):
    missing = {
        "status": "insufficient_history",
        "reason": "Need at least 50 distinct scored sessions with mature labels.",
        "folds": [],
    }
    h = c["horizon"]
    outcomes = {}
    for i, _ in entries:
        t = _outcome(i, h, bars, dates, c["direction"], c["max_entry_delay_days"])
        if t:
            outcomes[i] = t
    points = entries
    if len(points) < 50 or len(outcomes) < 50:
        return missing, {"status": missing["status"], "reason": missing["reason"]}, []
    thresholds = sorted({c["threshold"], 1.0, 1.5, 2.0})
    folds, held_out = [], []
    n = len(points)
    start = points[6 * n // 10][0]

    def positions(section, stop, threshold):
        return _nonoverlap(
            [
                outcomes[i]
                for i, r in section
                if i in outcomes and outcomes[i]["end"] < stop and _trigger(r, c, threshold)
            ]
        )

    for fold in range(4):
        v = (5 + fold) * n // 10
        t = (6 + fold) * n // 10
        end = (7 + fold) * n // 10 if fold < 3 else n
        val_start, test_start = points[v][0], points[t][0]
        stop = points[end][0] if end < n else len(dates)
        rankings = []
        for threshold in thresholds:
            train = positions(points[:v], val_start, threshold)
            if len(train) >= 3:
                rankings.append((fmean(_net(x, bars, c) for x in train), -threshold, train))
        # Training screens the candidate grid. Validation chooses among the
        # two largest training estimates, before any test return is inspected.
        finalists = []
        for train_mean, neg_threshold, train in sorted(rankings, key=lambda x: (x[0], x[1]), reverse=True)[
            :2
        ]:
            val = positions(points[v:t], test_start, -neg_threshold)
            if len(val) >= 2:
                finalists.append((fmean(_net(x, bars, c) for x in val), neg_threshold, train, val))
        record = {
            "train_through": dates[val_start - 1].isoformat(),
            "validation_from": dates[val_start].isoformat(),
            "validation_through": dates[test_start - 1].isoformat(),
            "test_from": dates[test_start].isoformat(),
            "test_through": dates[stop - 1].isoformat(),
            "candidates": len(thresholds),
        }
        if not finalists:
            record.update(status="insufficient_calibration", threshold=None, test_n=0)
        else:
            _, neg_threshold, train, val = max(finalists, key=lambda row: (row[0], row[1]))
            trades = positions(points[t:end], stop, -neg_threshold)
            held_out.extend(trades)
            record.update(
                status="scored",
                threshold=-neg_threshold,
                train_n=len(train),
                validation_n=len(val),
                test_n=len(trades),
                test_mean_net_pct=fmean(_net(x, bars, c) for x in trades) if trades else None,
            )
        folds.append(record)
    walk = {
        "status": "scored" if held_out else "insufficient_trades",
        "horizon": h,
        "direction": "long" if c["direction"] == 1 else "short",
        "folds": folds,
        "held_out_trades": len(held_out),
        "threshold_candidates": thresholds,
    }
    if not c["tradable"]:
        back = {
            "status": "reference_only",
            "reason": "The selected price history is a reference. Supply verified tradable daily bars to model execution.",
        }
    elif not held_out:
        back = {
            "status": "insufficient_trades",
            "reason": "No tested trades remained after calibration and time-boundary purging.",
        }
    elif any(t["close_entry"] for t in held_out):
        back = {
            "status": "missing_open",
            "reason": "Session-open prices are required for the executable underlying strategy.",
        }
    else:
        end = len(dates)
        back = {"status": "modeled", **_metrics(held_out, bars, start, end, c)}
    return walk, back, held_out


def _option_backtest(quotes, windows, dates, c):
    if not quotes:
        return {
            "status": "needs_option_quotes",
            "reason": "Supply historical two-sided option quotes with contract metadata, sizes and timestamps.",
        }
    symbol = c["asset"].strip().upper()
    if symbol in ("WTI", "BRENT"):
        return {
            "status": "reference_only",
            "reason": "This physical spot assessment has no listed option chain. Select the precise option underlying and its matching price history.",
        }
    if not symbol or symbol != str(c.get("option_underlying", symbol)).strip().upper():
        raise ValueError("Option quotes must use the same underlying as the matched price history.")
    qtype = "call" if c["direction"] > 0 else "put"
    groups = defaultdict(list)
    contract_keys = {}
    unique = {}
    for row in quotes:
        if str(row["underlying"]).upper() != symbol:
            raise ValueError("Option quote underlying does not match selected option underlying.")
        when = _stamp(row["timestamp"])
        if when > c["as_of"]:
            continue
        contract = str(row["option_symbol"]).strip()
        kind = str(row["type"]).lower()
        expiry = _day(row["expiration"])
        bid, ask, strike, spot, bsize, asize, mult = (
            _num(row[k])
            for k in (
                "bid",
                "ask",
                "strike",
                "underlying_price",
                "bid_size",
                "ask_size",
                "multiplier",
            )
        )
        if (
            not contract
            or kind not in ("call", "put")
            or min(ask, strike, spot, mult) <= 0
            or min(bid, bsize, asize) < 0
            or bid > ask
            or expiry < when.date()
        ):
            raise ValueError("Invalid contract, expiration or two-sided option quote.")
        key = (kind, expiry, strike, mult)
        if contract_keys.setdefault(contract, key) != key:
            raise ValueError("An option symbol has conflicting contract specifications.")
        volume = _num(row["volume"]) if row.get("volume") not in (None, "") else None
        oi = _num(row["open_interest"]) if row.get("open_interest") not in (None, "") else None
        if min(bsize, asize) < 0 or any(v is not None and v < 0 for v in (volume, oi)):
            raise ValueError("Liquidity fields cannot be negative.")
        terms = (bid, ask, spot, bsize, asize, volume, oi)
        ix = (when, contract)
        if ix in unique:
            if unique[ix] != terms:
                raise ValueError("Conflicting option quotes for one contract and timestamp.")
            continue
        unique[ix] = terms
        if kind == qtype:
            groups[when.date()].append(
                (
                    when,
                    contract,
                    expiry,
                    strike,
                    spot,
                    bid,
                    ask,
                    bsize,
                    asize,
                    mult,
                    volume,
                    oi,
                )
            )
    if not windows:
        return {
            "status": "insufficient_oos_events",
            "reason": "No out-of-sample signal windows were available for options replay.",
            "trades": 0,
        }
    # A fixed UTC decision clock makes quote freshness auditable across exchanges
    # and DST. The caller must choose a clock during their contract's session.
    entry_clock = time.fromisoformat(c["option_entry_time_utc"])
    exit_clock = time.fromisoformat(c["option_exit_time_utc"])
    targets = c["option_target_dte"]
    max_age = timedelta(minutes=c["option_max_quote_age_minutes"])

    def snapshot(d, clock):
        at = datetime.combine(d, clock, UTC)
        latest = {}
        for q in groups.get(d, ()):
            if at - max_age <= q[0] <= at and (q[1] not in latest or q[0] > latest[q[1]][0]):
                latest[q[1]] = q
        return latest

    def liquid(q):
        _, _, _, _, _, bid, ask, bsize, asize, _, _, _ = q
        return (
            bid > 0
            and min(bsize, asize) >= 1
            and (ask - bid) / ((ask + bid) / 2) <= c["option_max_spread_pct"] / 100
        )

    skip = Counter()
    trades = []
    for index, w in enumerate(windows):
        begin, end = dates[w["i"]], dates[w["end"]]
        chain = []
        for q in snapshot(begin, entry_clock).values():
            if (
                not liquid(q)
                or not c["option_min_dte"] <= (q[2] - begin).days <= c["option_max_dte"]
                or q[2] <= end
            ):
                continue
            if c["option_min_volume"] and (q[10] is None or q[10] < c["option_min_volume"]):
                continue
            if c["option_min_open_interest"] and (q[11] is None or q[11] < c["option_min_open_interest"]):
                continue
            chain.append(q)
        if not chain:
            skip["no_fresh_liquid_entry"] += 1
            continue
        entry = min(
            chain,
            key=lambda q: (
                abs((q[2] - begin).days - targets),
                abs(q[3] / q[4] - 1),
                q[1],
            ),
        )
        exit_quote = snapshot(end, exit_clock).get(entry[1])
        if not exit_quote or not liquid(exit_quote):
            skip["missing_liquid_exit"] += 1
            remaining = len(windows) - index - 1
            if remaining:
                skip["after_unresolved_position"] = remaining
            break
        purchase, sale = entry[6], exit_quote[5]
        mult = entry[9]
        fee = c["option_commission_per_contract"]
        slip = c["option_slippage_per_share"]
        debit = (purchase + slip) * mult + fee
        credit = max(0.0, sale - slip) * mult - fee
        trades.append(
            {
                "contract": entry[1],
                "expiration": entry[2].isoformat(),
                "entry_at": entry[0].isoformat(),
                "exit_at": exit_quote[0].isoformat(),
                "entry_ask": purchase,
                "exit_bid": sale,
                "pnl_per_contract": credit - debit,
                "return_pct": _pct(credit - debit, debit),
            }
        )
    pnl = [t["pnl_per_contract"] for t in trades]
    return {
        "status": "partial_quotes" if skip else "modeled",
        "trades": len(trades),
        "attempted": len(windows),
        "unpriced": dict(skip),
        "pnl_per_one_contract_trades": sum(pnl) if trades else None,
        "mean_return_pct": fmean(t["return_pct"] for t in trades) if trades else None,
        "hit_rate_pct": _pct(sum(x > 0 for x in pnl), len(trades)),
        "executions": trades,
        "reason": "Figures cover priced trades only. An unavailable exit is reported as an unresolved position.",
    }


def analyze(observations, prices, config=None, option_quotes=None):
    """Return JSON-ready statistics. Invalid schemas raise ValueError, missing history is a normal status."""
    c = {
        "window": 52,
        "min_history": 20,
        "threshold": 2.0,
        "direction": 1,
        "tail": "high",
        "transform": "level",
        "asset": "",
        "series_id": "",
        "max_entry_delay_days": 7,
        "horizon": 5,
        "fee_bps": 1.0,
        "slippage_bps": 2.0,
        "tradable": False,
        "annual_sessions": 252,
        "option_target_dte": 30,
        "option_min_dte": 7,
        "option_max_dte": 60,
        "option_min_volume": 0,
        "option_min_open_interest": 0,
        "option_entry_time_utc": "15:00",
        "option_exit_time_utc": "20:00",
        "option_max_quote_age_minutes": 5,
        "option_max_spread_pct": 15.0,
        "option_commission_per_contract": 0.65,
        "option_slippage_per_share": 0.0,
    }
    c.update(config or {})
    if (
        c["direction"] not in (-1, 1)
        or isinstance(c["direction"], bool)
        or c["tail"] not in ("high", "low", "both")
    ):
        raise ValueError("Select direction +1 or -1 and tail high, low, or both.")
    if c["transform"] not in ("level", "change", "pct_change"):
        raise ValueError("Transform must be level, change, or pct_change.")
    for k, lower, upper in [
        ("min_history", 2, 5200),
        ("window", 2, 5200),
        ("max_entry_delay_days", 1, 14),
        ("annual_sessions", 1, 366),
        ("option_target_dte", 1, 730),
        ("option_min_dte", 1, 730),
        ("option_max_dte", 1, 730),
        ("option_min_volume", 0, 100000000),
        ("option_min_open_interest", 0, 100000000),
        ("option_max_quote_age_minutes", 0, 60),
    ]:
        if not isinstance(c[k], int) or isinstance(c[k], bool) or not lower <= c[k] <= upper:
            raise ValueError(f"{k} must be an integer between {lower} and {upper}.")
    if (
        c["min_history"] > c["window"]
        or c["horizon"] not in HORIZONS
        or type(c["tradable"]) is not bool
        or not c["option_min_dte"] <= c["option_target_dte"] <= c["option_max_dte"]
    ):
        raise ValueError("Inconsistent lookback, horizon, tradability or option DTE settings.")
    for k in (
        "threshold",
        "fee_bps",
        "slippage_bps",
        "option_commission_per_contract",
        "option_slippage_per_share",
        "option_max_spread_pct",
    ):
        c[k] = _num(c[k])
        if c[k] < 0:
            raise ValueError(f"{k} cannot be negative.")
    if c["threshold"] == 0 or any(c[k] >= 10000 for k in ("fee_bps", "slippage_bps")):
        raise ValueError("Threshold must be positive and per-side costs must be below 100%.")
    for k in ("option_entry_time_utc", "option_exit_time_utc"):
        if time.fromisoformat(c[k]).tzinfo:
            raise ValueError("Specify the UTC quote clock as HH:MM.")
    if time.fromisoformat(c["option_entry_time_utc"]) >= time.fromisoformat(c["option_exit_time_utc"]):
        raise ValueError("Option exit clock must follow the entry clock.")
    c["as_of"] = _stamp(c["as_of"]) if c.get("as_of") else datetime.now(UTC)
    observations = list(observations)
    symbols = {r["series_id"] for r in observations}
    if not c["series_id"]:
        if len(symbols) > 1:
            raise ValueError("Select one series_id for this research run.")
        c["series_id"] = next(iter(symbols), "")
    prices = list(prices)
    if not c["asset"] and prices:
        labels = {str(r.get("symbol") or "").strip().upper() for r in prices}
        if len(labels) != 1 or not all(labels):
            raise ValueError("Select the asset for these price bars.")
        c["asset"] = labels.pop()
    if c["asset"].strip().upper() in ("WTI", "BRENT"):
        c["tradable"] = False
    diag = {}
    try:
        latest, records = _timeline(observations, c, diag)
        dates, bars = _bars(prices, c)
        entries, unmatched = _entries(records, dates, c)
        events = _event_studies(entries, dates, bars, c)
        correlations = _correlations(entries, dates, bars, c)
        _holm(events + correlations)
        walk, back, windows = _walk_forward(entries, dates, bars, c)
        opt = _option_backtest(option_quotes, windows, dates, c)
    except (KeyError, TypeError, OverflowError) as exc:
        raise ValueError(f"Invalid or incomplete research input: {exc}") from exc
    anomalies = [r for r in records if r["zscore"] is not None and _trigger(r, c, c["threshold"])]
    diag.update(
        price_sessions=len(dates),
        scored_releases=sum(r["zscore"] is not None for r in records),
        matched_scored_sessions=len(entries),
        unmatched_scored_releases=unmatched,
        first_price=dates[0].isoformat() if dates else None,
        last_price=dates[-1].isoformat() if dates else None,
        release_source_counts=dict(Counter(r["basis"] for r in records)),
        fee_bps_per_side=c["fee_bps"],
        slippage_bps_per_side=c["slippage_bps"],
    )
    status = (
        "no_observations"
        if not latest
        else "insufficient_history"
        if latest["zscore"] is None
        else "scored"
        if any(e["n"] for e in events)
        else "descriptive_only"
    )
    return {
        "status": status,
        "series_id": c["series_id"],
        "asset": c["asset"],
        "as_of": c["as_of"].isoformat(),
        "latest": latest,
        "anomalies": anomalies,
        "events": events,
        "correlations": correlations,
        "diagnostics": diag,
        "walk_forward": walk,
        "backtest": back,
        "options_backtest": opt,
        "notes": [
            "Newly downloaded history can describe today's observation. Each historical decision uses only versions available at that time.",
            "Horizon counts observed sessions following availability. Returns use the next observed open or, with close-only data, the next close.",
            "Intervals use circular-block resampling of non-overlapping events. P-values are Holm-adjusted across the horizons and lags in this run.",
            "Positive correlation lags measure the signal before a later one-session return. Negative lags describe preceding returns.",
            "Calendar dates alone cannot confirm official exchange sessions, quote availability, or corporate-action adjustments. Verify the selected price series.",
        ],
    }
