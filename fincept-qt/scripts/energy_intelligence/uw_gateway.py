"""Operator-run loopback gateway. Run python uw_gateway.py in this directory."""

import argparse
import json
import os
import sys
from collections import OrderedDict
from datetime import datetime, timezone
from email.utils import parsedate_to_datetime
from getpass import getpass
from http.client import HTTPException, HTTPSConnection
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from time import monotonic

sys.path.insert(0, str(Path(__file__).resolve().parent))
import daily_prices
import energy_options as options
from store import now


class Gateway:
    def __init__(self, token):
        self._token = token
        self.cache = OrderedDict()
        self.retry_after = 0

    def fetch(self, args):
        route = options.route(args)
        if not self._token:
            return 503, {"error": "The gateway was started without an Unusual Whales server token."}
        at = monotonic()
        cached = self.cache.get(route)
        if cached and at - cached[0] < 60:
            return 200, dict(cached[1], cached=True)
        if at < self.retry_after:
            return 429, {"error": "Provider requested a cooldown. Please retry later."}
        connection = HTTPSConnection("api.unusualwhales.com", timeout=12)
        try:
            connection.request(
                "GET",
                route,
                headers={
                    "Authorization": "Bearer " + self._token,
                    "Accept": "application/json",
                    "User-Agent": "Velo-Energy/5",
                },
            )
            reply = connection.getresponse()
            if reply.status in (429, 503):
                value = reply.getheader("Retry-After", "60")
                try:
                    seconds = int(value)
                except ValueError:
                    try:
                        seconds = (parsedate_to_datetime(value) - datetime.now(timezone.utc)).total_seconds()
                    except (ValueError, TypeError):
                        seconds = 60
                self.retry_after = monotonic() + max(1, seconds)
            if reply.status != 200:
                reason = {
                    401: "Provider token rejected.",
                    403: "Your plan does not grant access to this dataset.",
                    429: "Provider request limit reached.",
                    503: "Provider temporarily unavailable.",
                }
                return reply.status if 400 <= reply.status < 600 else 502, {
                    "error": reason.get(reply.status, "Provider request failed.")
                    + " HTTP "
                    + str(reply.status)
                }
            body = reply.read(options.BODY_LIMIT + 1)
            if len(body) > options.BODY_LIMIT:
                return 502, {"error": "Provider response exceeded the size limit."}
            result = options.normalized(args, json.loads(body), now())
            self.cache[route] = (at, result)
            self.cache.move_to_end(route)
            while len(self.cache) > 20:
                self.cache.popitem(last=False)
            return 200, result
        finally:
            connection.close()


class Handler(BaseHTTPRequestHandler):
    server_version = "VeloEnergy"

    def setup(self):
        super().setup()
        self.connection.settimeout(5)

    def log_message(self, *args):
        pass

    def do_POST(self):
        payload = {"error": "The local Energy options request is invalid."}
        status = 400
        valid = (
            self.path in (options.RPC, daily_prices.RPC)
            and self.headers.get("Host") == f"{options.GATEWAY_HOST}:{options.GATEWAY_PORT}"
            and self.headers.get("X-Velo-Energy") == "1"
            and self.headers.get("Content-Type") == "application/json"
            and not any(
                s in self.headers for s in ("Origin", "Referer", "Transfer-Encoding", "Sec-Fetch-Site")
            )
        )
        if valid:
            try:
                length = int(self.headers.get("Content-Length", "0"))
                if 0 < length <= 2048:
                    args = json.loads(self.rfile.read(length))
                    if self.path == options.RPC:
                        options.route(args)
                        status, payload = self.server.gateway.fetch(args)
                    else:
                        status, payload = self.server.prices.fetch(args)
            except (ValueError, KeyError, TypeError):
                pass
            except (OSError, HTTPException):
                status, payload = 502, {"error": "Unable to reach the selected provider. Try again later."}
        data = json.dumps(payload, allow_nan=False).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)


def main():
    parser = argparse.ArgumentParser(description="Run an operator-owned, loopback-only energy data gateway.")
    parser.add_argument(
        "--unusual-whales", action="store_true", help="Enable the operator’s Unusual Whales token"
    )
    parser.add_argument(
        "--alpha-vantage",
        action="store_true",
        help="Enable compact daily bars with the operator’s Alpha Vantage key",
    )
    args = parser.parse_args()

    def token_for(env_name, prompt):
        value = os.environ.get(env_name) or getpass(prompt)
        if not value or any(ord(ch) < 33 or ord(ch) > 126 for ch in value):
            raise SystemExit("A valid key is required for each enabled provider.")
        return value

    whales = (
        token_for("VELO_ENERGY_UW_SERVER_TOKEN", "Unusual Whales server token: ")
        if args.unusual_whales or not args.alpha_vantage
        else None
    )
    prices = (
        token_for("VELO_ENERGY_AV_SERVER_KEY", "Alpha Vantage server key: ") if args.alpha_vantage else None
    )
    with HTTPServer((options.GATEWAY_HOST, options.GATEWAY_PORT), Handler) as server:
        server.gateway = Gateway(whales)
        server.prices = daily_prices.DailyGateway(prices)
        print(f"Velo Energy data gateway on loopback port {options.GATEWAY_PORT}. Ctrl+C to stop.")
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
