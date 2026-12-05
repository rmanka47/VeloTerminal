"""Offline contract tests for the energy watchlist, price imports and optional server gateway."""

import json
import tempfile
import unittest
from datetime import date, timedelta
from http.client import HTTPConnection
from http.server import HTTPServer
from pathlib import Path
from threading import Thread
from unittest.mock import Mock, patch
from urllib.parse import parse_qs, urlsplit

import daily_prices
import energy_options as opts
import markets
import store
import uw_gateway


class MarketsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.db = store.connect(Path(self.tmp.name) / "energy.db")
        self.addCleanup(self.db.close)

    def test_watchlist_alias_and_edits(self):
        syms = {r["symbol"]: r for r in markets.market_watchlist(self.db)}
        self.assertEqual(len(syms), 26)
        self.assertNotIn("EURN", syms)
        self.assertIn("EURN", syms["CMBT"]["exposure"])
        self.assertTrue(all(r["close"] is None for r in syms.values()))
        with self.assertRaisesRegex(ValueError, "CMBT"):
            markets.market_command(self.db, "market_add", {"symbol": "EURN"})
        with self.assertRaises(ValueError):
            markets.market_command(self.db, "market_add", {"symbol": "USO/../../x"})
        markets.market_command(
            self.db, "market_add", {"symbol": "et", "name": "Energy Transfer", "exposure": "Midstream"}
        )
        markets.market_command(self.db, "market_remove", {"symbol": "XOM"})
        before = markets.market_watchlist(self.db)
        self.assertIn("ET", [r["symbol"] for r in before])
        self.assertNotIn("XOM", [r["symbol"] for r in before])
        markets.market_command(self.db, "market_add", {"symbol": "xom", "name": "wrong"})
        self.assertEqual(
            next(r for r in markets.market_watchlist(self.db) if r["symbol"] == "XOM")["name"], "ExxonMobil"
        )

    def test_bars_are_atomic_and_provenanced(self):
        markets.init(self.db)
        p = Path(self.tmp.name) / "bars.csv"
        args = {"path": str(p), "source": "Test licensed CSV", "adjustment": "Unadjusted", "symbol": "USO"}
        header = "Date,Open,High,Low,Close,Volume,Symbol,Currency\n"
        p.write_text(header + "2024-03-08,74,75,70,73,,USO,USD\n2024-03-07,70,75,69,74,0,USO,USD\n")
        self.assertEqual(markets.import_bars(self.db, args), 2)
        data = markets.market_history(self.db, "USO")
        self.assertEqual([v["date"] for v in data], ["2024-03-07", "2024-03-08"])
        self.assertIsNone(data[-1]["volume"])
        self.assertEqual(data[0]["volume"], 0)
        self.assertTrue(
            all(v["adjustment"] == "Unadjusted" and v["source"] == "Test licensed CSV" for v in data)
        )
        markets.import_bars(self.db, args)
        self.assertEqual(markets.market_history(self.db, "USO"), data)
        with self.assertRaises(ValueError):
            markets.import_bars(self.db, dict(args, adjustment="Split-adjusted"))
        for bad in [
            "2024-03-09,70,11,78,72,10,USO,USD",
            "2024-03-09,70,78,61,72,10,BNO,USD",
            "2024-03-09,70,78,61,72,10,USO,EUR",
            "2024-03-07,70,78,61,72,10,USO,USD",
        ]:
            p.write_text(header + "2024-03-07,70,78,61,72,10,USO,USD\n" + bad + "\n")
            with self.assertRaises(ValueError):
                markets.import_bars(self.db, args)
            self.assertEqual(markets.market_history(self.db, "USO"), data)
        markets.market_command(self.db, "market_remove", {"symbol": "USO"})
        self.assertEqual(markets.market_history(self.db, "USO"), data)

    def test_price_revisions_available_at_receipt_and_volatility_signals(self):
        markets.init(self.db)
        p = Path(self.tmp.name) / "revisions.csv"
        day = date(2024, 1, 2)
        days = []
        while len(days) < 23:
            if day.weekday() < 5:
                days.append(day.isoformat())
            day += timedelta(days=1)
        args = {
            "path": str(p),
            "symbol": "XOM",
            "source": "licensed daily exports",
            "adjustment": "Split-adjusted",
        }
        header = "date,open,high,low,close,volume\n"
        rows = [f"{d},100,110,90,{100 + (i % 4)},1000\n" for i, d in enumerate(days)]
        p.write_text(header + "".join(rows))
        first = "2024-03-01T12:00:00Z"
        second = "2024-03-02T12:00:00Z"
        with patch.object(store, "now", return_value=first):
            markets.import_bars(self.db, args)
        self.assertEqual(markets.market_history(self.db, "XOM", as_of="2024-02-28T12:00:00Z"), [])
        before = markets.market_history(self.db, "XOM", as_of=first)
        self.assertEqual(len(before), 23)
        vol0 = store.history(self.db, "MARKET:XOM:RV20", first)
        self.assertEqual(len(vol0), 3)
        self.assertGreater(vol0[0]["value"], 0)
        self.assertEqual(vol0[0]["unit"], "% annualized")
        p.write_text(header + f"{days[19]},100,111,90,110,1000\n")
        with patch.object(store, "now", return_value=second):
            markets.import_bars(self.db, args)
        self.assertEqual(markets.market_history(self.db, "XOM", as_of=first), before)
        self.assertEqual(markets.market_history(self.db, "XOM", as_of=second)[19]["close"], 110)
        self.assertEqual(store.history(self.db, "MARKET:XOM:RV20", first), vol0)
        self.assertGreater(store.history(self.db, "MARKET:XOM:RV20", second)[0]["value"], vol0[0]["value"])
        self.assertEqual(store.history(self.db, "MARKET:XOM:CLOSE", second)[19]["value"], 110)
        # One failed set of observations must roll back both the latest bars and their research vintages.
        p.write_text(header + f"{days[19]},100,111,90,99,1000\n")
        with (
            patch.object(store, "now", return_value="2024-03-03T12:00:00Z"),
            patch.object(store, "ingest", side_effect=RuntimeError("fixture")),
        ):
            with self.assertRaises(RuntimeError):
                markets.import_bars(self.db, args)
        self.assertEqual(markets.market_history(self.db, "XOM")[19]["close"], 110)

    def test_free_daily_series_gateway_and_import(self):
        payload = {
            "Meta Data": {"2. Symbol": "XOM"},
            "Time Series (Daily)": {
                "2025-12-02": {
                    "1. open": "103",
                    "2. high": "105",
                    "3. low": "100",
                    "4. close": "104",
                    "5. volume": "23456",
                }
            },
        }
        upstream = Mock()
        upstream.getresponse.return_value = Mock(
            status=200, read=Mock(return_value=json.dumps(payload).encode())
        )
        with patch.object(daily_prices, "HTTPSConnection", return_value=upstream):
            server = daily_prices.DailyGateway("fixture-key")
            status, result = server.fetch({"symbol": "XOM"})
            self.assertEqual(status, 200)
            self.assertNotIn("fixture-key", str(result))
            path = upstream.request.call_args.args[1]
            query = parse_qs(urlsplit(path).query)
            self.assertEqual(query["function"], ["TIME_SERIES_DAILY"])
            self.assertEqual(query["outputsize"], ["compact"])
            self.assertTrue(server.fetch({"symbol": "XOM"})[1]["cached"])
            self.assertEqual(upstream.request.call_count, 1)
        with patch.object(daily_prices, "fetch_prices", return_value=result):
            markets.market_command(self.db, "market_fetch_prices", {"symbol": "XOM"})
            bar = markets.market_history(self.db, "XOM")[0]
            self.assertEqual(
                (bar["close"], bar["source"], bar["adjustment"]), (104, markets.ALPHA_SOURCE, "Unadjusted")
            )
        self.assertEqual(daily_prices.DailyGateway(None).fetch({"symbol": "XOM"})[0], 503)
        self.assertEqual(uw_gateway.Gateway(None).fetch({"symbol": "XOM", "operation": "volume"})[0], 503)
        with self.assertRaises(ValueError):
            server.fetch({"symbol": "XOM", "url": "https://example.org"})

    def test_canonical_catalog(self):
        resources = Path(__file__).resolve().parents[2] / "resources/unusual_whales/catalog.json"
        catalog = json.loads(resources.read_text())
        datasets = {r["path"]: r for r in catalog["datasets"]}
        for op, (_, path, fields) in opts.DATASETS.items():
            d = datasets[path]
            self.assertFalse(d.get("private", False))
            self.assertLessEqual(set(fields.split()), set(d["fields"]))
            permitted = {catalog["parameters"][i]["name"] for i in d["parameters"]}
            args = {"symbol": "USO", "operation": op, "session": "2025-12-03", "expiry": "2025-12-19"}
            route = opts.route(args)
            self.assertTrue(route.startswith("/api/"))
            self.assertLessEqual(set(parse_qs(urlsplit(route).query)), permitted)
        self.assertEqual(opts.ny_midnight(date(2024, 3, 10)).utcoffset(), timedelta(hours=-5))
        self.assertEqual(opts.ny_midnight(date(2024, 3, 11)).utcoffset(), timedelta(hours=-4))
        self.assertEqual(opts.ny_midnight(date(2024, 11, 3)).utcoffset(), timedelta(hours=-4))
        self.assertEqual(opts.ny_midnight(date(2024, 11, 4)).utcoffset(), timedelta(hours=-5))
        self.assertNotIn("date=", opts.route({"symbol": "XOM", "operation": "volume"}))
        with self.assertRaises(ValueError):
            opts.route(
                {"operation": "iv", "symbol": "XOM", "session": "2025-12-03", "url": "https://example.org/"}
            )

    def test_provider_cache_validation_and_daily_vintage(self):
        args = {"symbol": "xom", "operation": "volume"}
        response = Mock(status=200)
        response.read.return_value = json.dumps(
            {
                "data": [
                    {
                        "date": "2025-12-03",
                        "net_call_premium": "0",
                        "put_volume": 24,
                        "call_open_interest": None,
                    }
                ]
            }
        ).encode()
        transport = Mock()
        transport.getresponse.return_value = response
        with patch.object(uw_gateway, "HTTPSConnection", return_value=transport) as connections:
            gateway = uw_gateway.Gateway("mock-only")
            code, result = gateway.fetch(args)
            self.assertEqual(code, 200)
            self.assertEqual(connections.call_args.args, ("api.unusualwhales.com",))
            self.assertEqual(result["symbol"], "XOM")
            with patch.object(store, "now", return_value=result["retrieved_at"]):
                self.assertEqual(opts.record_daily_options(self.db, dict(result, cached=True)), 2)
            self.assertEqual(opts.record_daily_options(self.db, result), 0)
            value = store.history(self.db, "UW:XOM:NET_CALL_PREMIUM")[0]
            self.assertEqual(value["value"], 0)
            self.assertEqual(value["available_at"], result["retrieved_at"])
            self.assertFalse(value["published_at"])
            self.assertFalse(store.history(self.db, "UW:XOM:CALL_OPEN_INTEREST"))
            self.assertTrue(gateway.fetch(args)[1]["cached"])
            self.assertEqual(transport.request.call_count, 1)
        iv = {"operation": "iv", "symbol": "XOM", "session": "2025-12-03"}
        for r in [
            {"ticker": "USO", "date": "2025-12-03", "iv": "0.3"},
            {"ticker": "XOM", "date": "2025-12-02", "iv": "0.2"},
        ]:
            with self.assertRaises(ValueError):
                opts.normalized(iv, {"data": r}, store.now())

    def test_explicit_provider_refusals(self):
        for status in (403, 302, 429):
            reply = Mock(status=status)
            reply.getheader.return_value = "45"
            transport = Mock()
            transport.getresponse.return_value = reply
            with patch.object(uw_gateway, "HTTPSConnection", return_value=transport):
                gateway = uw_gateway.Gateway("fake")
                code, payload = gateway.fetch({"operation": "volume", "symbol": "XOM"})
                self.assertGreaterEqual(code, 400)
                self.assertNotIn("fake", str(payload))
                if status == 429:
                    self.assertEqual(gateway.fetch({"operation": "volume", "symbol": "USO"})[0], 429)
                    self.assertEqual(transport.request.call_count, 1)

    def test_loopback_origin_and_host_guards(self):
        with HTTPServer(("127.0.0.1", 0), uw_gateway.Handler) as server:
            server.gateway = Mock()
            server.gateway.fetch.return_value = (200, {"test": "ok"})
            port = server.server_address[1]
            worker = Thread(target=server.serve_forever, daemon=True)
            worker.start()
            try:
                with patch.object(opts, "GATEWAY_PORT", port):
                    base = {"Content-Type": "application/json", "X-Velo-Energy": "1"}
                    for extra in [
                        {"Origin": "https://example.org"},
                        {"Host": "bad.example"},
                        {"Sec-Fetch-Site": "same-origin"},
                        {"X-Velo-Energy": "0"},
                        {},
                    ]:
                        conn = HTTPConnection("127.0.0.1", port, timeout=2)
                        with self.subTest(extra=extra):
                            try:
                                conn.request(
                                    "POST",
                                    opts.RPC,
                                    json.dumps({"symbol": "XOM", "operation": "volume"}),
                                    base | extra,
                                )
                                res = conn.getresponse()
                                self.assertEqual(res.status, 400 if extra else 200)
                                res.read()
                            finally:
                                conn.close()
                self.assertEqual(server.gateway.fetch.call_count, 1)
            finally:
                server.shutdown()
                worker.join(timeout=2)


if __name__ == "__main__":
    unittest.main()
