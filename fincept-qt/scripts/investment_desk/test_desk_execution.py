"""Offline acceptance and contract tests. No broker credentials or network."""

import concurrent.futures
import json
from io import BytesIO
from urllib.error import HTTPError
import sqlite3
import tempfile
import unittest
from datetime import datetime, timedelta, timezone
from pathlib import Path
from unittest.mock import patch

import desk_brokers as b
import execution as e


class BrokerTransportTest(unittest.TestCase):
    def test_error_body_closes_redacts_and_does_not_retry_or_mislabel_duplicate(self):
        venue = b.AlpacaBroker(
            dict(
                connected=True, broker="alpaca", environment="live", key="AK-FIXTURE", secret="THIS-IS-A-TEST"
            )
        )
        for code, message, expected in (
            (422, b'{"message":"duplicate client_order_id"}', b.BrokerUnavailable),
            (400, b'{"message":"client order id in use"}', b.BrokerUnavailable),
            (422, b"not JSON", b.BrokerUnavailable),
            (422, b'{"message":"limit out of bounds. THIS-IS-A-TEST"}', b.BrokerRejected),
            (401, b"{}", b.BrokerUnavailable),
            (403, b"{}", b.BrokerUnavailable),
            (429, b"{}", b.BrokerUnavailable),
        ):
            body = BytesIO(message)
            error = HTTPError("https://api.alpaca.markets/v2/orders", code, "THIS-IS-A-TEST", {}, body)
            with patch.object(venue.opener, "open", side_effect=error) as send:
                with self.assertRaises(expected) as caught:
                    venue.api("/v2/orders", "POST", {})
                send.assert_called_once()
                self.assertTrue(body.closed)
                self.assertNotIn("THIS-IS-A-TEST", str(caught.exception))


