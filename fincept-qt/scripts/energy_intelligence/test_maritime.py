import csv
import json
import sqlite3
import tempfile
import unittest
import zipfile
from datetime import datetime, timezone
from pathlib import Path
from unittest.mock import patch

try:
    from . import maritime as m
except ImportError:
    import maritime as m


class MaritimeTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.db = sqlite3.connect(":memory:")
        self.addCleanup(self.db.close)
        self.fields = [
            "MMSI",
            "BaseDateTime",
            "LAT",
            "LON",
            "SOG",
            "VesselName",
            "VesselType",
            "Status",
            "Draft",
            "COG",
            "Heading",
            "Length",
            "Width",
            "Cargo",
            "TransceiverClass",
        ]
        self.t = m.epoch("2023-02-01T00:00:00Z")

    def point(self, minute, lat, lon, speed, **extra):
        return {
            "MMSI": "366123456",
            "BaseDateTime": m.utc(self.t + minute * 60),
            "LAT": lat,
            "LON": lon,
            "SOG": speed,
            "VesselType": 80,
            "VesselName": "TEST TANKER",
            "Status": 0,
            "Draft": 8,
            "COG": 360,
            "Heading": 511,
            "Length": 220,
            "Width": 35,
            "Cargo": 81,
            "TransceiverClass": "A",
            **extra,
        }

    def file(self, rows, name="test.csv"):
        p = Path(self.tmp.name) / name
        with p.open("w", newline="") as f:
            w = csv.DictWriter(f, self.fields)
            w.writeheader()
            w.writerows(rows)
        return p

    def run_action(self, action, **args):
        return m.maritime_command(self.db, action, args)

    def test_real_archives_persist_and_remain_separate(self):
        self.assertFalse(self.run_action("maritime")["vessels"])
        self.assertFalse(self.run_action("maritime_daily")["observations"])
        noaa = self.run_action("maritime_archive")
        self.assertEqual((len(noaa["vessels"]), noaa["coverage"]["rows_retained"]), (40, 2210))
        self.assertTrue(all(v["subtype"] is None and v["quantity"] is None for v in noaa["vessels"]))
        self.assertEqual(self.db.execute("select count(*) from energy_maritime_points").fetchone()[0], 2210)
        self.run_action("maritime_archive")
        self.assertEqual(self.db.execute("select count(*) from energy_maritime_points").fetchone()[0], 2210)
        self.assertTrue(
            all(x["coverage"] == "No archive coverage" for x in noaa["regions"] if x["id"] == "hormuz")
        )
        fin = self.run_action("maritime_archive", source="fintraffic")
        self.assertEqual(fin["daily"][0]["arrivals"], 4)
        self.assertEqual(fin["daily"][0]["departures"], 7)
        self.assertEqual(len(fin["events"]), 11)
        self.assertTrue(any(e["arrival_with_cargo"] is True for e in fin["events"]))
        self.assertTrue(
            all(e["confidence"] == "Source-reported actual" and e["quantity"] is None for e in fin["events"])
        )
        self.assertFalse(fin["vessels"])
        self.assertEqual({r["origin_id"] for r in fin["shipping"]}, {"FIKOK", "FIPOR"})
        self.assertTrue(
            all(r["imo"] and r["departure"] < r["arrival"] and r["quantity"] is None for r in fin["shipping"])
        )
        self.assertEqual(self.run_action("maritime")["events"], fin["events"])
        series = self.run_action("maritime_daily")["observations"]
        self.assertEqual(len(series), 8)
        self.assertTrue(all(r["series_id"].startswith("maritime.portnet.FISKV.") for r in series))
        self.assertTrue(all(r["published_at"] is None and not r["known_point_in_time"] for r in series))

    def test_archive_filter_gaps_subtypes_bounds_and_retry(self):
        good = self.point(1, 29.3, -94.8, 2)
        recent = dict(good, BaseDateTime=m.utc(datetime.now(timezone.utc).timestamp()))
        skip = [
            dict(good, VesselType=1025),
            dict(good, VesselType=36),
            dict(good, VesselName="USNS EXAMPLE"),
            dict(good, TransceiverClass="B"),
            dict(good, LAT=91),
            dict(good, MMSI="000000001"),
            recent,
        ]
        path = self.file(
            [good, good, *skip, self.point(5, 29.302, -94.799, 3), self.point(800, 29.31, -94.79, 0)]
        )
        z = path.with_suffix(".zip")
        with zipfile.ZipFile(z, "w") as fp:
            fp.write(path, "nested/sample.csv")
        result = self.run_action("maritime_import", path=str(z))
        v = result["vessels"][0]
        self.assertEqual((len(result["vessels"]), v["point_count"], len(v["segments"])), (1, 3, 2))
        self.assertIsNone(v["subtype"])
        self.assertIsNone(v["heading_deg"])
        self.assertIsNone(v["cog_deg"])
        self.assertFalse(result["events"])
        self.assertEqual(self.run_action("maritime_import", path=str(z))["coverage"], result["coverage"])
        with self.assertRaises(ValueError):
            self.run_action("maritime_import", path=str(self.file([recent])))
        self.assertEqual(self.run_action("maritime")["coverage"], result["coverage"])
        with patch.object(m, "MAX_ROWS", 2):
            limited = m.read_archive(z, self.t + 86400)[1]
        self.assertTrue(limited["truncated"])
        self.assertEqual(limited["rows_scanned"], 2)

    def test_observed_port_transitions_wait_and_censoring(self):
        # Invented paths exercise geofences, never used as product data.
        p = m.PORT_BY_ID["USTXT"]
        q = m.PORT_BY_ID["USGLS"]
        rows = [self.point(i, 29.418, -94.897, 0.2) for i in (0, 10, 20, 30, 40)]
        rows += [self.point(i, p[3], p[4], 0.1) for i in (50, 60, 70, 80)]
        rows += [self.point(90, 29.366, -94.847, 8), self.point(100, 29.343, -94.824, 8)]
        rows += [self.point(i, q[3], q[4], 0.1) for i in (110, 120, 130, 140)]
        d = self.run_action("maritime_import", path=str(self.file(rows)))
        calls = sorted(d["events"], key=lambda e: e["time"])
        self.assertEqual([e["event"] for e in calls], ["Arrival", "Departure", "Arrival"])
        self.assertEqual(calls[0]["wait_hours"], 0.67)
        self.assertEqual(calls[1]["dwell_hours"], 0.5)
        self.assertTrue(all(e["earliest"] < e["latest"] for e in calls))
        self.assertEqual(len(d["shipping"]), 1)
        self.assertIsNone(d["shipping"][0]["quantity"])
        self.assertIsNone(d["shipping"][0]["cargo"])
        rows[-4:] = [self.point(i, q[3], q[4], 0.1) for i in (610, 620, 630, 640)]
        d = self.run_action("maritime_import", path=str(self.file(rows)))
        self.assertFalse(d["shipping"])
        self.assertFalse(any(e["port_id"] == q[0] for e in d["events"]))

    def test_portnet_schedule_does_not_imply_actual_and_recent_response_is_aggregate(self):
        obj = {
            "portToVisit": "FISKV",
            "vesselTypeCode": 81,
            "portCallId": 12123,
            "mmsi": 366123456,
            "vesselName": "TEST TANKER",
            "arrivalWithCargo": True,
            "portAreaDetails": [
                {"eta": "2023-02-01T00:00:00Z", "ata": "2023-02-01T01:00:00Z", "etd": "2023-02-01T03:00:00Z"}
            ],
        }
        feed = {"portCalls": [obj]}
        r = m.finnish_events([feed, feed], "FISKV", "2023-02-01", "2023-02-02T00:01:00Z", True)
        self.assertEqual((r["daily"][0]["arrivals"], r["daily"][0]["departures"]), (1, 0))
        self.assertNotIn("366123456", json.dumps(r))
        self.assertNotIn("TEST TANKER", json.dumps(r))
        self.assertFalse(r["events"])
        self.assertFalse(
            m.finnish_events([{"portCalls": []}], "FISKV", "2023-02-01", "2023-02-02T00:01:00Z", False)["daily"]
        )

    def test_port_congestion_counts_unique_vessels_and_separate_waits(self):
        # Two waits by one tanker, one by another, plus a third tanker below the duration cutoff.
        fixes = [
            (
                "366100001",
                [
                    (0, 0.7),
                    (10, 0.7),
                    (20, 0.7),
                    (30, 0.7),
                    (40, 0.8),
                    (50, 0.2),
                    (65, 0.2),
                    (80, 0.2),
                    (95, 0.2),
                    (110, 0.2),
                ],
            ),
            ("366100002", [(70, 0.1), (85, 0.1), (100, 0.1)]),
            ("366100003", [(30, 0.2), (59, 0.2), (65, 0.8)]),
        ]
        reports = [
            self.point(minute, 29.418, -94.897, speed, MMSI=ship)
            for ship, points in fixes
            for minute, speed in points
        ]
        snapshot = self.run_action("maritime_import", path=str(self.file(reports)))
        port = next(p for p in snapshot["ports"] if p["id"] == "USTXT")
        day = next(d for d in snapshot["daily"] if d["port_id"] == "USTXT")
        self.assertEqual(
            (port["observed_vessels"], port["waiting_observed_vessels"], port["observed_wait_episodes"]),
            (3, 2, 3),
        )
        self.assertAlmostEqual(port["mean_wait_hours"], 2 / 3, places=2)
        self.assertEqual(
            (day["waiting_vessels"], day["wait_episodes"], day["wait_duration_sample_count"]), (2, 3, 3)
        )
        self.assertEqual(day["observed_wait_hours"], 2)
        self.assertAlmostEqual(day["mean_wait_hours"], 2 / 3, places=2)
        observed_slots = {minute // 15 for _, points in fixes for minute, _ in points}
        self.assertEqual(day["coverage_hours"], len(observed_slots) / 4)
        self.assertIsNone(day["mean_dwell_hours"])
        self.assertEqual(day["completed_visit_count"], 0)

    def test_wait_at_midnight_never_borrows_future_fixes_or_fills_a_single_fix(self):
        def days(minutes):
            reports = [self.point(i, 29.418, -94.897, 0.2) for i in minutes]
            snapshot = self.run_action("maritime_import", path=str(self.file(reports)))
            return [r for r in snapshot["daily"] if r["port_id"] == "USTXT"]

        first, second = days([1425, 1435, 1445, 1455, 1465])
        self.assertIsNone(first["waiting_vessels"])
        self.assertIsNone(first["wait_episodes"])
        self.assertIsNone(first["wait_duration_sample_count"])
        self.assertIsNone(first["mean_wait_hours"])
        self.assertEqual((second["waiting_vessels"], second["wait_episodes"]), (1, 1))
        self.assertEqual(second["wait_duration_sample_count"], 1)
        self.assertAlmostEqual(second["observed_wait_hours"], 20 / 60, places=2)
        self.assertAlmostEqual(second["mean_wait_hours"], 20 / 60, places=2)

        first, second = days([1390, 1405, 1420, 1445])
        self.assertEqual(
            (first["waiting_vessels"], first["wait_duration_sample_count"], first["observed_wait_hours"]),
            (1, 1, 0.5),
        )
        self.assertEqual(
            (second["waiting_vessels"], second["wait_episodes"], second["wait_duration_sample_count"]),
            (1, 1, 0),
        )
        self.assertIsNone(second["mean_wait_hours"])
        self.assertIsNone(second["observed_wait_hours"])

    def test_port_dwell_excludes_censored_visits_and_reported_actuals_have_no_inference_score(self):
        port = m.PORT_BY_ID["USTXT"]
        reports = []
        for ship, outside, inside in [
            ("366100001", [0, 80], [10, 20, 30, 40, 50, 60, 70]),  # Both crossings observed
            ("366100002", [190], [110, 130, 150, 170]),  # Left-censored
            ("366100003", [200], [210, 230, 250, 270]),  # Right-censored
        ]:
            reports.extend(self.point(i, 29.418, -94.897, 5, MMSI=ship) for i in outside)
            reports.extend(self.point(i, port[3], port[4], 0.3, MMSI=ship) for i in inside)
        snapshot = self.run_action("maritime_import", path=str(self.file(reports)))
        result = next(p for p in snapshot["ports"] if p["id"] == "USTXT")
        day = next(d for d in snapshot["daily"] if d["port_id"] == "USTXT")
        self.assertEqual((result["completed_visit_count"], result["mean_dwell_hours"]), (1, 1))
        self.assertEqual((day["completed_visit_count"], day["mean_dwell_hours"]), (1, 1))
        actual = self.run_action("maritime_archive", source="fintraffic")
        self.assertTrue(actual["events"])
        for event in actual["events"]:
            self.assertEqual(event["confidence"], "Source-reported actual")
            self.assertIsNone(event.get("evidence_score"))

    def test_source_dwell_pairs_one_actual_visit_on_departure_day_and_keeps_recent_results_aggregate(self):
        base = {"portToVisit": "FISKV", "vesselTypeCode": 81, "mmsi": 366981230, "vesselName": "TEST TANKER"}
        calls = [
            {
                **base,
                "portCallId": 98765,
                "portAreaDetails": [
                    {"ata": "2023-01-31T23:00:00Z", "atd": "2023-02-01T01:00:00Z"},
                    {"ata": "2023-02-01T02:00:00Z", "atd": "2023-02-01T06:00:00Z"},
                ],
            },
            {**base, "portCallId": 98766, "portAreaDetails": [{"ata": "2023-02-01T03:00:00Z"}]},
            {
                **base,
                "portCallId": 98767,
                "portAreaDetails": [{"eta": "2023-01-31T17:00:00Z", "atd": "2023-02-01T04:00:00Z"}],
            },
        ]

        def fetch(day, aggregate=False):
            # Both official arrival and departure queries can return the same call record.
            return m.finnish_events(
                [{"portCalls": calls}, {"portCalls": calls}], "FISKV", day, "2023-02-02T03:00:00Z", aggregate
            )

        previous = fetch("2023-01-31")["daily"][0]
        self.assertEqual(
            (previous["arrivals"], previous["departures"], previous["completed_visit_count"]), (1, 0, 0)
        )
        self.assertIsNone(previous["mean_dwell_hours"])
        reported = fetch("2023-02-01")
        day = reported["daily"][0]
        self.assertEqual(
            (day["arrivals"], day["departures"], day["completed_visit_count"], day["mean_dwell_hours"]),
            (1, 2, 1, 7),
        )
        self.assertIsNone(day.get("mean_wait_hours"))
        events = {e["port_call_id"]: e for e in reported["events"]}
        self.assertEqual(events["98765"]["dwell_hours"], 7)
        self.assertIsNone(events["98767"]["dwell_hours"])
        self.assertTrue(
            all(
                e["confidence"] == "Source-reported actual" and e.get("evidence_score") is None
                for e in events.values()
            )
        )
        recent = fetch("2023-02-01", True)
        self.assertEqual(recent["daily"], reported["daily"])
        self.assertFalse(recent["events"])
        self.assertFalse(any(port.get("calls") for port in recent["ports"]))
        encoded = json.dumps(recent)
        for identifier in ("366981230", "TEST TANKER", "98765"):
            self.assertNotIn(identifier, encoded)

    def test_geofence_event_score_uses_only_evidence_available_at_confirmation(self):
        port = m.PORT_BY_ID["USTXT"]
        fixes = [self.point(0, 29.418, -94.897, 5)]
        fixes += [self.point(i, port[3], port[4], 0.3) for i in range(10, 71, 10)]
        fixes += [self.point(80, 29.418, -94.897, 5)]
        partial = self.run_action("maritime_import", path=str(self.file(fixes[:4])))
        complete = self.run_action("maritime_import", path=str(self.file(fixes)))
        arrival, departure = sorted(complete["events"], key=lambda e: e["time"])
        self.assertEqual(partial["events"], [arrival])  # A later dwell cannot improve the arrival evidence.
        self.assertEqual((arrival["event"], departure["event"]), ("Arrival", "Departure"))
        for event, score, count, minutes, known in [(arrival, 56, 3, 20, 30), (departure, 91, 7, 60, 80)]:
            self.assertEqual(
                (
                    event["evidence_score"],
                    event["bracket_minutes"],
                    event["low_speed_fixes"],
                    event["low_speed_minutes"],
                ),
                (score, 10, count, minutes),
            )
            self.assertEqual(event["evidence_known_at"], m.utc(self.t + known * 60))
            self.assertGreaterEqual(event["evidence_known_at"], event["latest"])
            self.assertIn("heuristic", event["evidence_basis"].lower())
            self.assertIn("45", event["evidence_basis"])

    def test_legacy_cached_ais_summary_is_reconstructed_from_full_resolution_fixes(self):
        reports = [self.point(i, 29.418, -94.897, 0.2) for i in range(0, 61, 5)]
        with patch.object(m, "MAX_PATH", 2):
            snapshot = self.run_action("maritime_import", path=str(self.file(reports)))
        self.assertEqual(len(snapshot["vessels"][0]["positions"]), 2)
        self.assertEqual(self.db.execute("SELECT count(*) FROM energy_maritime_points").fetchone()[0], 13)
        expected = next(r for r in snapshot["daily"] if r["port_id"] == "USTXT")

        # Persist the fields a legacy profile knew. The source CSV may no longer be present.
        old = json.loads(json.dumps(snapshot))
        old["coverage"].pop("port_metrics_version", None)
        for row in old["daily"]:
            for key in (
                "waiting_vessels",
                "wait_episodes",
                "observed_wait_hours",
                "mean_wait_hours",
                "wait_duration_sample_count",
                "coverage_hours",
                "completed_visit_count",
                "mean_dwell_hours",
            ):
                row.pop(key, None)
        for row in old["ports"]:
            for key in (
                "waiting_observed_vessels",
                "observed_wait_episodes",
                "mean_wait_hours",
                "completed_visit_count",
                "mean_dwell_hours",
            ):
                row.pop(key, None)
        with self.db:
            self.db.execute("UPDATE energy_maritime_archive SET content=?", (json.dumps(old),))
            for row in old["daily"]:
                self.db.execute(
                    "UPDATE energy_maritime_days SET payload=? WHERE port=? AND day=?",
                    (json.dumps(row), row["port_id"], row["date"]),
                )
        (Path(self.tmp.name) / "test.csv").unlink()
        restored = self.run_action("maritime")
        rebuilt = next(r for r in restored["daily"] if r["port_id"] == "USTXT")
        for metric in ("mean_wait_hours", "observed_wait_hours", "waiting_vessels", "coverage_hours"):
            self.assertEqual(rebuilt[metric], expected[metric])
        self.assertEqual(rebuilt["coverage_hours"], 1.25)  # Two display points would cover only half an hour.
        self.assertEqual(self.run_action("maritime_daily")["rows"], restored["daily"])
        self.assertEqual(self.db.execute("SELECT count(*) FROM energy_maritime_points").fetchone()[0], 13)

    def test_region_baseline_requires_matched_prior_effort(self):
        rows = []
        for day in (0, 1, 2, 4, 5, 6):
            slots = range(4, 8) if day == 5 else range(4)
            repeats = 6 if day == 6 else 2
            for slot in slots:
                for k in range(repeats):
                    vessel = (2 * slot + k) % 4 if day == 4 else k % 2
                    rows.append(
                        self.point(day * 1440 + 15 * slot + k, 29.38, -94.886, 0, MMSI=str(366100000 + vessel))
                    )
        b = self.run_action("maritime_import", path=str(self.file(rows)))
        region = next(r for r in b["regions"] if r["id"] == "gulf_of_mexico")
        dates = {r["date"]: r for r in region["history"]}
        self.assertNotIn("2023-02-04", dates)
        row = dates["2023-02-05"]
        self.assertEqual(
            (row["matched_days"], row["coverage_hours"], row["baseline_vessels"], row["deviation_pct"]),
            (3, 1, 2, 100.0),
        )
        for day in ("2023-02-01", "2023-02-06", "2023-02-07"):
            self.assertIsNone(dates[day]["baseline_vessels"])
        self.assertTrue(
            any(
                r["series_id"].endswith(".region.gulf_of_mexico.deviation_pct") and r["value"] == 100
                for r in self.run_action("maritime_daily")["observations"]
            )
        )

    def test_cargo_documents_mass_conversion_and_corroboration(self):
        r = {
            "document_id": "invented-load",
            "document_type": "bill_of_lading",
            "source_url": "https://example.org/load",
            "reported_at": "2023-05-01T13:00:00Z",
            "operation": "loading",
            "event_utc": "2023-05-01T09:00:00Z",
            "departure_utc": "2023-05-01T10:00:00Z",
            "port_id": "USTXT",
            "vessel_type": "oil tanker",
            "vessel_name": "TEST TANKER",
            "mmsi": "366100011",
            "commodity": "crude oil",
            "method": "reported",
            "quantity": "50000",
            "unit": "metric_tonnes",
            "quantity_min": "49500",
            "quantity_max": "50500",
            "density_kg_m3": "850",
            "density_low_kg_m3": "840",
            "density_high_kg_m3": "860",
            "reference_temperature_c": "15",
            "density_source_url": "https://example.org/lab",
            "shipment_id": "invented-voyage",
        }

        def fixture(rows):
            f = Path(self.tmp.name) / "cargo.csv"
            with f.open("w", newline="") as out:
                w = csv.DictWriter(out, sorted(set().union(*(a for a in rows))))
                w.writeheader()
                w.writerows(rows)
            return str(f)

        a = self.run_action("maritime_cargo_import", path=fixture([r]))["shipping"][0]
        self.assertEqual(a["unit"], "bbl")
        self.assertAlmostEqual(a["quantity"], 50000 * 1000 / 850 / 0.158987294928, 3)
        self.assertAlmostEqual(a["low"], 49500 * 1000 / 860 / 0.158987294928, 3)
        self.assertAlmostEqual(a["high"], 50500 * 1000 / 840 / 0.158987294928, 3)
        self.assertIsNone(a["arrival"])
        self.assertIsNone(a["destination"])
        discharge = dict(
            r,
            document_id="invented-discharge",
            document_type="discharge_receipt",
            source_url="https://example.org/discharge",
            operation="discharge",
            reported_at="2023-05-04T13:00:00Z",
            event_utc="2023-05-04T10:00:00Z",
            arrival_utc="2023-05-04T08:00:00Z",
            port_id="USGLS",
            quantity="49700",
        )
        d = self.run_action("maritime_cargo_import", path=fixture([r, discharge]))
        self.assertEqual(len(d["shipping"]), 1)
        a = d["shipping"][0]
        self.assertEqual((a["origin_id"], a["destination_id"], len(a["documents"])), ("USTXT", "USGLS", 2))
        self.assertGreater(a["loaded_quantity"], a["discharged_quantity"])
        self.assertEqual(self.run_action("maritime_cargo")["coverage"]["rows_retained"], 2)
        bad = dict(r, quantity="999999999", document_id="bad", method="dwt")
        with self.assertRaises(ValueError):
            self.run_action("maritime_cargo_import", path=fixture([bad]))
        self.assertEqual(self.run_action("maritime")["coverage"]["rows_retained"], 2)
        survey = dict(
            r,
            document_id="survey",
            method="hydrostatic_change",
            document_type="independent_survey",
            displacement_before_t="24000",
            displacement_after_t="75000",
            noncargo_change_t="1000",
            combined_uncertainty_t="100",
            corrected_displacement="yes",
            calibration_url="https://example.org/ship-survey",
            corrections_url="https://example.org/corrections",
            shipment_id="",
        )
        for k in list(survey):
            if k.startswith("density") or k == "reference_temperature_c":
                del survey[k]
        res = self.run_action("maritime_cargo_import", path=fixture([survey]))
        rec = next(item for item in res["shipping"] if item["method"] == "hydrostatic_change")
        self.assertEqual((rec["quantity"], rec["unit"], rec["low"], rec["high"]), (50000, "t", 49900, 50100))
        with self.assertRaises(ValueError):
            self.run_action("maritime_cargo_import", path=fixture([dict(survey, corrected_displacement="")]))
        with self.assertRaises(ValueError):
            self.run_action("maritime_cargo_import", path=fixture([dict(r, density_source_url="")]))


if __name__ == "__main__":
    unittest.main()
