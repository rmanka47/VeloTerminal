"""Screen physical series against a predeclared ticker basket; never assign a trade direction."""

import math

import markets
import research
from store import now as store_now

# Economic exposure mapping only. A return relationship must be separately measured.
BASKETS = {
    "shipping": ("FRO", "STNG", "DHT", "INSW", "TRMD", "CMBT"),
    "refinery": ("VLO", "MPC", "PSX", "XLE"),
    "gasoline": ("VLO", "MPC", "PSX", "USO"),
    "distillate": ("VLO", "MPC", "PSX", "BNO"),
    "production": ("XOM", "CVX", "COP", "EOG", "OIH"),
    "crude": ("USO", "BNO", "XLE", "XOP"),
}


def assess(db, observations, selected, prices_for, config):
    if not observations:
        return []
    family = (
        "shipping"
        if any(x in selected.lower() for x in ("maritime", "port:", "ais:", "tanker", "shipping", "fintraffic"))
        else next((x for x in BASKETS if x in selected.lower()), "crude")
    )
    watch = {r["symbol"]: r for r in markets.market_watchlist(db)}
    rows = []
    for symbol in BASKETS[family]:
        entry = watch.get(symbol)
        if not entry:
            continue
        prices = prices_for(symbol)
        stats = research.analyze(
            observations, prices, dict(config, series_id=selected, asset=symbol, tradable=False)
        )
        h = next((x for x in stats["events"] if x["horizon"] == config.get("horizon", 5)), {})
        latest = stats.get("latest") or {}
        signals = stats["anomalies"]
        option = db.execute(
            """SELECT period,value,available_at FROM observations WHERE series_id=? AND available_at<=?
                             ORDER BY period DESC,available_at DESC LIMIT 1""",
            ("UW:" + symbol + ":NET_CALL_PREMIUM", stats["as_of"].replace("+00:00", "Z")),
        ).fetchone()
        rows.append(
            {
                "symbol": symbol,
                "sector": entry["category"],
                "exposure": entry["exposure"],
                "series": selected,
                "period": latest.get("period"),
                "available_at": latest.get("available_at"),
                "z_score": latest.get("zscore"),
                "screen": "Threshold met"
                if identify(latest, config.get("tail", "high"))
                else "Below threshold / insufficient baseline",
                "evidence_grade": "Exploratory event sample"
                if h.get("n", 0) >= 20
                else "Unvalidated research hypothesis",
                "historical_flags": len(signals),
                "horizon": h.get("horizon"),
                "matched_events": h.get("n", 0),
                "average_return_pct": h.get("mean_return_pct"),
                "median_return_pct": h.get("median_return_pct"),
                "MFE_pct": h.get("mfe_pct"),
                "MAE_pct": h.get("mae_pct"),
                "CI_low_pct": h.get("ci95_low_pct"),
                "CI_high_pct": h.get("ci95_high_pct"),
                "adjusted_p_within_asset": h.get("adjusted_p"),
                "net_call_premium_USD": option[1] if option else None,
                "options_known_at": option[2] if option else None,
                "risk": "Current-list selection and overlapping energy exposures; counting tests across all chosen assets is required.",
                "source": observations[-1]["provider"],
                "source_evidence": observations[-1]["evidence"],
            }
        )
    # Additional Bonferroni family for predeclared ticker basket, retaining the within-asset adjustment.
    n = len(rows)
    for row in rows:
        p = row["adjusted_p_within_asset"]
        row["basket_adjusted_p"] = min(1.0, n * p) if isinstance(p, (float, int)) and math.isfinite(p) else None
    return rows


def identify(latest, tail):
    return bool(
        (tail in ("high", "both") and latest.get("positive_anomaly"))
        or (tail in ("low", "both") and latest.get("negative_anomaly"))
    )


def physical_universe(db, config, meta, read):
    """Rank the latest eligible point in each physical series; show stale coverage explicitly."""
    from datetime import date

    cutoff = date.fromisoformat(str(config.get("as_of") or store_now())[:10])
    result = []
    for series, info in meta.items():
        if series in ("wti_spot", "brent_spot", "wti_minus_brent") or series.startswith(
            ("REL:", "MARKET:", "UW:")
        ):
            continue
        rows = read(series)
        if not rows:
            continue
        scored = research.analyze(rows, [], dict(config, asset="", series_id=series, tradable=False))
        point = scored.get("latest") or {}
        if not point:
            continue
        source = next(r for r in reversed(rows) if r["period"] == point["period"])
        days = (cutoff - date.fromisoformat(point["period"])).days
        cadence = info.get("frequency")
        # Conservative recency labels; actual publication schedules and delays remain visible.
        age_limit = {"daily": 7, "weekly": 21, "monthly": 100, "annual": 550}.get(cadence, 30)
        z = point.get("zscore")
        flagged = identify(point, config.get("tail", "high"))
        family = (
            "shipping"
            if series.lower().startswith(("maritime", "ais", "port")) or "port" in series.lower()
            else next((x for x in BASKETS if x in series.lower()), "crude")
        )
        result.append(
            {
                "series_id": series,
                "name": info.get("name", series),
                "period": point["period"],
                "available_at": point["available_at"],
                "value": point.get("value"),
                "unit": point.get("unit"),
                "zscore": z,
                "percentile": point.get("percentile"),
                "baseline_n": point.get("history_n"),
                "regime": point.get("regime"),
                "days_since_period": days,
                "coverage": "Historical window ended / latest available is stale"
                if days > age_limit
                else "Within recency window",
                "flag": "Insufficient baseline"
                if z is None
                else "Threshold met"
                if flagged
                else "Below threshold",
                "company_basket": ", ".join(BASKETS[family]),
                "source": source["provider"],
                "evidence": source["evidence"],
                "basis": source["basis"],
                "kind": "Descriptive screening; open the series for matched return evidence.",
            }
        )
    result.sort(
        key=lambda r: (
            r["flag"] != "Threshold met",
            r["coverage"] != "Within recency window",
            -abs(r["zscore"] or 0),
        )
    )
    return result
