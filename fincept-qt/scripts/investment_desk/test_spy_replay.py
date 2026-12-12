import csv
import json
import sqlite3
import tempfile
import unittest
from datetime import date
from pathlib import Path

import replay
from spy_quotes import Dataset, read_file, session_times, stamp


class SpyReplayTest(unittest.TestCase):
    def setUp(self):
        self.db = sqlite3.connect(":memory:", isolation_level=None)
        self.addCleanup(self.db.close)
        self.raw = read_file(replay.FIXTURE)
        self.s = self.raw["sessions"][0]
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)

    def compare(self):
        return replay.LocalSingleLeg().compare(Dataset(self.raw))

    def decision(self, result, clock, variant="baseline"):
        at = stamp("2025-03-19T" + clock + ":00-04:00")
        return next(
            r
            for k in ("trades", "skipped", "unresolved")
            for r in result[k]
            if r["variant"] == variant and stamp(r["decision_at"]) == at
        )

    def test_full_spy_fixture_spread_costs_benchmark_and_drawdown(self):
        run = replay.dispatch(self.db, "replay_fixture", {})
        self.assertEqual((run["data_class"], run["mode"]), ("SAMPLE", "BACKTEST"))
        self.assertIn("Inconclusive", run["verdict"])
        self.assertEqual(run["comparison"]["matched_opportunity_clocks"], 12)
        held = {r["variant"]: r for r in run["summary"] if r["split"] == "test"}
        self.assertEqual((held["baseline"]["trades"], held["baseline"]["net_pnl"]), (4, 11.8))
        self.assertEqual((held["flow_filter"]["trades"], held["flow_filter"]["net_pnl"]), (2, -19.6))
        loss = self.decision(run, "12:30")
        self.assertEqual(
            (loss["entry_ask"], loss["entry_price"], loss["exit_bid"], loss["exit_price"]),
            (1.17, 1.18, 0.96, 0.95),
        )
        self.assertEqual(
            (loss["net_pnl"], loss["commissions_usd"], loss["spread_cost_vs_mid_usd"]), (-24.3, 1.30, 4.5)
        )
        self.assertEqual(held["baseline"]["drawdown_usd"], 24.3)
        stressed = [r for r in run["sensitivity"] if r["split"] == "test"]
        self.assertTrue(all(r["net_pnl"] < held[r["variant"]]["net_pnl"] for r in stressed))
        for filtered in (r for r in run["trades"] if r["variant"] == "flow_filter"):
            base = next(
                r
                for r in run["trades"]
                if r["variant"] == "baseline" and r["decision_at"] == filtered["decision_at"]
            )
            for key in (
                "entry_price",
                "exit_price",
                "net_pnl",
                "contract",
                "spot",
                "entry_quote_at",
                "exit_quote_at",
            ):
                self.assertEqual(base[key], filtered[key])

    def test_looks_at_latest_state_no_fallback_to_previous_or_print(self):
        # A valid earlier market in the same ten-second freshness window.
        crossed = self.s["quotes"][6]
        self.s["quotes"].append(
            dict(
                crossed,
                timestamp="2025-03-19T11:29:54-04:00",
                available_at="2025-03-19T11:29:55-04:00",
                bid=0.90,
            )
        )
        r = self.compare()
        self.assertEqual(self.decision(r, "11:30")["reason"], "crossed_option_quote")
        self.assertEqual(self.decision(r, "14:00")["reason"], "stale_option_quote")
        self.assertEqual(self.decision(r, "15:30")["reason"], "missing_quote_side_or_size")
        self.assertEqual(r["coverage"][0]["prints"], 1)
        self.s["quotes"].clear()
        r = self.compare()
        self.assertEqual(self.decision(r, "14:00")["reason"], "missing_option_quote")
        self.assertFalse(r["trades"])

    def test_delayed_newer_quote_and_late_old_revision_cannot_leak(self):
        q = self.s["quotes"][0]
        self.s["quotes"].extend(
            [
                dict(
                    q, timestamp="2025-03-19T09:59:59-04:00", available_at="2025-03-19T10:00:01-04:00", ask=2
                ),
                dict(
                    q, timestamp="2025-03-19T09:59:56-04:00", available_at="2025-03-19T10:00:00-04:00", ask=3
                ),
            ]
        )
        decision = self.decision(self.compare(), "10:00")
        self.assertEqual(decision["entry_ask"], 1.10)
        self.assertLessEqual(stamp(decision["entry_quote_known_at"]), stamp(decision["decision_at"]))

    def test_displayed_size_or_missing_underlying_blocks_entry(self):
        self.s["quotes"][0]["ask_size"] = 0
        self.s["spots"][2]["available_at"] = "2025-03-19T10:30:01-04:00"
        r = self.compare()
        self.assertEqual(self.decision(r, "10:00")["reason"], "insufficient_displayed_size")
        self.assertEqual(self.decision(r, "10:30")["reason"], "missing_or_stale_underlying")

    def test_delayed_flow_and_missing_coverage_are_distinct(self):
        r = self.compare()
        self.assertEqual(self.decision(r, "13:30", "flow_filter")["reason"], "flow_coverage_unknown")
        self.assertEqual(self.decision(r, "13:00", "flow_filter")["reason"], "no_qualifying_flow")
        self.assertEqual(self.decision(r, "12:00", "flow_filter")["reason"], "split_embargo")
        self.assertEqual(self.decision(r, "13:30")["status"], "CLOSED")
        self.s["flow_coverage"].append(
            {
                "start": "2025-03-19T13:15:00-04:00",
                "end": "2025-03-19T13:30:00-04:00",
                "available_at": "2025-03-19T13:30:01-04:00",
            }
        )
        self.assertEqual(
            self.decision(self.compare(), "13:30", "flow_filter")["reason"], "flow_coverage_unknown"
        )

    def test_unresolved_exit_keeps_entry_and_stops_following_trades(self):
        self.s["quotes"][11]["bid"] = None  # 12:35 exit
        r = self.compare()
        self.assertEqual(self.decision(r, "12:30")["status"], "UNRESOLVED")
        self.assertEqual(self.decision(r, "12:30")["entry_price"], 1.18)
        self.assertEqual(self.decision(r, "13:00")["reason"], "prior_unresolved_position")
        self.assertIsNone(r["comparison"]["heldout_filtered_minus_baseline_realized_usd"])
        self.assertTrue(all(s["net_pnl"] is None for s in r["summary"] if s["split"] == "test"))

    def test_analytics_preserve_timestamps_and_exclude_future_and_revised_fields(self):
        self.s["analytics"][0]["available_at"] = "2025-03-19T10:00:01-04:00"
        oi = self.s["analytics"][-1]
        oi["timestamp"] = "2025-03-18T16:00:00-04:00"
        early = self.decision(self.compare(), "10:00")["entry_analytics"]
        self.assertNotIn("iv", early)
        self.assertEqual(early["open_interest"]["timestamp"], "2025-03-18T20:00:00Z")
        self.assertIn("iv", self.decision(self.compare(), "10:30")["entry_analytics"])

    def test_adjusted_contracts_or_unavailable_contract_terms_excluded(self):
        self.raw["contracts"][0]["adjusted"] = True
        self.raw["contracts"][1]["known_at"] = "2025-03-19T10:00:01-04:00"
        self.assertEqual(self.decision(self.compare(), "10:00")["reason"], "no_eligible_standard_call")
        # No look-ahead to which of two possible contracts eventually has an exit.
        self.raw["contracts"][0]["adjusted"] = False
        self.raw["contracts"][0]["multiplier"] = 10
        self.assertEqual(self.decision(self.compare(), "10:00")["reason"], "no_eligible_standard_call")

    def test_utc_and_exchange_schedule_aware(self):
        for day, expected in (
            (date(2025, 3, 7), ("14:30", "21:00")),
            (date(2025, 3, 10), ("13:30", "20:00")),
            (date(2025, 11, 28), ("14:30", "18:00")),
        ):
            self.assertEqual(tuple(t.strftime("%H:%M") for t in session_times(day)), expected)
        for holiday in (date(2025, 1, 9), date(2025, 7, 4), date(2025, 3, 22)):
            with self.assertRaises(ValueError):
                session_times(holiday)
        self.assertEqual(stamp("2025-03-19T10:00:00-04:00"), stamp("2025-03-19T23:00:00+09:00"))
        with self.assertRaises(ValueError):
            stamp("2025-03-19T10:00")
        self.s["quotes"][0]["timestamp"] = "2025-03-19T16:10:00-04:00"
        with self.assertRaises(ValueError):
            self.compare()

    def test_nanosecond_timestamps_never_move_into_the_past(self):
        start = stamp("2025-03-19T10:00:00-04:00")
        self.assertGreater(stamp("2025-03-19T14:00:00.000000001Z"), start)
        self.assertEqual(stamp("2025-03-19T13:59:59.999999999Z"), start)
        self.s["quotes"][0]["available_at"] = "2025-03-19T10:00:00.000000001-04:00"
        row = self.decision(self.compare(), "10:00")
        self.assertEqual(row["status"], "SKIPPED")

    def test_no_subcent_fill_rounded_in_favor_of_strategy(self):
        self.s["quotes"][0]["ask"] = 1.104
        self.assertEqual(self.decision(self.compare(), "10:00")["reason"], "unsupported_subcent_quote")

    def test_conflicting_data_is_rejected(self):
        self.s["quotes"].append(dict(self.s["quotes"][0], ask=3))
        with self.assertRaisesRegex(ValueError, "Conflicting"):
            self.compare()
        self.s["quotes"].pop()
        self.raw["contracts"][0]["strike"] += 1
        with self.assertRaisesRegex(ValueError, "identifier conflicts"):
            self.compare()

    def test_immutable_repeatable_import_export_and_holdout_lock(self):
        saved = replay.dispatch(self.db, "replay_fixture", {})
        path = Path(self.dir.name) / "session.json"
        path.write_text(json.dumps(self.raw), encoding="utf8")
        imported = replay.dispatch(self.db, "replay_import", {"path": str(path)})
        self.assertEqual(imported, saved)
        self.assertEqual(len(replay.dispatch(self.db, "replay_runs", {})["runs"]), 1)
        run_id = saved["run_id"]
        self.assertEqual(replay.dispatch(self.db, "replay_open", {"run_id": run_id}), saved)
        out = path.with_suffix(".csv")
        replay.dispatch(self.db, "replay_export", {"run_id": run_id, "path": str(out)})
        with out.open(encoding="utf8", newline="") as f:
            rows = list(csv.DictReader(f))
        self.assertEqual(len(rows), 24)
        self.assertTrue(all(r["mode"] == "BACKTEST" and r["data_class"] == "SAMPLE" for r in rows))
        self.assertTrue(any(r.get("net_pnl") and float(r["net_pnl"]) < 0 for r in rows))
        with self.assertRaises(FileExistsError):
            replay.dispatch(self.db, "replay_export", {"run_id": run_id, "path": str(out)})
        handoff = Path(self.dir.name) / "engine-request.json"
        replay.dispatch(self.db, "replay_export_request", {"run_id": run_id, "path": str(handoff)})
        self.assertEqual(json.loads(handoff.read_text())["dataset"], self.raw)
        self.raw["holdout_start"] = "2025-03-19T13:00:00-04:00"
        self.raw["source"] = "Changed source label"
        self.s["quotes"].reverse()
        path.write_text(json.dumps(self.raw), encoding="utf8")
        with self.assertRaisesRegex(ValueError, "sealed"):
            replay.dispatch(self.db, "replay_import", {"path": str(path)})
        self.assertEqual(len(replay.dispatch(self.db, "replay_runs", {})["runs"]), 1)

    def test_operator_cannot_relabel_sample_as_real_history(self):
        self.raw["data_class"] = "HISTORICAL"
        with self.assertRaisesRegex(ValueError, "must remain SAMPLE"):
            self.compare()
        self.raw["source"] = "Renamed by operator"
        self.raw["flow_definition"] = "Renamed classification"
        self.s["quotes"].reverse()
        self.s["spots"].reverse()
        with self.assertRaisesRegex(ValueError, "must remain SAMPLE"):
            self.compare()

    def test_atomic_storage_on_autocommit_connection(self):
        replay.schema(self.db)
        self.db.execute("""CREATE TRIGGER failing_run BEFORE INSERT ON desk_replay_run
                         BEGIN SELECT RAISE(ABORT,'simulated write failure'); END""")
        with self.assertRaises(sqlite3.IntegrityError):
            replay.dispatch(self.db, "replay_fixture", {})
        for table in ("desk_replay_dataset", "desk_replay_run", "desk_replay_holdout"):
            self.assertEqual(self.db.execute("SELECT count(*) FROM " + table).fetchone()[0], 0)

    def test_bad_input_never_creates_run(self):
        path = Path(self.dir.name) / "input.json"
        path.write_text('{"schema":"a","schema":"b"}', encoding="utf8")
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            replay.dispatch(self.db, "replay_import", {"path": str(path)})
        self.assertEqual(replay.dispatch(self.db, "replay_runs", {})["runs"], [])
        with self.assertRaisesRegex(ValueError, "Unknown replay"):
            replay.dispatch(self.db, "order_submit", {})


if __name__ == "__main__":
    unittest.main()