class PaperTest(unittest.TestCase):
    def test_all_training_contracts_open_on_the_independent_paper_venue(self):
        self.assertEqual(len(b.SAMPLE_OPTION_ROWS), 30)
        fixture = b.PaperBroker(self.db, "training", 0)
        for symbol, row in b.SAMPLE_OPTION_ROWS.items():
            contract = fixture.instrument(symbol)
            self.assertEqual(contract["right"], "PUT" if symbol[-9] == "P" else "CALL")
            self.assertEqual(contract["multiplier"], 100)
            self.assertEqual(contract["expiry"], "2027-01-15")
            q = fixture.quote(symbol)
            self.assertEqual(q["quality"], "SAMPLE")
            self.assertEqual((q["bid"], q["ask"]), (row["nbbo_bid"], row["nbbo_ask"]))
            self.assertEqual(q["greeks"]["delta"], row["delta"])
            self.assertEqual(b.instant(q["as_of"]), b.instant(row["quote_timestamp"]))

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path = str(Path(self.tmp.name) / "desk.sqlite")
        self.db = sqlite3.connect(self.path, timeout=10)
        self.addCleanup(self.db.close)
        self.sym = b.FIXTURE_OPTION
        self.go("reconcile")
        self.go("quote", symbol=self.sym)

    def go(self, k, **a):
        return e.dispatch(self.db, "exec_" + k, dict(mode="PAPER", **a))

    def preview(self, side="BUY", qty=2, px=2.0, **extra):
        return self.go("preview", symbol=self.sym, side=side, quantity=qty, limit_price=px, **extra)[
            "preview"
        ]

    def send(self, p):
        return self.go("submit", preview_id=p["preview_id"], confirmed=True)

    def test_actual_lifecycle_cash_multiplier_cost_marks_and_losing_close(self):
        p = self.preview()
        self.assertEqual((p["max_loss"], p["notional"], p["estimated_fees"]), (401.30, 400, 1.30))
        s = self.send(p)
        oid = s["order_id"]
        self.assertEqual((s["orders"][0]["status"], s["quality"]), ("ACCEPTED", "SAMPLE"))
        self.assertEqual(self.go("advance", order_id=oid)["orders"][0]["status"], "PARTIALLY_FILLED")
        s = self.go("advance", order_id=oid)
        pos = s["positions"][0]
        self.assertEqual((pos["quantity"], pos["unrealized_pnl"], pos["delta"]), (2, -21.30, 100.0))
        self.assertTrue(pos["greeks_source"].startswith("Synthetic"))
        sel = self.send(self.preview("SELL", 2, 1.90))["order_id"]
        self.go("advance", order_id=sel)
        s = self.go("advance", order_id=sel)
        self.assertEqual((s["buying_power"], s["positions"][0]["realized_pnl"]), (99977.40, -22.60))
        self.assertEqual(len(s["fills"]), 4)
        for _ in range(2):
            self.assertEqual(len(self.go("reconcile")["fills"]), 4)
        self.assertEqual(self.go("records", kind="fills", order_id=oid, limit=1)["total"], 2)

    def test_long_option_and_stock_payoffs_include_entry_cost(self):
        data = self.preview()
        self.assertEqual(data["break_even"], 602.0065)
        self.assertEqual(min(r["net_pl_usd"] for r in data["payoff"]), -401.30)
        self.assertEqual([r["net_pl_usd"] for r in data["payoff"] if r["outcome"] == "Break-even"], [0])
        put = e.payoff_review(b.instrument_fixture("SPY270115P00600000"), 2, 2, 1.30, "BUY")
        self.assertEqual(put["break_even"], 597.9935)
        self.assertEqual(put["payoff"][-1]["net_pl_usd"], -401.30)
        stock = e.payoff_review(b.instrument_fixture("SPY"), 2, 250, 0, "BUY")
        self.assertEqual(stock["payoff"][0]["net_pl_usd"], -500)
        self.assertEqual(stock["break_even"], 250)
        self.assertFalse(e.payoff_review(b.instrument_fixture("SPY"), 1, 250, 0, "SELL")["payoff"])

    def test_duplicate_reopen_and_concurrency(self):
        p = self.preview()

        def send_one(_):
            conn = sqlite3.connect(self.path, timeout=10)
            try:
                return e.dispatch(
                    conn, "exec_submit", dict(mode="PAPER", confirmed=True, preview_id=p["preview_id"])
                )
            finally:
                conn.close()

        with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
            rows = list(pool.map(send_one, range(2)))
        self.assertEqual(len({r["order_id"] for r in rows}), 1)
        self.assertEqual(self.db.execute("SELECT count(*) FROM dex_sim_orders").fetchone()[0], 1)
        self.assertTrue(self.send(p)["duplicate"])

    def test_intraday_partial_then_kill_and_cancel_working_remainder(self):
        oid = self.send(self.preview())["order_id"]
        self.go("advance", order_id=oid)
        self.go("limits", disable_new=True)
        with self.assertRaisesRegex(ValueError, "disabled"):
            self.preview()
        s = self.go("cancel", order_id=oid, confirmed=True)
        self.assertEqual((s["orders"][0]["status"], s["positions"][0]["quantity"]), ("CANCELLED", 1))
        self.go("cancel", order_id=oid, confirmed=True)
        self.assertEqual(len(self.go("state")["fills"]), 1)

    def test_replace_is_linked_idempotent_and_keeps_original(self):
        oid = self.send(self.preview(px=1.80))["order_id"]
        self.assertEqual(len(self.go("advance", order_id=oid)["fills"]), 0)
        p = self.preview(replace_order_id=oid)
        child = self.send(p)["order_id"]
        self.assertTrue(self.send(p)["duplicate"])
        by_id = {r["order_id"]: r for r in self.go("reconcile")["orders"]}
        self.assertEqual((by_id[oid]["status"], by_id[child]["replaces"]), ("REPLACED", oid))
        self.go("advance", order_id=child)
        with self.assertRaisesRegex(ValueError, "unfilled"):
            self.preview(replace_order_id=child)

    def test_venue_rejection_and_manual_confirmation(self):
        p = self.preview()
        with self.assertRaisesRegex(ValueError, "confirmation"):
            self.go("submit", preview_id=p["preview_id"])
        s = self.go("advance", order_id=self.send(p)["order_id"], fixture_response="REJECT")
        self.assertEqual(s["orders"][0]["status"], "REJECTED")
        self.assertEqual(s["fills"], [])
        self.assertTrue(any(r["status"] == "REJECTED" for r in s["audit"]))

    def test_risk_input_and_selling_bounds(self):
        self.go("limits", max_quantity=1, max_loss=150)
        for kw in ({"qty": 2}, {"qty": 1}, {"qty": 0}, {"px": float("nan")}, {"px": 2.001}):
            with self.assertRaises(ValueError):
                self.preview(**kw)
        with self.assertRaisesRegex(ValueError, "holdings"):
            self.preview("SELL", 1, 1.90)
        with self.assertRaisesRegex(ValueError, "single-leg"):
            self.go("preview", symbol=self.sym, side="BUY", quantity=1, limit_price=2, order_type="MARKET")
        self.assertFalse(self.go("state")["orders"])

    def test_risk_updates_invalidate_prepared_order(self):
        p = self.preview()
        self.go("limits", max_loss=200)
        with self.assertRaisesRegex(ValueError, "limit"):
            self.send(p)
        self.go("limits", max_quantity=10, max_notional=1_000_000, max_loss=1_000_000)
        self.go("limits", max_quantity=1000)
        with self.assertRaisesRegex(ValueError, "buying power"):
            self.preview(qty=550)
        self.assertEqual(self.go("state")["orders"], [])

    def test_stale_and_absent_quotes_rechecked_at_submission(self):
        p = self.preview()
        row = self.db.execute("SELECT quote FROM dex_quotes").fetchone()
        q = json.loads(row["quote"])
        q["as_of"] = "2025-01-01T00:00:00Z"
        self.db.execute("UPDATE dex_quotes SET quote=?", (json.dumps(q),))
        self.db.commit()
        with self.assertRaisesRegex(ValueError, "Stale"):
            self.send(p)
        with self.assertRaisesRegex(ValueError, "Stale"):
            self.preview()
        with patch.object(b.PaperBroker, "quote", side_effect=ValueError("missing tick")):
            with self.assertRaisesRegex(ValueError, "missing tick"):
                self.go("quote", symbol=self.sym)
        with self.assertRaisesRegex(ValueError, "No executable quote"):
            self.preview()
        self.assertFalse(self.go("state")["orders"])

    def test_broker_mismatch_blocks_then_recovers(self):
        self.send(self.preview())
        self.db.execute("UPDATE dex_sim_orders SET quantity=12")
        self.db.commit()
        with self.assertRaisesRegex(ValueError, "Unmatched"):
            self.go("reconcile")
        self.assertFalse(self.go("state")["reconciled"])
        with self.assertRaisesRegex(ValueError, "Disconnected"):
            self.preview()
        self.db.execute("UPDATE dex_sim_orders SET quantity=2")
        self.db.commit()
        self.assertTrue(self.go("reconcile")["reconciled"])
        self.go("disconnect")
        with self.assertRaisesRegex(ValueError, "Disconnected"):
            self.preview()

    def test_missing_venue_execution_keeps_reconciliation_blocked(self):
        oid = self.send(self.preview())["order_id"]
        self.db.execute(
            "UPDATE dex_sim_orders SET filled_quantity=1,status='PARTIALLY_FILLED' WHERE client_id=?", (oid,)
        )
        self.db.commit()
        with self.assertRaisesRegex(ValueError, "disagree"):
            self.go("reconcile")
        self.assertFalse(self.go("state")["connected"])

    def test_missing_future_crossed_sizes_never_preview(self):
        q = self.go("quote", symbol=self.sym)["quote"]
        for bad in (dict(bid=None), dict(bid=3.0), dict(ask_size=0), dict(as_of="2027-01-01T00:00:00Z")):
            with patch.object(b.PaperBroker, "quote", return_value={**q, **bad}):
                with self.assertRaises(ValueError):
                    self.go("quote", symbol=self.sym)
            with self.assertRaises(ValueError):
                self.preview()

    def test_reconciliation_account_isolation(self):
        s = e.dispatch(
            self.db, "exec_state", dict(mode="LIVE", scope_account_id="sandbox-check", session_id="first")
        )
        self.assertFalse(s["reconciled"])
        self.assertIsNone(s["buying_power"])
        self.assertFalse(s["instruments"])
        with self.assertRaisesRegex(ValueError, "live account"):
            e.dispatch(
                self.db, "exec_quote", dict(mode="LIVE", scope_account_id="sandbox-check", symbol=self.sym)
            )
        with self.assertRaisesRegex(ValueError, "may not receive"):
            e.dispatch(self.db, "exec_state", dict(mode="PAPER", _broker={"secret": "DO-NOT-STORE"}))
        self.assertFalse("DO-NOT-STORE" in str(list(self.db.iterdump())))


