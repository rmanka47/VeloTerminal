"""Alpha Vantage compact end-of-day bars requested through the optional local gateway."""

import json
from collections import OrderedDict
from http.client import HTTPSConnection
from time import monotonic
from urllib.parse import urlencode

import energy_options
from markets import checked_symbol, valid_bar
from store import now

RPC = "/v1/energy/daily-prices"


def fetch_prices(symbol):
    result = energy_options.local_request(RPC, {"symbol": checked_symbol(symbol)})
    if (
        result.get("symbol") != symbol
        or not isinstance(result.get("bars"), list)
        or not 0 < len(result["bars"]) <= 100
    ):
        raise ValueError("The price gateway returned an unexpected daily series.")
    return result


class DailyGateway:
    def __init__(self, key):
        self.key = key
        self.cache = OrderedDict()
        self.paused_until = 0

    def fetch(self, args):
        if not isinstance(args, dict) or set(args) != {"symbol"}:
            raise ValueError("Unexpected daily price parameters.")
        symbol = checked_symbol(args["symbol"])
        if not self.key:
            return 503, {
                "error": "The gateway was started without Alpha Vantage. Enable its free-key price provider."
            }
        at = monotonic()
        cache = self.cache.get(symbol)
        if cache and at - cache[0] < 900:
            return 200, dict(cache[1], cached=True)
        if at < self.paused_until:
            return 429, {"error": "Alpha Vantage is rate limited. Try later."}
        query = urlencode(
            {
                "function": "TIME_SERIES_DAILY",
                "outputsize": "compact",
                "datatype": "json",
                "symbol": symbol,
                "apikey": self.key,
            }
        )
        conn = HTTPSConnection("www.alphavantage.co", timeout=12)
        try:
            conn.request(
                "GET",
                "/query?" + query,
                headers={"Accept": "application/json", "User-Agent": "Velo-Energy/5"},
            )
            reply = conn.getresponse()
            if reply.status != 200:
                if reply.status in (429, 503):
                    try:
                        delay = int(reply.getheader("Retry-After", "60"))
                    except (ValueError, TypeError):
                        delay = 60
                    self.paused_until = monotonic() + max(1, delay)
                return reply.status if 400 <= reply.status < 600 else 502, {
                    "error": "Alpha Vantage request failed (HTTP " + str(reply.status) + ")."
                }
            body = reply.read(512 * 1024 + 1)
            if len(body) > 512 * 1024:
                return 502, {"error": "Alpha Vantage price response exceeded its limit."}
            payload = json.loads(body)
            if "Information" in payload or "Note" in payload:
                self.paused_until = monotonic() + 60
                return 429, {
                    "error": "Alpha Vantage signaled a quota or access limit. Check the server key and its daily allowance."
                }
            raw = payload.get("Time Series (Daily)")
            if (
                not isinstance(raw, dict)
                or not 0 < len(raw) <= 100
                or payload.get("Meta Data", {}).get("2. Symbol", "").upper() != symbol
            ):
                return 502, {"error": "Alpha Vantage returned no matching compact daily series."}
            received = now()
            bars = []
            for day, entry in sorted(raw.items()):
                o, h, l, c, v = (
                    float(entry[k]) for k in ("1. open", "2. high", "3. low", "4. close", "5. volume")
                )
                valid_bar(day, o, h, l, c, v, received)
                bars.append({"date": day, "open": o, "high": h, "low": l, "close": c, "volume": v})
            result = {"symbol": symbol, "retrieved_at": received, "bars": bars, "cached": False}
            self.cache[symbol] = (at, result)
            self.cache.move_to_end(symbol)
            while len(self.cache) > 32:
                self.cache.popitem(last=False)
            return 200, result
        finally:
            conn.close()
