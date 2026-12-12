"""Bounded desk venue adapters. The fixture has no network transport. USD prices."""

import json
import math
import re
from datetime import datetime, timedelta, timezone
from decimal import Decimal, ROUND_HALF_UP
from pathlib import Path
from urllib.error import HTTPError, URLError
from urllib.parse import quote as escape, urlencode
from urllib.request import HTTPRedirectHandler, Request, build_opener

UTC = timezone.utc
FIXTURE_ACCOUNT = "velo-workflow-simulator-v1"
FIXTURE_CLOCK = datetime(2026, 12, 9, 15, 0, tzinfo=UTC)
FIXTURE_OPTION = "SPY270115C00600000"
FIXTURE_BOOK = {
    "BWXT": (99.95, 100),
    "GEV": (149.90, 150),
    "OKLO": (19.95, 20),
    "SMR": (9.95, 10),
    "SPY": (599.95, 600),
}
# This is the same explicitly synthetic book embedded into the Qt training chain.
# No fixture is consulted by Alpaca, including for missing market data.
SAMPLE_CHAIN = json.loads((Path(__file__).with_name("fixtures") / "paper_chain.json").read_text("utf-8"))
if (
    SAMPLE_CHAIN["data_class"] != "SAMPLE"
    or datetime.fromisoformat(SAMPLE_CHAIN["as_of"].replace("Z", "+00:00")) != FIXTURE_CLOCK
):
    raise ValueError("Incompatible local training chain.")
SAMPLE_OPTION_ROWS = {r["option_symbol"]: r for r in SAMPLE_CHAIN["data"]}
FIXTURE_BOOK.update({s: (r["nbbo_bid"], r["nbbo_ask"]) for s, r in SAMPLE_OPTION_ROWS.items()})
OCC = re.compile(r"([A-Z]{1,6})(\d{6})([CP])(\d{8})")
OPEN = {"ACCEPTED", "PARTIALLY_FILLED", "SENDING", "UNKNOWN", "PENDING_CANCEL", "PENDING_REPLACE"}
FINAL = {"FILLED", "REJECTED", "CANCELLED", "EXPIRED", "REPLACED"}
MARKET_TYPES = {
    "new": "ACCEPTED",
    "accepted": "ACCEPTED",
    "pending_new": "ACCEPTED",
    "accepted_for_bidding": "ACCEPTED",
    "partially_filled": "PARTIALLY_FILLED",
    "filled": "FILLED",
    "canceled": "CANCELLED",
    "rejected": "REJECTED",
    "expired": "EXPIRED",
    "replaced": "REPLACED",
    "pending_cancel": "PENDING_CANCEL",
    "pending_replace": "PENDING_REPLACE",
}


def ts(value=None):
    return (value or datetime.now(UTC)).isoformat(timespec="milliseconds").replace("+00:00", "Z")


def venue_now():
    """Separate wall clock for detecting a stale remote clock or delayed quote."""
    return datetime.now(UTC)


def instant(value):
    try:
        t = datetime.fromisoformat(str(value).replace("Z", "+00:00"))
    except ValueError:
        raise ValueError("Invalid or missing observation time.") from None
    if t.tzinfo is None:
        raise ValueError("Timestamp requires a time zone.")
    return t.astimezone(UTC)


def number(v, *, zero=False):
    if isinstance(v, bool) or v is None:
        raise ValueError("A numeric value is missing.")
    try:
        n = float(v)
    except (TypeError, ValueError, OverflowError):
        raise ValueError("Invalid numeric value.") from None
    if not math.isfinite(n) or abs(n) > 1e14 or n < 0 or (not zero and n == 0):
        raise ValueError("Numeric value outside allowed range.")
    return n


def money(n):
    return float(Decimal(str(n)).quantize(Decimal("0.01"), rounding=ROUND_HALF_UP))


def integer(v, low=1, high=1_000_000):
    n = number(v, zero=True)
    if int(n) != n or not low <= n <= high:
        raise ValueError("Quantity must be a whole number within the allowed range.")
    return int(n)


def symbol_text(value):
    symbol = str(value or "").upper().strip()
    if not (re.fullmatch(r"[A-Z]{1,5}(?:[.][A-Z])?", symbol) or OCC.fullmatch(symbol)):
        raise ValueError("Enter a US stock ticker or standard OCC option identifier.")
    return symbol


def only_symbol(*, symbol, asset, multiplier, **extra):
    return dict(symbol=symbol, asset=asset, multiplier=multiplier, **extra)


def instrument_list():
    return [instrument_fixture(x) for x in FIXTURE_BOOK]


