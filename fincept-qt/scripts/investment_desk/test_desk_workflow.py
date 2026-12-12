"""Exercise Velo's JSON process boundary, journal privacy and cross-session storage."""

import csv
from contextlib import closing
import json
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile
import unittest
import worker


class DeskWorkflowTest(unittest.TestCase):
    symbol = "SPY270115C00600000"

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.db = self.root / "investment_desk" / "desk.sqlite"

    def app(self, action, **args):
        # A new isolated process per request matches the Windows embedded interpreter.
        request = {"action": action, "args": args}
        proc = subprocess.run(
            [sys.executable, "-BI", worker.__file__, "--db", str(self.db)],
            input=json.dumps(request),
            capture_output=True,
            encoding="utf-8",
            check=True,
            timeout=20,
        )
        self.assertFalse(proc.stderr)
        return json.loads(proc.stdout)

    def local(self, action, **args):
        return worker.invoke(self.db, {"action": action, "args": args})

    def ticket(self, call):
        call("exec_reconcile", mode="PAPER")
        call("exec_quote", mode="PAPER", symbol=self.symbol)
        p = call("exec_preview", mode="PAPER", symbol=self.symbol, side="BUY", quantity=2, limit_price=2)
        return p["preview"]["preview_id"]

    def test_process_boundary_to_trade_review_and_ledger(self):
        run = self.app("replay_fixture")
        self.assertEqual((run["mode"], run["data_class"]), ("BACKTEST", "SAMPLE"))
        pid = self.ticket(self.app)
        order = self.app("exec_submit", mode="PAPER", preview_id=pid, confirmed=True)
        order_id = order["order_id"]
        again = self.app("exec_submit", mode="PAPER", preview_id=pid, confirmed=True)
        self.assertEqual(again["order_id"], order_id)
        self.assertTrue(again["duplicate"])
        for n in (1, 2):
            page = self.app("exec_advance", mode="PAPER", order_id=order_id)
            self.assertEqual(len(page["fills"]), n)
            self.assertEqual(page["fills"][0]["symbol"], self.symbol)
            self.assertEqual(page["fills"][0]["side"], "BUY")
        state = self.app("exec_reconcile", mode="PAPER")
        self.assertEqual(len(state["orders"]), 1)
        self.assertEqual(state["positions"][0]["unrealized_pnl"], -21.3)
        self.assertEqual(state["positions"][0]["delta"], 100)
        entry = self.app(
            "journal_save",
            mode="PAPER",
            order_id=order_id,
            expected_revision=0,
            entry_reason="Limit entry",
            invalidation="Unexpected news",
            lesson="Partial fills require separate verification",
            planned_risk="405.00",
            actual_risk="401.30",
        )
        self.assertEqual(entry["summary"]["reviewed_max_loss"], 401.30)
        self.assertEqual(entry["summary"]["net_cash_flow"], -401.30)
        self.assertEqual(entry["summary"]["actual_fees"], 1.30)
        self.assertEqual(entry["summary"]["average_fill"], 2)
        saved = self.app("journal_state", mode="PAPER", order_id=order_id)
        self.assertEqual(saved["review"], entry["review"])
        self.assertEqual(saved["review"]["planned_risk"], 405)
        self.assertIn(
            "another window",
            self.app("journal_save", mode="PAPER", order_id=order_id, expected_revision=0)["error"],
        )
        self.assertEqual(self.app("replay_open", run_id=run["run_id"]), run)
        live = self.app("journal_state", mode="LIVE", scope_account_id="another")
        self.assertFalse(live["orders"])
        self.assertEqual(live["mode"], "LIVE")
        self.assertIn(
            "existing order",
            self.app("journal_state", mode="LIVE", scope_account_id="another", order_id=order_id)["error"],
        )
        other = worker.invoke(
            self.root / "another" / "desk.sqlite", {"action": "exec_state", "args": {"mode": "PAPER"}}
        )
        self.assertFalse(other["orders"])

    def test_trade_log_retains_rejection_and_escapes_notes(self):
        pid = self.ticket(self.local)
        order_id = self.local("exec_submit", mode="PAPER", preview_id=pid, confirmed=True)["order_id"]
        self.local("exec_advance", mode="PAPER", order_id=order_id, fixture_response="REJECT")
        for bad in ("-500", "inf", "nan", "1.5e30"):
            with self.assertRaises(ValueError):
                self.local(
                    "journal_save", mode="PAPER", order_id=order_id, expected_revision=0, planned_risk=bad
                )
        self.local(
            "journal_save",
            mode="PAPER",
            order_id=order_id,
            expected_revision=0,
            entry_reason=" =1+1",
            invalidation="+demo",
            lesson="private study text",
        )
        for include in (False, True):
            target = self.root / f"journal-{include}.csv"
            options = dict(mode="PAPER", path=str(target), include_notes=include)
            result = self.local("journal_export", **options)
            with target.open(encoding="utf-8-sig", newline="") as f:
                rows = list(csv.DictReader(f))
            self.assertEqual(result["rows"], len(rows))
            self.assertEqual(rows[0]["status"], "REJECTED")
            self.assertEqual(rows[0]["net_cash_flow"], "")
            self.assertFalse([r for r in rows if r["record"] == "fill"])
            self.assertEqual({r["mode"] for r in rows}, {"PAPER"})
            self.assertFalse({"scope", "broker_id", "buying_power", "balance", "account_id"} & rows[0].keys())
            if include:
                self.assertEqual(rows[0]["entry_reason"], "'=1+1")
                self.assertEqual(rows[0]["invalidation"], "'+demo")
            else:
                self.assertNotIn("private study text", target.read_text(encoding="utf-8-sig"))
            with self.assertRaisesRegex(ValueError, "already exists"):
                self.local("journal_export", **options)

    def test_expired_credential_and_environment_errors_are_private(self):
        marker = "REDACT_CANARY_TEST_VALUE"
        bad = dict(
            account_id="test-profile",
            broker="alpaca",
            environment="paper",
            connected=True,
            key="invalid",
            secret=marker,
        )
        for action in ("exec_reconcile", "journal_state", "replay_fixture"):
            r = self.app(action, mode="LIVE", session_id="QA", scope_account_id="test-profile", _broker=bad)
            self.assertIn("error", r)
            self.assertNotIn(marker, str(r))
        r = self.app("exec_reconcile", mode="PAPER", _broker=bad)
        self.assertIn("error", r)
        for artifact in self.db.parent.iterdir():
            self.assertNotIn(marker.encode(), artifact.read_bytes())
        with closing(sqlite3.connect(self.db)) as db:
            self.assertFalse(db.execute("SELECT * FROM dex_orders").fetchall())

    def test_worker_refuses_missing_quote_bad_order_type_and_unknown_mode(self):
        self.local("exec_reconcile", mode="PAPER")
        valid = dict(mode="PAPER", symbol="SPY", side="BUY", quantity=1, limit_price=600)
        with self.assertRaisesRegex(ValueError, "No executable quote"):
            self.local("exec_preview", **valid)
        self.local("exec_quote", mode="PAPER", symbol="SPY")
        for update in (
            {"mode": "UNKNOWN"},
            {"order_type": "MARKET"},
            {"time_in_force": "GTC"},
            {"legs": ["A", "B"]},
        ):
            with self.assertRaises(ValueError):
                self.local("exec_preview", **{**valid, **update})
        self.assertFalse(self.local("exec_state", mode="PAPER")["orders"])
