"""Read-only Unusual Whales datasets used by Energy Intelligence. No provider keys in desktop processes."""

import json
import math
from datetime import date, datetime, time, timedelta, timezone
from http.client import HTTPConnection, HTTPException
from urllib.parse import urlencode

import store
from markets import checked_symbol

GATEWAY_HOST = "127.0.0.1"
GATEWAY_PORT = 19673
RPC = "/v1/energy/options"
BODY_LIMIT = 4 * 1024 * 1024
BASIC_PLAN = "https://unusualwhales.com/api_lander#api-basic"
# Path templates come from Velo's Unusual Whales catalog. A contract test checks every endpoint and projected field.
# Each operation selects documented fields instead of forwarding arbitrary URL paths or query parameters.
DATASETS = {
    "alerts": (
        "Options flow alerts",
        "/api/option-trades/flow-alerts",
        "created_at ticker option_chain type alert_rule has_sweep total_premium total_ask_side_prem total_bid_side_prem total_size volume open_interest trade_count",
    ),
    "sweeps": (
        "Sweep alerts",
        "/api/option-trades/flow-alerts",
        "created_at ticker option_chain type alert_rule has_sweep total_premium total_ask_side_prem total_bid_side_prem total_size trade_count",
    ),
    "net": (
        "Minute net premium and call/put flow",
        "/api/stock/{ticker}/net-prem-ticks",
        "tape_time date net_call_premium net_put_premium call_volume put_volume net_call_volume net_put_volume close",
    ),
    "volume": (
        "Daily options volume, premium and OI",
        "/api/stock/{ticker}/options-volume",
        "date call_volume put_volume call_premium put_premium net_call_premium net_put_premium call_open_interest put_open_interest bullish_premium bearish_premium",
    ),
    "oi": (
        "Open interest changes",
        "/api/stock/{ticker}/oi-change",
        "curr_date option_symbol curr_oi last_oi oi_diff_plain oi_change volume last_fill last_bid last_ask",
    ),
    "iv": (
        "Volatility and IV rank",
        "/api/stock/{ticker}/volatility/stats",
        "date ticker iv iv_rank iv_low iv_high rv rv_low rv_high",
    ),
    "greeks": (
        "Contract Greeks by strike and expiry",
        "/api/stock/{ticker}/greeks",
        "date expiry strike call_option_symbol put_option_symbol call_delta put_delta call_gamma put_gamma call_vega put_vega call_theta put_theta call_rho put_rho call_vanna put_vanna call_charm put_charm call_volatility put_volatility",
    ),
    "exposure": (
        "Gamma, vanna and charm exposure by strike",
        "/api/stock/{ticker}/spot-exposures/strike",
        "time strike price call_gamma_oi put_gamma_oi call_vanna_oi put_vanna_oi call_charm_oi put_charm_oi call_gamma_vol put_gamma_vol call_vanna_vol put_vanna_vol call_charm_vol put_charm_vol",
    ),
    "levels": (
        "Open-interest gamma walls, flips and magnet",
        "/api/stock/{ticker}/gex-levels",
        "time date source call_wall put_wall gamma_flip gamma_magnet nearby_flips",
    ),
    "dark": (
        "Dark-pool equity prints",
        "/api/darkpool/{ticker}",
        "executed_at trf_executed_at ticker price size premium nbbo_bid nbbo_ask canceled",
    ),
    "chain": (
        "Option chain, last trade and bid/ask",
        "/api/stock/{ticker}/option-contracts",
        "option_symbol last_tape_time last_price nbbo_bid nbbo_ask implied_volatility volume open_interest sweep_volume total_premium delta gamma theta vega rho",
    ),
}
LABELS = {
    "net": "Per-minute premium amounts in USD. Each tick covers that minute.",
    "volume": "Most recent daily summaries returned by the provider, independent of the session selector.",
    "dark": "Off-exchange equity executions. These bid/ask fields refer to the underlying shares.",
    "exposure": "Provider exposure estimates by strike. OI and volume fields use different bases.",
    "chain": "Provider contract snapshot. The last trade timestamp and latest quoted bid/ask can differ. No historical NBBO timestamps are inferred.",
    "greeks": "Select an exact expiration. Contract Greek values differ from dealer positioning estimates.",
    "levels": "Open-interest snapshot for the selected session. Levels may be absent.",
}