def instrument_fixture(symbol):
    if symbol not in FIXTURE_BOOK:
        raise ValueError("This symbol has no instrument or quote in the local fixture.")
    if symbol in SAMPLE_OPTION_ROWS:
        root, expiry, right, strike = OCC.fullmatch(symbol).groups()
        return only_symbol(
            symbol=symbol,
            asset="OPTION",
            multiplier=100,
            underlying=root,
            strike=int(strike) / 1000,
            expiry=f"20{expiry[:2]}-{expiry[2:4]}-{expiry[4:]}",
            right="CALL" if right == "C" else "PUT",
            currency="USD",
            source="Local fixture",
        )
    return only_symbol(symbol=symbol, asset="STOCK", multiplier=1, currency="USD", source="Local fixture")


class BrokerRejected(ValueError):
    """The venue gave a definite terminal rejection to an individual request."""


class BrokerUnavailable(ValueError):
    """Result may be unknown. Never retry an order automatically."""


class PaperBroker:
    source = "Velo deterministic order fixture"
    mode = "PAPER"

    def __init__(self, db, scope, tick):
        self.db, self.scope, self.tick = db, scope, tick

    def clock(self):
        return FIXTURE_CLOCK + timedelta(seconds=self.tick)

    def instrument(self, symbol):
        return instrument_fixture(symbol)

    def quote(self, symbol):
        self.instrument(symbol)
        bid, ask = FIXTURE_BOOK[symbol]
        q = dict(
            symbol=symbol,
            bid=bid,
            ask=ask,
            bid_size=1,
            ask_size=1,
            as_of=ts(self.clock()),
            received_at=ts(),
            session="REGULAR · fixture",
            quality="SAMPLE",
            source=self.source,
        )
        if symbol in SAMPLE_OPTION_ROWS:
            row = SAMPLE_OPTION_ROWS[symbol]
            q["greeks"] = {g: row[g] for g in ("delta", "gamma", "theta", "vega", "rho")}
            q["greeks_as_of"] = q["as_of"]
            q["greeks_source"] = "Synthetic fixture inputs per share; theta per day; vega per 1 IV point."
        return q

    def account(self):
        return dict(
            identity=FIXTURE_ACCOUNT,
            options_level=2,
            permissions=True,
            buying_power=None,
            session="REGULAR · fixture",
            as_of=ts(self.clock()),
            open=True,
        )

    def identity(self):
        return FIXTURE_ACCOUNT

    def positions(self):
        return []

    def open_orders(self):
        return [
            dict(o)
            for o in self.db.execute(
                "SELECT * FROM dex_sim_orders WHERE scope=? AND status IN ('ACCEPTED','PARTIALLY_FILLED')",
                (self.scope,),
            )
        ]

    def lookup(self, client_id):
        r = self.db.execute(
            "SELECT * FROM dex_sim_orders WHERE scope=? AND client_id=?", (self.scope, client_id)
        ).fetchone()
        return dict(r) if r else None

    def submit(self, order):
        self.db.execute(
            """INSERT INTO dex_sim_orders(scope,client_id,broker_id,symbol,side,quantity,limit_price,
                          status,filled_quantity) VALUES(?,?,?,?,?,?,?,'ACCEPTED',0)""",
            (
                self.scope,
                order["order_id"],
                "sim-" + order["order_id"],
                order["symbol"],
                order["side"],
                order["quantity"],
                order["limit_price"],
            ),
        )
        return self.lookup(order["order_id"])

    def replace(self, parent, order):
        changed = self.db.execute(
            """UPDATE dex_sim_orders SET status='REPLACED' WHERE scope=? AND client_id=?
                                  AND status IN ('ACCEPTED','PARTIALLY_FILLED')""",
            (self.scope, parent["order_id"]),
        )
        if not changed.rowcount:
            raise BrokerRejected("Venue rejected replacement: original is no longer working.")
        return self.submit(order)

    def cancel(self, order):
        r = self.db.execute(
            """UPDATE dex_sim_orders SET status='CANCELLED' WHERE scope=? AND client_id=?
                            AND status IN ('ACCEPTED','PARTIALLY_FILLED')""",
            (self.scope, order["order_id"]),
        )
        if not r.rowcount:
            raise BrokerRejected("Venue rejected cancellation: order is no longer working.")

    def advance(self, order):
        actual = self.lookup(order["order_id"])
        if not actual or actual["status"] not in {"ACCEPTED", "PARTIALLY_FILLED"}:
            raise ValueError("Select a working fixture order.")
        q = self.quote(order["symbol"])
        buy = order["side"] == "BUY"
        price = q["ask"] if buy else q["bid"]
        if (buy and price > order["limit_price"]) or (not buy and price < order["limit_price"]):
            return
        count = min(q["ask_size" if buy else "bid_size"], actual["quantity"] - actual["filled_quantity"])
        filled = actual["filled_quantity"] + count
        fee = money(order["fee_per_unit"] * count)
        self.db.execute(
            "INSERT INTO dex_sim_fills VALUES(?,?,?,?,?,?,?)",
            (
                f"{order['order_id']}:{filled}",
                self.scope,
                order["order_id"],
                count,
                price,
                fee,
                ts(self.clock()),
            ),
        )
        self.db.execute(
            "UPDATE dex_sim_orders SET filled_quantity=?,status=? WHERE scope=? AND client_id=?",
            (
                filled,
                "FILLED" if filled == actual["quantity"] else "PARTIALLY_FILLED",
                self.scope,
                order["order_id"],
            ),
        )

    def fills(self, since):
        return [
            dict(r)
            for r in self.db.execute(
                "SELECT * FROM dex_sim_fills WHERE scope=? ORDER BY as_of,id", (self.scope,)
            )
        ]


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None