class FixtureTransport:
    """Model documented live HTTP shapes. No networking, accounts, or working keys."""

    def __init__(self):
        self.identity = "fixture-alpaca-account"
        self.orders = {}
        self.writes = []
        self.clock = datetime(2026, 12, 9, 15, 0, tzinfo=timezone.utc)
        self.quote_time = self.clock
        self.timeout_submit = False
        self.entitled = True
        self.positions = []
        self.fills = []
        self.options_bp = "50000.0"
        self.level = 2
        self.failed_positions = False
        self.extra_working = False

    def api(self, path, method="GET", body=None, *, data=False, missing=False, params=None):
        if method != "GET":
            self.writes.append((method, path, body))
        if path == "/v2/account":
            return dict(
                id=self.identity,
                status="ACTIVE",
                account_blocked=False,
                trading_blocked=False,
                trade_suspended_by_user=False,
                options_approved_level=2,
                options_trading_level=self.level,
                options_buying_power=self.options_bp,
                buying_power="200000.0",
                cash="50000.0",
            )
        if path == "/v2/clock":
            return dict(timestamp=b.ts(self.clock), is_open=True)
        if path == "/v2/positions":
            if self.failed_positions:
                raise b.BrokerUnavailable("Missing account snapshot.")
            return self.positions
        if path.startswith("/v2/account/activities/"):
            return self.fills
        if method == "GET" and path == "/v2/orders":
            rows = [r for r in self.orders.values() if r["status"] == "new"]
            if self.extra_working:
                rows.append(
                    dict(
                        id="external",
                        client_order_id="external",
                        status="new",
                        qty="1",
                        filled_qty="0",
                        symbol="SPY",
                        side="buy",
                        limit_price="500",
                    )
                )
            return rows
        if path == "/v2/orders:by_client_order_id":
            return self.orders.get(params["client_order_id"])
        if path.startswith("/v2/options/contracts/"):
            return dict(
                symbol=b.FIXTURE_OPTION,
                status="active",
                tradable=True,
                size="100",
                root_symbol="SPY",
                underlying_symbol="SPY",
                style="american",
                expiration_date="2027-01-15",
                type="call",
                strike_price="600",
            )
        if path == "/v1beta1/options/quotes/latest":
            assert params["feed"] == "opra" and data
            if not self.entitled:
                raise b.BrokerUnavailable("Broker permission or data entitlement denied.")
            return {
                "quotes": {b.FIXTURE_OPTION: dict(bp=1.9, ap=2, bs=1, **{"as": 1}, t=b.ts(self.quote_time))}
            }
        if method == "POST" and path == "/v2/orders":
            assert body["type"] == "limit" and body["position_intent"] == "buy_to_open"
            oid = body["client_order_id"]
            r = dict(
                id="remote-" + oid,
                client_order_id=oid,
                status="new",
                qty=body["qty"],
                filled_qty="0",
                symbol=body["symbol"],
                side=body["side"],
                limit_price=body["limit_price"],
            )
            self.orders[oid] = r
            if self.timeout_submit:
                raise b.BrokerUnavailable("Acknowledgement lost.")
            return r
        if method == "DELETE":
            self.orders[path.rsplit("remote-", 1)[-1]]["status"] = "canceled"
            return {}
        if method == "PATCH":
            old = self.orders[path.rsplit("remote-", 1)[-1]]
            old["status"] = "replaced"
            oid = body["client_order_id"]
            self.orders[oid] = {
                **old,
                "id": "remote-" + oid,
                "client_order_id": oid,
                "status": "new",
                "limit_price": body["limit_price"],
            }
            return self.orders[oid]
        raise AssertionError((path, method))


class LiveContractTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.path = Path(temp.name)
        self.db = sqlite3.connect(self.path / "desk.sqlite")
        self.addCleanup(self.db.close)
        self.remote = FixtureTransport()
        clock = patch.object(b, "venue_now", return_value=self.remote.clock)
        clock.start()
        self.addCleanup(clock.stop)
        self.apipatch = patch.object(b.AlpacaBroker, "api", self.remote.api)
        self.apipatch.start()
        self.addCleanup(self.apipatch.stop)
        self.auth = dict(
            account_id="internal-one",
            broker="alpaca",
            environment="live",
            key="AK-TEST",
            secret="FAKE-NEVER-STORE-ACCESS",
            connected=True,
        )
        self.sym = b.FIXTURE_OPTION
        self.go("reconcile")
        self.go("quote", symbol=self.sym)

    def go(self, k, **a):
        args = {
            "mode": "LIVE",
            "scope_account_id": "internal-one",
            "session_id": "GUI-scope",
            "_broker": self.auth,
            **a,
        }
        return e.dispatch(self.db, "exec_" + k, args)

    def preview(self):
        return self.go(
            "preview", symbol=self.sym, side="BUY", quantity=1, limit_price=2, operator_armed=True
        )["preview"]["preview_id"]

    def send(self, p):
        (self.path / ("approval-" + p)).write_bytes(b"GUI-scope")
        return self.go("submit", preview_id=p, confirmed=True, operator_armed=True)

    def test_explicit_approval_is_required_and_consumed(self):
        pid = self.preview()
        confirm = self.path / ("approval-" + pid)
        with self.assertRaisesRegex(ValueError, "approval revoked"):
            self.go("submit", preview_id=pid, confirmed=True, operator_armed=True)
        self.assertFalse(self.remote.writes)
        confirm.write_bytes(b"other-session")
        with self.assertRaisesRegex(ValueError, "another session"):
            self.go("submit", preview_id=pid, confirmed=True, operator_armed=True)
        self.assertFalse(confirm.exists())
        self.assertFalse(self.remote.writes)
        self.send(pid)
        self.assertFalse(confirm.exists())
        self.assertEqual(len(self.remote.writes), 1)

    def test_options_buying_power_and_clock_drift_fail_closed(self):
        for capacity in (None, "125.00"):
            self.remote.options_bp = capacity
            self.go("reconcile")
            with self.assertRaisesRegex(ValueError, "buying power"):
                self.preview()
        self.remote.clock -= timedelta(seconds=45)
        with self.assertRaisesRegex(ValueError, "Broker clock"):
            self.go("reconcile")
        self.assertFalse(self.go("state")["reconciled"])
        self.assertFalse(self.remote.writes)

    def test_fills_positions_and_actual_limit_must_agree(self):
        oid = self.send(self.preview())["order_id"]
        venue = self.remote.orders[oid]
        venue.update(filled_qty="1", status="filled")
        fill = dict(
            id="first",
            order_id=venue["id"],
            price="2.05",
            qty="1",
            transaction_time=b.ts(self.remote.clock),
            symbol=self.sym,
            side="buy",
        )
        self.remote.fills.append(fill)
        with self.assertRaisesRegex(ValueError, "limit"):
            self.go("reconcile")
        fill["price"] = "2.00"
        with self.assertRaisesRegex(ValueError, "position change"):
            self.go("reconcile")
        self.assertFalse(self.go("state")["reconciled"])
        self.remote.positions = [dict(symbol=self.sym, side="long", qty="1", qty_available="1")]
        for _ in range(2):
            s = self.go("reconcile")
            self.assertTrue(s["reconciled"])
            self.assertEqual(len(s["fills"]), 1)
            self.assertEqual(s["orders"][0]["status"], "FILLED")
        self.assertEqual(len(self.remote.writes), 1)

    def test_live_default_off_confirm_permission_and_no_private_storage(self):
        with self.assertRaisesRegex(ValueError, "disabled"):
            self.go("preview", symbol=self.sym, side="BUY", quantity=1, limit_price=2)
        p = self.preview()
        with self.assertRaisesRegex(ValueError, "confirmation"):
            self.go("submit", preview_id=p, operator_armed=True)
        with self.assertRaisesRegex(ValueError, "disabled"):
            self.go("submit", preview_id=p, confirmed=True)
        self.remote.level = 1
        with self.assertRaisesRegex(ValueError, "permission"):
            self.send(p)
        self.assertFalse(self.remote.writes)
        dump = " ".join(self.db.iterdump())
        for secret in ("FAKE-NEVER", "AK-TEST", "fixture-alpaca-account", "internal-one"):
            self.assertNotIn(secret, dump)

    def test_unknown_submission_reconciles_by_client_without_retransmit(self):
        p = self.preview()
        self.remote.timeout_submit = True
        s = self.send(p)
        self.assertEqual(s["orders"][0]["status"], "UNKNOWN")
        self.assertFalse(s["reconciled"])
        self.assertTrue(self.send(p)["duplicate"])
        self.assertEqual(self.go("reconcile")["orders"][0]["status"], "ACCEPTED")
        self.assertEqual(len(self.remote.writes), 1)
        self.go("limits", disable_new=True)
        self.assertEqual(
            self.go("cancel", order_id=s["order_id"], confirmed=True)["orders"][0]["status"], "CANCELLED"
        )
        self.assertEqual([w[0] for w in self.remote.writes], ["POST", "DELETE"])

    def test_failed_connection_external_order_source_and_new_session(self):
        pid = self.preview()
        for kw in ({"environment": "paper"}, {"key": "PK-DEMO"}, {"connected": False}):
            with self.assertRaisesRegex(ValueError, "live account"):
                self.go(
                    "submit", preview_id=pid, confirmed=True, operator_armed=True, _broker={**self.auth, **kw}
                )
        with self.assertRaisesRegex(ValueError, "matching preview"):
            self.go(
                "submit", preview_id=pid, confirmed=True, operator_armed=True, session_id="new GUI session"
            )
        self.remote.failed_positions = True
        with self.assertRaisesRegex(ValueError, "Missing"):
            self.send(pid)
        self.remote.failed_positions = False
        self.remote.extra_working = True
        with self.assertRaisesRegex(ValueError, "outside"):
            self.go("reconcile")
        self.assertFalse(self.go("state")["reconciled"])
        self.assertFalse(self.remote.writes)

    def test_no_fallback_from_denied_live_quote(self):
        self.remote.entitled = False
        with self.assertRaisesRegex(ValueError, "entitlement"):
            self.go("quote", symbol=self.sym)
        self.assertFalse(self.go("state")["reconciled"])
        self.assertFalse(self.db.execute("SELECT * FROM dex_quotes").fetchall())
        self.assertFalse(self.remote.writes)

    def test_refresh_rechecks_and_rejects_stale_at_submit(self):
        pid = self.preview()
        self.remote.quote_time -= timedelta(minutes=1)
        with self.assertRaisesRegex(ValueError, "stale"):
            self.send(pid)
        self.assertFalse(self.remote.writes)

    def test_venue_identity_checked_for_cancel_and_submit(self):
        oid = self.send(self.preview())["order_id"]
        self.remote.identity = "different account"
        with self.assertRaisesRegex(ValueError, "identity mismatch"):
            self.go("cancel", order_id=oid, confirmed=True)
        with self.assertRaisesRegex(ValueError, "identity changed"):
            self.go("reconcile")
        self.assertEqual(len(self.remote.writes), 1)

    def test_readonly_check_and_price_replacement_payload(self):
        self.assertFalse(self.remote.writes)
        oid = self.send(self.preview())["order_id"]
        pid = self.go(
            "preview",
            symbol=self.sym,
            side="BUY",
            quantity=1,
            limit_price=1.99,
            replace_order_id=oid,
            operator_armed=True,
        )["preview"]["preview_id"]
        rr = self.send(pid)
        self.assertEqual({o["status"] for o in rr["orders"]}, {"ACCEPTED", "REPLACED"})
        self.assertEqual([w[0] for w in self.remote.writes], ["POST", "PATCH"])


if __name__ == "__main__":
    unittest.main()
