"""Exercise the actual offline workspace on its distributed, attributed observations."""

import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import fundamentals
import store
import worker


class WorkspaceIntegration(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.db = store.connect(Path(cls.tmp.name) / "profile" / "energy.sqlite")
        worker.seed(cls.db)

    @classmethod
    def tearDownClass(cls):
        cls.db.close()
        cls.tmp.cleanup()

    def test_repeat_open_normalizes_once(self):
        count = self.db.execute("SELECT count(*) FROM observations").fetchone()[0]
        worker.seed(self.db)
        self.assertEqual(count, self.db.execute("SELECT count(*) FROM observations").fetchone()[0])
        home = worker.dispatch(self.db, "overview", {})
        self.assertGreater(len(home["rows"]), 18)
        oil = worker.dispatch(self.db, "fundamentals", {"series_id": "commercial_crude_stocks"})
        self.assertGreater(len(oil["rows"]), 2000)
        unread = worker.dispatch(self.db, "fundamentals", {"series_id": "brent_spot"})
        self.assertEqual(unread["rows"], [])

    def test_archive_replay_and_unobserved_research(self):
        past = worker.dispatch(
            self.db, "fundamentals", {"series_id": "commercial_crude_stocks", "as_of": "2022-02-01T23:00:00Z"}
        )
        self.assertTrue(past["rows"])
        self.assertTrue(all(r["available_at"] <= "2022-02-01T23:00:00Z" for r in past["rows"]))
        result = worker.dispatch(self.db, "research", {"series_id": "commercial_crude_stocks", "asset": "WTI"})
        self.assertEqual(result["prices"], 0)
        self.assertTrue(all(e["n"] == 0 for e in result["events"]))
        self.assertEqual(result["options_backtest"]["status"], "needs_option_quotes")

    def test_down_source_keeps_previous_series(self):
        with patch.object(fundamentals, "fetch_group", side_effect=TimeoutError("offline test")):
            data = worker.dispatch(self.db, "refresh", {"series_id": "commercial_crude_stocks"})
        self.assertTrue(data["rows"])
        self.assertIn("unavailable", data["note"])
        self.assertIn("offline test", data["health"]["error"])

    def test_geographic_and_financial_normal_routes(self):
        tx = worker.dispatch(self.db, "maritime_archive", {"source": "noaa"})
        self.assertEqual(len(tx["vessels"]), 40)
        fi = worker.dispatch(self.db, "maritime_archive", {"source": "fintraffic"})
        self.assertTrue(fi["events"])
        self.assertTrue(worker.dispatch(self.db, "maritime_daily", {})["observations"])
        self.assertGreaterEqual(len(worker.dispatch(self.db, "market_overview", {})["watchlist"]), 25)
        scan = worker.dispatch(self.db, "signals", {"series_id": "commercial_crude_stocks", "asset": "WTI"})
        self.assertTrue(scan["scanner"])
        self.assertGreater(len(scan["universe"]), 15)
        old = next(r for r in scan["universe"] if "world" in r["series_id"] and "exports" in r["series_id"])
        self.assertIn("stale", old["coverage"])
        self.assertTrue(all(r["matched_events"] == 0 for r in scan["scanner"]))


if __name__ == "__main__":
    unittest.main()