FIELD_HELP = {
    "created_at": "Time the provider created the alert.",
    "tape_time": "Minute represented by the flow observation.",
    "time": "Calculation time supplied by the provider.",
    "ticker": "Underlying US-listed security.",
    "option_chain": "Option contract identifier in the alert.",
    "option_symbol": "Provider contract identifier.",
    "type": "Call or put.",
    "alert_rule": "Provider rule that triggered the alert.",
    "has_sweep": "The alert includes at least one sweep.",
    "total_premium": "Reported total option premium in USD.",
    "total_ask_side_prem": "Premium tagged on the ask side.",
    "total_bid_side_prem": "Premium tagged on the bid side.",
    "total_size": "Reported number of option contracts.",
    "trade_count": "Trades grouped into the alert.",
    "open_interest": "Reported outstanding option contracts.",
    "curr_oi": "Open interest in the current report.",
    "last_oi": "Open interest in the preceding report.",
    "oi_diff_plain": "Change in the number of open contracts.",
    "nbbo_ask": "National best offer reported by the provider.",
    "nbbo_bid": "National best bid reported by the provider.",
    "last_tape_time": "Time of the last trade. Quote time may differ.",
    "trf_executed_at": "Time recorded by the trade reporting facility.",
    "last_price": "Price of the last reported option trade.",
    "strike": "Contract strike or exposure bucket in USD.",
    "price": "Provider reference price in USD.",
    "gamma_flip": "Interpolated price where modeled net gamma crosses zero.",
    "gamma_magnet": "Strike with greatest absolute net gamma exposure.",
    "nearby_flips": "Nearby estimated zero gamma crossings.",
    "call_wall": "Provider call wall above spot.",
    "put_wall": "Provider put wall below spot.",
    "source": "Provider’s exposure basis.",
    "expiry": "Contract expiration date.",
    "date": "Provider trading session.",
    "net_call_premium": "Net call premium for the reported interval, in USD.",
    "net_put_premium": "Net put premium for the reported interval, in USD.",
    "put_volume": "Reported put contract volume.",
    "call_volume": "Reported call contract volume.",
    "volume": "Reported volume for this dataset.",
    "iv": "Implied volatility.",
    "rv": "Realized volatility.",
    "iv_rank": "Provider-reported IV rank.",
}


def field_help(field):
    parts = field.split("_")
    if len(parts) == 3 and parts[0] in ("call", "put") and parts[2] in ("oi", "vol"):
        definitions = {
            "gamma": "sensitivity of delta to price",
            "vanna": "sensitivity of delta to volatility",
            "charm": "change in delta with the passage of time",
        }
        if parts[1] in definitions:
            basis = "open interest" if parts[2] == "oi" else "trading volume"
            return f"{parts[0].title()} {parts[1]} exposure from {basis} ({definitions[parts[1]]})."
    return FIELD_HELP.get(field, "")


def operations():
    return [
        {
            "id": k,
            "name": v[0],
            "path": v[1],
            "schema": [{"field": f, "description": field_help(f)} for f in v[2].split()],
            "notes": LABELS.get(k, ""),
            "needs_expiry": k == "greeks",
            "optional_expiry": k == "chain",
            "uses_date": k != "volume",
        }
        for k, v in DATASETS.items()
    ]


def parse_date(value):
    result = date.fromisoformat(str(value))
    if result.isoformat() != value:
        raise ValueError("Choose an ISO date.")
    return result


def ny_midnight(day):
    # All available Basic history follows the 2007 US DST rule. Midnight on a switch day uses the old offset.
    march = date(day.year, 3, 8)
    november = date(day.year, 11, 1)
    begins = march + timedelta(days=(6 - march.weekday()) % 7)
    ends = november + timedelta(days=(6 - november.weekday()) % 7)
    offset = -4 if begins < day <= ends else -5
    return datetime.combine(day, time.min, timezone(timedelta(hours=offset)))


def route(args):
    if not isinstance(args, dict) or set(args) - {"operation", "symbol", "session", "expiry"}:
        raise ValueError("Unexpected options request parameters.")
    symbol = checked_symbol(args.get("symbol"))
    operation = args.get("operation")
    if operation not in DATASETS:
        raise ValueError("Choose an energy options dataset.")
    path = DATASETS[operation][1].format(ticker=symbol)
    params = {}
    if operation != "volume":
        session = parse_date(args.get("session"))
        if session.year < 2007 or session > datetime.now(timezone.utc).date():
            raise ValueError("Choose a current or historical US session.")
        params["date"] = session.isoformat()
    if operation in ("alerts", "sweeps"):
        params = {
            "ticker_symbol": symbol,
            "limit": "50",
            "newer_than": (ny_midnight(session) - timedelta(microseconds=1)).isoformat(),
            "older_than": ny_midnight(session + timedelta(days=1)).isoformat(),
        }
        if operation == "sweeps":
            params["is_sweep"] = "true"
    if operation in ("chain", "greeks") and (args.get("expiry") or operation == "greeks"):
        expiry = parse_date(args.get("expiry"))
        if expiry < session:
            raise ValueError("Expiration must be on or after the session.")
        params["expiry"] = expiry.isoformat()
    if operation == "levels":
        params["source"] = "oi"
    if operation in ("chain", "oi", "dark", "exposure"):
        params["limit"] = "100"
    if operation == "volume":
        params["limit"] = "30"
    return path + "?" + urlencode(params)


