import tempfile
import threading
import unittest
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
from pathlib import Path
from unittest.mock import patch

import alerts
import store
import weather
import worker


def obs(period="2020-01-01", value=10):
    return {
        "series_id": "inventory",
        "period": period,
        "value": value,
        "provider": "Test agency",
        "unit": "barrels",
        "frequency": "weekly",
    }


class LocalResearchStoreTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.path = Path(self.directory.name) / "energy.sqlite"
        self.db = store.connect(self.path)

    def tearDown(self):
        self.db.close()
        self.directory.cleanup()

    def test_schema_reopen_and_newer_version(self):
        self.assertEqual(self.db.execute("PRAGMA user_version").fetchone()[0], 3)
        with closing(store.connect(self.path)) as other:
            self.assertEqual(other.execute("PRAGMA quick_check").fetchone()[0], "ok")
        self.db.execute("PRAGMA user_version=99")
        with self.assertRaisesRegex(ValueError, "newer"):
            store.connect(self.path)

    def test_upgrade_from_v1_preserves_alerts_and_measurements(self):
        store.ingest(self.db, [obs()])
        self.db.execute("DROP TABLE alert_cursor")
        self.db.execute("PRAGMA user_version=1")
        self.db.commit()
        with closing(store.connect(self.path)) as upgraded:
            self.assertEqual(upgraded.execute("PRAGMA user_version").fetchone()[0], 3)
            self.assertEqual(store.history(upgraded, "inventory")[0]["value"], 10)

    def test_retention_does_not_retrigger_or_delete_observations(self):
        alerts.add_rule(
            self.db,
            {
                "series_id": "inventory",
                "metric": "level",
                "op": "above",
                "threshold": 1,
                "cooldown": 0,
                "notify": True,
            },
            ["inventory"],
        )
        store.ingest(self.db, [obs()])
        with patch("store.now", return_value="2025-01-20T12:00:00Z"):
            alerts.evaluate(self.db, lambda _: [dict(obs(), available_at="2025-01-20T00:00:00Z")])
        store.set_setting(self.db, "retention_days", 90)
        worker.prune_alerts(self.db)
        self.assertEqual(alerts.view(self.db)["alerts"], [])
        self.assertEqual(
            alerts.evaluate(self.db, lambda _: [dict(obs(), available_at="2025-01-20T00:00:00Z")]), []
        )
        self.assertEqual(store.history(self.db, "inventory")[0]["value"], 10)

    def test_vintage_revisions_duplicate_and_atomicity(self):
        a = obs()
        self.assertEqual(store.ingest(self.db, [a], "2020-01-03T11:00Z"), 1)
        self.assertEqual(store.ingest(self.db, [a], "2020-01-04T11:00Z"), 0)
        self.assertEqual(store.ingest(self.db, [dict(a, value=12)], "2020-02-01T12:00Z"), 1)
        self.assertEqual(store.history(self.db, "inventory", "2020-01-31T00:00Z")[0]["value"], 10)
        self.assertEqual(store.history(self.db, "inventory")[0]["value"], 12)
        with self.assertRaises(ValueError):
            store.ingest(self.db, [dict(a, value=13), dict(a, value=float("nan"))])
        self.assertEqual(len(store.history(self.db, "inventory", vintages=True)), 2)
        r = dict(a, published_at="2020-01-02T15:00Z", evidence="Original test release")
        store.ingest(self.db, [r], archived=True)
        self.assertEqual(store.history(self.db, "inventory", "2020-01-02T14:59Z"), [])
        self.assertEqual(store.history(self.db, "inventory", "2020-01-02T15:01Z")[0]["value"], 10)

    def test_bound_and_receipt_are_separate_from_ingestion(self):
        a = dict(
            obs(),
            available_at="2020-01-03T05:00:00Z",
            published_at=None,
            known_point_in_time=True,
            evidence="original dated release",
        )
        store.ingest(self.db, [a], at="2025-01-01T00:00:00Z", archived=True)
        r = store.history(self.db, "inventory", "2020-01-04T10:00Z")[0]
        self.assertIsNone(r["published_at"])
        self.assertNotEqual(r["ingested_at"], r["available_at"])
        store.ingest(self.db, [dict(a, value=11)], at="2025-01-02T00:00:00Z", snapshot_at="2024-12-01T00:00Z")
        self.assertEqual(store.history(self.db, "inventory", "2021-01-01T00:00Z")[0]["value"], 10)

    def test_concurrent_lease_and_cache_after_outage(self):
        barrier = threading.Barrier(3)

        def claim():
            db = store.connect(self.path)
            try:
                barrier.wait()
                return store.claim(db, "EIA", 180)
            finally:
                db.close()

        with ThreadPoolExecutor(3) as pool:
            self.assertEqual(sum(pool.map(lambda _: claim(), range(3))), 1)
        store.ingest(self.db, [obs()])
        store.record_health(self.db, "EIA", 10, 1)
        store.record_health(self.db, "EIA", 10, 0, "HTTP 429")
        health = self.db.execute("SELECT * FROM health").fetchone()
        self.assertTrue(health["last_ok"])
        self.assertEqual(health["error"], "HTTP 429")
        self.assertEqual(store.history(self.db, "inventory")[0]["value"], 10)

    def test_provider_wide_backoff_and_failover(self):
        from urllib.error import HTTPError

        err = HTTPError("https://www.eia.gov", 429, "rate limited", {"Retry-After": "7200"}, None)
        with patch("fundamentals.fetch_group", side_effect=err) as remote:
            with self.assertRaises(HTTPError):
                worker.refresh(self.db, "wti_spot")
            with self.assertRaisesRegex(ValueError, "cooling down"):
                worker.refresh(self.db, "brent_spot")
            self.assertEqual(remote.call_count, 1)
        worker.provider_ready(self.db, "BLS")

    def test_spread_requires_matching_dates_and_both_legs(self):
        wa = dict(obs(), series_id="wti_spot")
        be = dict(obs(), series_id="brent_spot", value=13)
        store.ingest(self.db, [wa], "2020-01-02T00:00Z")
        store.ingest(self.db, [be], "2020-01-03T00:00Z")
        store.ingest(self.db, [dict(be, value=15)], "2020-01-04T00:00Z")
        self.assertFalse(worker.series_rows(self.db, worker.SPREAD, "2020-01-02T23:00Z"))
        self.assertEqual(
            [r["value"] for r in worker.series_rows(self.db, worker.SPREAD, vintages=True)], [-3, -5]
        )

    def test_alert_dedup_cooldown_sources_and_missing(self):
        a = {
            "series_id": "inventory",
            "metric": "level",
            "op": "above",
            "threshold": 5,
            "cooldown": 24,
            "notify": True,
        }
        alerts.add_rule(self.db, a, ["inventory"])
        rows = lambda s: store.history(self.db, s)
        self.assertEqual(alerts.evaluate(self.db, rows), [])
        store.ingest(self.db, [obs()], evidence="source release")
        self.assertEqual(len(alerts.evaluate(self.db, rows)), 1)
        self.assertEqual(alerts.evaluate(self.db, rows), [])
        store.ingest(self.db, [obs("2020-01-08", 30)])
        self.assertEqual(alerts.evaluate(self.db, rows), [])
        event = alerts.view(self.db)["alerts"][0]
        self.assertEqual(event["source"], "Test agency")
        self.assertIn("source release", event["evidence"])

    def test_deleted_rule_cannot_suppress_a_different_rule(self):
        args = {
            "series_id": "inventory",
            "metric": "level",
            "op": "above",
            "threshold": 1,
            "cooldown": 24,
            "notify": True,
        }
        store.ingest(self.db, [obs()])

        def fn(k):
            return store.history(self.db, k)

        alerts.add_rule(self.db, args, ["inventory"])
        self.assertTrue(alerts.evaluate(self.db, fn))
        with self.db:
            self.db.execute("DELETE FROM rules")
        alerts.add_rule(self.db, args, ["inventory"])
        self.assertTrue(alerts.evaluate(self.db, fn))
        self.assertEqual(len(alerts.view(self.db)["alerts"]), 2)

    def test_source_identity_on_older_backfill(self):
        store.ingest(self.db, [obs()], at="2023-05-05T00:00:00Z")
        with self.assertRaisesRegex(ValueError, "source"):
            store.ingest(self.db, [dict(obs("2019-01-01"), unit="gallons")], at="2021-05-05T00:00:00Z")

    def test_weather_unavailable_vs_empty_bulletin(self):
        with self.assertRaises(ValueError):
            weather.parse({"features": []})
        data = weather.parse({"type": "FeatureCollection", "updated": "2026-01-01T10:00:00Z", "features": []})
        self.assertEqual(data["rows"], [])
        self.assertTrue(data["source"].startswith("https://api.weather.gov/"))


if __name__ == "__main__":
    unittest.main()