class AlpacaBroker:
    """Production transport. Fixed live hosts only. No key discovery, retries or raw errors."""

    source = "Alpaca brokerage / consolidated SIP or OPRA"
    mode = "LIVE"

    def __init__(self, auth):
        if (
            auth.get("connected") is not True
            or auth.get("broker") != "alpaca"
            or auth.get("environment") != "live"
            or not isinstance(auth.get("key"), str)
            or not isinstance(auth.get("secret"), str)
            or not re.fullmatch(r"AK[!-~]{1,180}", auth["key"])
            or not re.fullmatch(r"[!-~]{1,512}", auth["secret"])
        ):
            raise ValueError("LIVE requires a connected Alpaca live account with verified environment.")
        self.headers = {
            "APCA-API-KEY-ID": auth["key"],
            "APCA-API-SECRET-KEY": auth["secret"],
            "Content-Type": "application/json",
            "Accept": "application/json",
        }
        self.opener = build_opener(NoRedirect())
        self._clock = None

    def api(self, path, method="GET", body=None, *, data=False, missing=False, params=None):
        base = "https://data.alpaca.markets" if data else "https://api.alpaca.markets"
        req = Request(
            base + path + ("?" + urlencode(params) if params else ""),
            data=json.dumps(body).encode() if body is not None else None,
            headers=self.headers,
            method=method,
        )
        try:
            with self.opener.open(req, timeout=8) as response:
                payload = response.read(8_000_001)
                if len(payload) > 8_000_000:
                    raise BrokerUnavailable("Broker response exceeded the size limit.")
                return json.loads(payload) if payload else {}
        except HTTPError as e:
            with e:
                if missing and e.code == 404:
                    return None
                if method != "GET" and e.code in (400, 422):
                    # A duplicate client reference or an unreadable error body is not
                    # evidence that an instruction was rejected. Reconcile instead.
                    if method in ("POST", "PATCH"):
                        try:
                            msg = str(json.loads(e.read(4096)).get("message") or "").strip().lower()
                        except (OSError, ValueError, AttributeError):
                            msg = ""
                        if not msg or any(
                            k in msg for k in ("client_order_id", "client order id", "duplicate")
                        ):
                            raise BrokerUnavailable(
                                "Broker acknowledgement ambiguous. Reconcile the order before retrying."
                            ) from None
                    raise BrokerRejected(
                        f"Broker rejected the request (HTTP {e.code}). Inspect the reconciled order."
                    ) from None
                raise BrokerUnavailable(
                    {
                        401: "Broker credentials expired or invalid.",
                        403: "Broker permission or data entitlement denied.",
                        429: "Broker rate limit reached. Wait before reconnecting.",
                    }.get(e.code, f"Broker request unavailable (HTTP {e.code}). Reconcile before sending.")
                ) from None
        except (URLError, TimeoutError, OSError, ValueError):
            raise BrokerUnavailable(
                "Broker transport or response failed; reconcile before sending."
            ) from None

    def clock(self):
        if not self._clock or abs((venue_now() - instant(self._clock.get("timestamp"))).total_seconds()) > 2:
            self._clock = self.api("/v2/clock")
        if not isinstance(self._clock, dict) or "timestamp" not in self._clock:
            raise BrokerUnavailable("Broker clock unavailable. Reconcile the account.")
        when = instant(self._clock.get("timestamp"))
        if abs((venue_now() - when).total_seconds()) > 5:
            raise BrokerUnavailable(
                "Broker clock differs from local UTC by over five seconds. Check time and reconnect."
            )
        return when

    def identity(self):
        a = self.api("/v2/account")
        if not a.get("id"):
            raise BrokerUnavailable("Broker account identity unavailable.")
        return str(a["id"])

    def account(self):
        a = self.api("/v2/account")
        self._clock = None
        self.clock()
        if (
            not a.get("id")
            or a.get("status") != "ACTIVE"
            or any(
                a.get(k) is not False
                for k in ("account_blocked", "trading_blocked", "trade_suspended_by_user")
            )
        ):
            raise BrokerUnavailable("Account state or trading permissions unavailable.")
        level = min(
            integer(a.get("options_approved_level") or 0, 0, 10),
            integer(a.get("options_trading_level") or 0, 0, 10),
        )
        return dict(
            identity=str(a["id"]),
            options_level=level,
            permissions=True,
            # Cash-only desk. Never consume short proceeds or leverage buying power above cash.
            buying_power=min(number(a["buying_power"], zero=True), number(a["cash"], zero=True)),
            options_buying_power=number(a["options_buying_power"], zero=True)
            if a.get("options_buying_power") is not None
            else None,
            open=self._clock.get("is_open") is True,
            session="REGULAR" if self._clock.get("is_open") else "CLOSED",
            as_of=ts(self.clock()),
        )

    def positions(self):
        rows = self.api("/v2/positions")
        if not isinstance(rows, list):
            raise BrokerUnavailable("Broker position snapshot missing.")
        result = []
        seen = set()
        for p in rows:
            if (
                not isinstance(p, dict)
                or not isinstance(p.get("symbol"), str)
                or not p["symbol"]
                or p["symbol"] in seen
                or p.get("side") not in {"long", "short"}
            ):
                raise BrokerUnavailable("Broker position identity or side is ambiguous.")
            seen.add(p["symbol"])
            # A fractional or short position can be displayed, but cannot authorize opening shorts.
            try:
                qty = float(p["qty"])
                available = float(p["qty_available"]) if p.get("qty_available") is not None else None
            except (TypeError, ValueError):
                raise BrokerUnavailable("Broker position quantity unavailable.") from None
            if (
                not math.isfinite(qty)
                or (p["side"] == "long") != (qty > 0)
                or (available is not None and not math.isfinite(available))
            ):
                raise BrokerUnavailable("Broker position quantity or side is inconsistent.")
            is_stock = p.get("asset_class") == "us_equity"
            result.append(
                dict(
                    symbol=p["symbol"],
                    quantity=qty,
                    available=available,
                    multiplier=1 if is_stock else None,
                    avg_cost=p.get("avg_entry_price"),
                    mark=p.get("current_price"),
                    market_value=p.get("market_value"),
                    unrealized_pnl=p.get("unrealized_pl"),
                    realized_pnl=None,
                    source="Alpaca account snapshot",
                    quality="UNVERIFIED MARK",
                    as_of=None,
                    received_at=ts(),
                    delta=qty if is_stock else None,
                    gamma=None,
                    vega=None,
                    theta=None,
                    greeks_as_of=None,
                )
            )
        return result

    def instrument(self, symbol):
        opt = OCC.fullmatch(symbol)
        if opt:
            r = self.api("/v2/options/contracts/" + escape(symbol, safe=""))
            if r.get("adjusted") or r.get("non_standard") or r.get("deliverables"):
                raise ValueError("Adjusted or explicitly specified deliverables require manual verification.")
            if (
                r.get("symbol") != symbol
                or r.get("status") != "active"
                or r.get("tradable") is not True
                or str(r.get("size")) != "100"
                or r.get("root_symbol") != opt[1]
                or r.get("underlying_symbol") != opt[1]
                or r.get("style") != "american"
                or r.get("expiration_date") != datetime.strptime(opt[2], "%y%m%d").date().isoformat()
                or r.get("type") != ("call" if opt[3] == "C" else "put")
                or number(r.get("strike_price")) != int(opt[4]) / 1000
            ):
                raise ValueError("Contract is inactive, adjusted, or has unverified terms.")
            return only_symbol(
                symbol=symbol,
                asset="OPTION",
                multiplier=100,
                underlying=opt[1],
                right=r["type"].upper(),
                strike=number(r["strike_price"]),
                expiry=r["expiration_date"],
                currency="USD",
                source="Alpaca contracts",
            )
        r = self.api("/v2/assets/" + escape(symbol, safe=""))
        if (
            r.get("symbol") != symbol
            or r.get("class") != "us_equity"
            or r.get("tradable") is not True
            or r.get("status") != "active"
        ):
            raise ValueError("Instrument is not an active tradable US equity.")
        return only_symbol(symbol=symbol, asset="STOCK", multiplier=1, currency="USD", source="Alpaca assets")

    def quote(self, symbol):
        opt = bool(OCC.fullmatch(symbol))
        feed = "opra" if opt else "sip"
        r = self.api(
            "/v1beta1/options/quotes/latest" if opt else "/v2/stocks/quotes/latest",
            data=True,
            params={"symbols": symbol, "feed": feed},
        )
        q = (r.get("quotes") or {}).get(symbol) or {}
        clock = self.clock()
        obs = instant(q.get("t"))
        age = (clock - obs).total_seconds()
        if age < -1 or age > 15 or not self._clock.get("is_open"):
            raise ValueError("Broker quote stale, future-dated or outside the regular session.")
        return dict(
            symbol=symbol,
            bid=number(q.get("bp")),
            ask=number(q.get("ap")),
            bid_size=integer(q.get("bs")),
            ask_size=integer(q.get("as")),
            as_of=ts(obs),
            received_at=ts(),
            session="REGULAR",
            quality="LIVE",
            source="Alpaca " + feed.upper(),
        )

    @staticmethod
    def normalize(o):
        if not isinstance(o, dict) or not o.get("id") or not o.get("client_order_id"):
            raise BrokerUnavailable("Broker order identity unavailable.")
        return dict(
            client_id=o["client_order_id"],
            broker_id=str(o["id"]),
            symbol=o["symbol"],
            side=str(o["side"]).upper(),
            quantity=number(o["qty"]),
            limit_price=o.get("limit_price"),
            status=MARKET_TYPES.get(o.get("status"), "UNKNOWN"),
            filled_quantity=number(o.get("filled_qty"), zero=True),
        )

    def open_orders(self):
        rows = self.api("/v2/orders", params={"status": "open", "limit": 500})
        if not isinstance(rows, list) or len(rows) >= 500:
            raise BrokerUnavailable("Open-order snapshot incomplete; new orders blocked.")
        return [self.normalize(o) for o in rows]

    def lookup(self, client_id):
        r = self.api("/v2/orders:by_client_order_id", params={"client_order_id": client_id}, missing=True)
        return self.normalize(r) if r else None

    def submit(self, order):
        body = dict(
            symbol=order["symbol"],
            side=order["side"].lower(),
            qty=str(order["quantity"]),
            type="limit",
            limit_price=f"{order['limit_price']:.2f}",
            time_in_force="day",
            client_order_id=order["order_id"],
        )
        if order["asset"] == "OPTION":
            body["position_intent"] = "buy_to_open" if order["side"] == "BUY" else "sell_to_close"
        return self.normalize(self.api("/v2/orders", "POST", body))

    def replace(self, parent, order):
        # A price-only replacement is allowed for an entirely unfilled limit order.
        return self.normalize(
            self.api(
                "/v2/orders/" + escape(parent["broker_id"], safe=""),
                "PATCH",
                dict(limit_price=f"{order['limit_price']:.2f}", client_order_id=order["order_id"]),
            )
        )

    def cancel(self, order):
        self.api("/v2/orders/" + escape(order["broker_id"], safe=""), "DELETE")

    def fills(self, since):
        if not since:
            return []
        params = {"direction": "asc", "after": since, "page_size": 100}
        fills = []
        for _ in range(10):
            page = self.api("/v2/account/activities/FILL", params=params)
            if not isinstance(page, list):
                raise BrokerUnavailable("Broker fill history incomplete.")
            for f in page:
                if not f.get("id") or not f.get("order_id"):
                    raise BrokerUnavailable("Broker fill identity missing.")
                fills.append(
                    dict(
                        id=str(f["id"]),
                        broker_id=str(f["order_id"]),
                        symbol=f["symbol"],
                        side=str(f["side"]).upper(),
                        quantity=number(f.get("qty")),
                        price=number(f.get("price")),
                        as_of=ts(instant(f["transaction_time"])),
                        fee=None,
                    )
                )
            if len(page) < 100:
                return fills
            next_token = page[-1]["id"]
            if next_token == params.get("page_token"):
                break
            params["page_token"] = next_token
        raise BrokerUnavailable("Broker fill history exceeded retrieval bounds; new orders blocked.")