def normalized(args, payload, received):
    raw = payload.get("data") if isinstance(payload, dict) else None
    if isinstance(raw, dict):
        raw = [raw]
    if not isinstance(raw, list):
        raise ValueError("Provider returned an unexpected data format.")
    key = args["operation"]
    fields = DATASETS[key][2].split()
    symbol = checked_symbol(args["symbol"])
    rows = []
    for item in raw:
        if not isinstance(item, dict):
            raise ValueError("Provider returned an unexpected row.")
        if any(item.get(f) and str(item[f]).upper() != symbol for f in ("ticker", "underlying_symbol")):
            raise ValueError("Provider returned a different underlying.")
        if key in ("iv", "levels", "greeks", "net") and item.get("date") and item["date"] != args["session"]:
            raise ValueError("Provider returned a different session.")
        if key == "greeks" and item.get("expiry") and item["expiry"] != args.get("expiry"):
            raise ValueError("Provider returned a different expiry.")
        if key == "levels" and item.get("source") != "oi":
            raise ValueError("Provider returned a different exposure basis.")
        if key == "sweeps" and item.get("has_sweep") is False:
            continue
        row = {f: item[f] for f in fields if item.get(f) is not None}
        if row:
            rows.append(row)
    if raw and not rows and key != "sweeps":
        raise ValueError("Provider returned no documented fields for this request.")
    return {
        "operation": key,
        "symbol": symbol,
        "requested_session": args.get("session") if key != "volume" else None,
        "expiry": args.get("expiry") if key in ("chain", "greeks") else None,
        "rows": rows[:500],
        "returned": len(rows),
        "fields": fields,
        "source": "Unusual Whales REST",
        "endpoint": DATASETS[key][1],
        "retrieved_at": received,
        "cached": False,
    }


def local_request(path, args):
    conn = HTTPConnection(GATEWAY_HOST, GATEWAY_PORT, timeout=18)
    try:
        conn.request(
            "POST", path, json.dumps(args), {"Content-Type": "application/json", "X-Velo-Energy": "1"}
        )
        reply = conn.getresponse()
        body = reply.read(BODY_LIMIT + 1)
        if len(body) > BODY_LIMIT:
            raise ValueError("Energy options response exceeds the local size limit.")
        payload = json.loads(body)
        if reply.status != 200:
            raise ValueError(str(payload.get("error", "Energy options gateway error."))[:280])
        if not isinstance(payload, dict):
            raise ValueError("The local gateway returned an invalid response.")
        return payload
    except (OSError, HTTPException) as e:
        raise ValueError(
            "The optional local energy data gateway is offline or timed out. Watchlists and licensed CSV histories work without it."
        ) from e
    finally:
        conn.close()


def fetch_through_gateway(args):
    route(args)
    result = local_request(RPC, args)
    if (
        result.get("symbol") != checked_symbol(args["symbol"])
        or result.get("operation") != args["operation"]
        or not isinstance(result.get("rows"), list)
    ):
        raise ValueError("The local gateway returned a different request or dataset.")
    return result


def record_daily_options(db, result):
    """Expose provider daily summaries for alerts and point-in-time research only after actual retrieval."""
    if result["operation"] != "volume":
        return 0
    rows = []
    units = {
        "call_volume": "contracts",
        "put_volume": "contracts",
        "call_open_interest": "contracts",
        "put_open_interest": "contracts",
        "net_call_premium": "USD",
        "net_put_premium": "USD",
        "call_premium": "USD",
        "put_premium": "USD",
    }
    for row in result["rows"]:
        if not row.get("date"):
            continue
        for field, unit in units.items():
            if row.get(field) is None:
                continue
            value = float(row[field])
            if not math.isfinite(value):
                raise ValueError("Provider returned a nonfinite daily statistic.")
            rows.append(
                {
                    "series_id": f"UW:{result['symbol']}:{field.upper()}",
                    "value": value,
                    "unit": unit,
                    "frequency": "daily",
                    "period": row["date"],
                    "provider": "Unusual Whales",
                    "evidence": f"https://api.unusualwhales.com/api/stock/{result['symbol']}/options-volume",
                }
            )
    return store.ingest(db, rows) if rows else 0
