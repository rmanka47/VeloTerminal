"""Run with python -m unittest discover -s fincept-qt/scripts/energy_intelligence -p test_fundamentals.py."""

import io
import json
import tempfile
import unittest
import zipfile
from datetime import UTC, date, datetime
from pathlib import Path
from unittest.mock import patch

import fundamentals as f


def history_page(workbook, cells):
    return (
        f'<a href="../hist_xls/{workbook}">Download Data</a><table><tr>'
        + "".join(f"<td class='{name}'>{txt}</td>" for name, txt in cells)
        + "</tr></table><td>Release Date: 12/2/2026</td>"
    ).encode()


def daily(symbol="RWTCd.xls"):
    return history_page(
        symbol, [("B6", "1985 Dec-30 to Jan- 3")] + [("B3", value) for value in ["", "NA", "-", "-37.63", "26.00"]]
    )


def observation(sid, period, value):
    return f._observation(f.get_series_metadata(sid), date.fromisoformat(period), value)


class FundamentalsTest(unittest.TestCase):
    def test_catalog_and_offline_seed(self):
        meta = f.seed_metadata()
        self.assertIsNotNone(datetime.fromisoformat(meta["retrieved_at"]).tzinfo)
        catalog = f.list_series()
        self.assertEqual(len(catalog), len({s["series_id"] for s in catalog}))
        with patch.object(f, "_read", side_effect=AssertionError("seed used network")):
            for spec in catalog:
                points = f.seed_series(spec["series_id"])
                public = meta["series"][spec["series_id"]]
                self.assertEqual(bool(points), spec["seeded"])
                self.assertEqual(len(points), public["count"])
                self.assertEqual(len(public["source_sha256"]), 64)
                self.assertTrue(all(r["published_at"] is None and set(r) == set(f.OBSERVATION_FIELDS) for r in points))
                self.assertEqual(sorted({p["period"] for p in points}), [p["period"] for p in points])
                if points:
                    self.assertEqual(points[0]["period"], public["start"])
                    self.assertEqual(points[-1]["period"], public["end"])

    def test_holidays_year_rollover_identity_and_negative_pricing(self):
        with patch.object(f, "_read", return_value=(daily(), None)):
            result = f.fetch_series("wti_spot")
            self.assertEqual(
                [(r["period"], r["value"]) for r in result], [("1986-01-02", -37.63), ("1986-01-03", 26.0)]
            )
            with self.assertRaisesRegex(ValueError, "different petroleum series"):
                f.fetch_series("brent_spot")
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "wti.html"
            path.write_bytes(daily())
            self.assertEqual(f.import_history("wti_spot", path), result)

    def test_weekly_values_missing_and_malformed(self):
        cells = [
            ("B6", "2026-Nov"),
            ("B5", "11/06"),
            ("B3", "414,417"),
            ("B5", "11/13"),
            ("B3", "W"),
            ("B5", "11/20"),
            ("B3", "418,906"),
            ("B5", "11/27"),
            ("B3", "422,194"),
            ("B5", ""),
            ("B3", ""),
        ]
        spec = f.get_series_metadata("commercial_crude_stocks")
        result, release = f._history(spec, history_page("WCESTUS1w.xls", cells))
        self.assertEqual(release, date(2026, 12, 2))
        self.assertEqual([r["value"] for r in result], [414417, 418906, 422194])
        self.assertTrue(all(r["published_at"] is None for r in result))
        cells[-1] = ("B3", "3")
        with self.assertRaisesRegex(ValueError, "end date"):
            f._history(spec, history_page("WCESTUS1w.xls", cells))
        cells[-1] = ("B3", "NaN")
        with self.assertRaisesRegex(ValueError, "Nonfinite"):
            f._history(spec, history_page("WCESTUS1w.xls", cells))

    def test_international_bulk_timing_units_and_missing(self):
        data = []
        for spec in f.list_series():
            if spec["source_url"] == f.INTL:
                monthly = spec["frequency"] == "monthly"
                data.append(
                    {
                        "series_id": spec["provider_series_id"],
                        "f": "M" if monthly else "A",
                        "units": "thousand barrels per day",
                        "last_updated": "2025-04-08T20:00:00Z",
                        "data": [["202402" if monthly else "2024", 98], ["202301" if monthly else "2023", "NA"]],
                    }
                )
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w") as z:
            z.writestr("INTL.txt", "\n".join(json.dumps(r) for r in data))
        result = f._intl_records(buf)
        self.assertEqual(result["world_crude_production"][0][0]["period"], "2024-02-29")
        self.assertEqual(result["world_liquids_consumption"][0][0]["period"], "2024-12-31")
        self.assertIsNone(result["world_crude_production"][0][0]["published_at"])

    def test_means_balances_cross_month_weeks_and_disallowed_upsampling(self):
        prices = [observation("wti_spot", "2025-01-27", 70), observation("wti_spot", "2025-01-31", 80)]
        week = f.rollup("wti_spot", prices, "weekly")[0]
        self.assertEqual((week["value"], week["period"], week["source_observations"]), (75, "2025-01-31", 2))
        stocks = [observation("spr_stocks", "2025-01-10", 199), observation("spr_stocks", "2025-01-31", 201)]
        self.assertEqual(f.rollup("spr_stocks", stocks, "monthly")[0]["value"], 201)
        with self.assertRaises(ValueError):
            f.rollup("spr_stocks", stocks, "daily")
        # Week ending 7 March includes 1–7 March. Week ending 4 April includes 29–31 March.
        rates = [observation("crude_production", "2025-03-07", 100), observation("crude_production", "2025-04-04", 110)]
        rates[0]["available_at"] = "2025-03-13T05:00:00Z"
        rates[1]["available_at"] = "2025-04-10T05:00:00Z"
        march, april = f.rollup("crude_production", rates, "monthly")
        self.assertEqual((march["value"], march["weight"], april["value"], april["weight"]), (103, 10, 110, 4))
        self.assertEqual(march["available_at"], "2025-04-10T05:00:00Z")
        self.assertIsNone(march["published_at"])

    def test_archive_verifies_period_and_uses_conservative_availability(self):
        release = date(2026, 11, 25)
        page = b'Data for week ending November 20, 2026 | <strong>Release Date:</strong> November 25, 2026 <a href="download/table4.csv">'
        raw = b'"STUB_1","11/20/26","11/13/26"\n"Commercial (Excluding SPR)","418.906","417.797"\n'
        with patch.object(f, "_read", side_effect=[(page, None), (raw, "Wed, 25 Nov 2026 16:27:15 GMT")]):
            points = f.fetch_archive_inventory(release)
        self.assertEqual(len(points), 1)
        self.assertEqual(points[0]["value"], 418906.0)
        self.assertEqual(points[0]["available_at"], "2026-11-26T05:00:00Z")
        self.assertTrue(points[0]["known_point_in_time"])
        self.assertIsNone(points[0]["published_at"])
        self.assertRaises(ValueError, f._archive_page, date(2026, 11, 24), page)
        with self.assertRaises(ValueError):
            f._archive_records(release, date(2026, 11, 13), "", raw, None, datetime.now(UTC))
        corrected = f._archive_records(
            release, date(2026, 11, 20), "", raw, "Tue, 1 Dec 2026 15:00:00 GMT", datetime.now(UTC)
        )
        self.assertEqual(corrected[0]["available_at"], "2026-12-01T15:00:00Z")

    def test_direct_bls_monthly_levels(self):
        q = f.get_series_metadata("oil_gas_employment")
        raw = (
            b"series_id\tyear\tperiod\tvalue\tfootnote_codes\n"
            b"CES1021100001  \t2024\tM01\t110.5\t\n"
            b"CES1021100001  \t2024\tM02\t111.5\tP\n"
            b"CES1021100001  \t2024\tM13\t120\t\n"
        )
        with patch.object(f, "_read", return_value=(raw, None)):
            points = f.fetch_series("oil_gas_employment")
        self.assertEqual(points[-1]["period"], "2024-02-29")
        self.assertEqual(points[-1]["provider"], "U.S. Bureau of Labor Statistics")
        yearly = f.rollup(q["series_id"], points, "annual")
        self.assertEqual((yearly[0]["value"], yearly[0]["weight"]), (111.0, 2))

    def test_fred_only_two_explicit_transient_requests(self):
        key = "a" * 32
        meta = {
            "seriess": [
                {
                    "id": "IPG211S",
                    "title": "Oil and gas extraction",
                    "units": "Index 2017=100",
                    "frequency": "Monthly",
                    "seasonal_adjustment": "Seasonally Adjusted",
                }
            ]
        }
        observations = {"observations": [{"date": "2020-11-01", "value": "97.6"}, {"date": "2020-10-01", "value": "."}]}

        def request(operation, args):
            self.assertEqual(args["realtime_start"], "2020-12-16")
            self.assertEqual(args["realtime_end"], "2020-12-16")
            self.assertEqual(args["api_key"], key)
            return meta if operation == "series" else observations

        with patch.object(f, "_fred_request", side_effect=request) as api:
            result = f.fred_snapshot("IPG211S", key, "2020-12-16")
        self.assertEqual(api.call_count, 2)
        self.assertEqual(
            result["rows"],
            [
                {
                    "series_id": "IPG211S",
                    "period": "2020-11-01",
                    "value": 97.6,
                    "unit": "Index 2017=100",
                    "frequency": "monthly",
                    "published_at": None,
                    "provider": f.FRED_BOARD,
                }
            ],
        )
        self.assertNotIn(key, str(result))
        self.assertEqual(result["notice"], f.FRED_NOTICE)
        self.assertEqual(len(f.fred_catalog()), 7)
        with patch.object(f, "_fred_request", side_effect=AssertionError("unexpected request")):
            for code, token, vintage in [
                ("unknown", key, None),
                ("IPG211S", "bad", None),
                ("INDPRO", key, "2999-01-01"),
            ]:
                with self.assertRaises(ValueError):
                    f.fred_snapshot(code, token, vintage)

    def test_fred_http_error_redacts_credentials(self):
        from urllib.error import HTTPError

        key = "a" * 32
        error = HTTPError(f"https://api.stlouisfed.org/fred/series?api_key={key}", 403, "denied", {}, None)
        with patch("urllib.request.build_opener") as build:
            build.return_value.open.side_effect = error
            with self.assertRaisesRegex(ValueError, "HTTP 403") as caught:
                f.fred_snapshot("INDPRO", key)
            self.assertNotIn(key, str(caught.exception))
            self.assertEqual(build.return_value.open.call_count, 1)

    def test_grouped_international_refresh_reads_one_file(self):
        source = {
            spec["series_id"]: (f.seed_series(spec["series_id"]), None)
            for spec in f.list_series()
            if spec["source_url"] == f.INTL
        }
        with patch.object(f, "_fetch_international", return_value=source) as read:
            rows = f.fetch_group("world_liquids_consumption")
        self.assertEqual(len(rows), 12)
        self.assertTrue(all(rows.values()))
        read.assert_called_once()

    def test_historical_export_aggregate_and_country_identities(self):
        world = f.get_series_metadata("world_crude_exports")
        self.assertEqual(world["provider_series_id"], "INTL.57-4-WORL-TBPD.A")
        self.assertEqual(f.seed_series("world_crude_exports")[-1]["value"], 46656.13)
        for slug, country, code, last_year in f._EXPORT_GEOGRAPHIES:
            series_id = f"{slug}_crude_exports"
            meta = f.get_series_metadata(series_id)
            rows = f.seed_series(series_id)
            self.assertEqual(meta["geography"], country)
            self.assertEqual(meta["provider_series_id"], f"INTL.57-4-{code}-TBPD.A")
            self.assertEqual(rows[-1]["period"], f"{last_year}-12-31")
            self.assertEqual(meta["frequency"], "annual")
            self.assertEqual(meta["unit"], "thousand barrels/day")
            self.assertTrue(all(r["published_at"] is None for r in rows))

    def test_archived_seeds_retain_provenance(self):
        rows = f.seed_archive_inventory()
        self.assertGreater(len(rows), 500)
        keys = {(r["series_id"], r["period"], r["available_at"]) for r in rows}
        self.assertEqual(len(keys), len(rows))
        self.assertTrue(
            all(
                r["known_point_in_time"]
                and r["available_at"][:10] >= r["release_date"] > r["period"]
                and r["source_url"].endswith("/table4.csv")
                and r["published_at"] is None
                for r in rows
            )
        )


if __name__ == "__main__":
    unittest.main()
