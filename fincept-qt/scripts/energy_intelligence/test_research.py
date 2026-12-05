"""Deterministic, invented fixtures strictly for research-engine regression tests."""

import json
import math
import unittest
from datetime import date, timedelta

try:
    from . import research
except ImportError:
    import research


def session_dates(n):
    dates = []
    d = date(2022, 1, 3)
    while len(dates) < n:
        if d.weekday() < 5:
            dates.append(d)
        d += timedelta(days=1)
    return dates


def release(d, value, known=None):
    t = known or d.isoformat() + "T15:30:00Z"
    return {
        "series_id": "test_inventory",
        "period": d.isoformat(),
        "value": value,
        "unit": "thousand barrels",
        "provider": "fixture",
        "frequency": "daily",
        "published_at": t,
        "available_at": t,
        "ingested_at": "2025-01-01T00:00:00Z",
        "evidence": "test report",
        "basis": "release archive",
    }


def bar(d, p=100):
    return {
        "symbol": "TEST",
        "date": d.isoformat(),
        "open": p,
        "high": p + 3,
        "low": p - 2,
        "close": p + 1,
    }


class ResearchTests(unittest.TestCase):
    def setUp(self):
        self.ds = session_dates(250)
        self.rows = [release(d, 120 if i % 4 == 3 else 100 + (i % 3)) for i, d in enumerate(self.ds)]
        self.bars = [bar(d, 80 + i / 5 + math.sin(i / 4)) for i, d in enumerate(self.ds)]
        self.c = {
            "asset": "TEST",
            "as_of": "2024-01-01T00:00:00Z",
            "min_history": 5,
            "window": 12,
            "threshold": 1.0,
            "horizon": 3,
            "tradable": True,
        }

    def run_case(self, obs=None, prices=None, **flags):
        c = {**self.c, **flags}
        return research.analyze(
            self.rows if obs is None else obs,
            self.bars if prices is None else prices,
            c,
        )

    def test_current_backfill_is_descriptive(self):
        rows = [
            {
                **r,
                "basis": "first observed locally",
                "ingested_at": "2023-01-01T15:00:00Z",
                "available_at": "2023-01-01T15:00:00Z",
            }
            for r in self.rows
        ]
        r = self.run_case(rows)
        self.assertEqual(r["diagnostics"]["release_decisions"], 1)
        self.assertEqual(r["latest"]["period"], self.ds[-1].isoformat())
        self.assertIsNotNone(r["latest"]["zscore"])
        self.assertEqual(r["status"], "descriptive_only")
        self.assertTrue(all(x["n"] == 0 for x in r["events"]))
        json.dumps(r, allow_nan=False)

    def test_revisions_and_future_rows_cannot_change_historical_decision(self):
        until = self.ds[50].isoformat() + "T23:59:00Z"
        base = self.run_case(self.rows[:51], as_of=until)
        revision = release(self.ds[45], 9999, self.ds[51].isoformat() + "T15:30:00Z")
        result = self.run_case([*self.rows, revision], as_of=until)
        self.assertEqual(result, base)
        after = self.run_case([*self.rows[:53], revision], as_of=self.ds[52].isoformat() + "T23:59:00Z")
        self.assertNotEqual(after["latest"]["zscore"], self.run_case(self.rows[:53])["latest"]["zscore"])

    def test_archival_next_day_and_bundled_receipt(self):
        rows = [
            {
                **r,
                "published_at": None,
                "basis": "archive · conservative next-day bound",
                "available_at": (self.ds[i] + timedelta(days=1)).isoformat() + "T00:00:00Z",
            }
            for i, r in enumerate(self.rows[:15])
        ]
        cutoff = self.ds[12].isoformat() + "T23:59:59Z"
        old = self.run_case(rows, as_of=cutoff)
        self.assertEqual(old["latest"]["period"], self.ds[11].isoformat())
        revised = [
            {
                **r,
                "value": r["value"] + 30,
                "basis": "bundled snapshot receipt",
                "available_at": "2023-06-01T00:00:00Z",
            }
            for r in rows
        ]
        self.assertEqual(old, self.run_case(rows + revised, as_of=cutoff))
        result = self.run_case(rows + revised)
        self.assertEqual(
            result["diagnostics"]["release_source_counts"]["bundled snapshot receipt"],
            1,
        )
        self.assertEqual(result["diagnostics"]["scored_releases"], 11)
        self.assertEqual(result["latest"]["value"], revised[-1]["value"])

    def test_invalid_vintage_and_mismatched_symbol(self):
        with self.assertRaisesRegex(ValueError, "backdated"):
            self.run_case([{**self.rows[0], "basis": "first observed locally"}])
        with self.assertRaisesRegex(ValueError, "evidence"):
            self.run_case([{**self.rows[0], "evidence": ""}])
        with self.assertRaisesRegex(ValueError, "different asset"):
            self.run_case(prices=[{**self.bars[0], "symbol": "OTHER"}])
        with self.assertRaisesRegex(ValueError, "Conflicting daily"):
            self.run_case(prices=[self.bars[0], bar(self.ds[0], 200)])

    def test_event_enters_after_release_and_respects_ohlc(self):
        obs = [release(d, i) for i, d in enumerate(self.ds[:5])]
        obs.append(release(self.ds[5], 100))
        prices = [bar(self.ds[5], 999), bar(self.ds[6], 100), bar(self.ds[7], 110)]
        r = self.run_case(obs, prices)
        ev = r["events"][0]
        self.assertEqual(ev["n"], 1)
        self.assertAlmostEqual(ev["mean_return_pct"], 1)
        self.assertAlmostEqual(ev["mfe_pct"], 3)
        self.assertAlmostEqual(ev["mae_pct"], -2)
        self.assertIsNone(ev["ci95_low_pct"])
        closes = [{"date": v["date"], "close": v["close"]} for v in prices]
        close_result = self.run_case(obs, closes)["events"][0]
        self.assertAlmostEqual(close_result["mean_return_pct"], 100 * (111 / 101 - 1))
        self.assertIsNone(close_result["mfe_pct"])
        gap = self.run_case(obs, [bar(self.ds[25])])
        self.assertEqual(gap["diagnostics"]["unmatched_scored_releases"], 1)

    def test_walk_forward_costs_multiplicity_and_reference_gate(self):
        high = self.run_case(fee_bps=125, slippage_bps=25)
        low = self.run_case(fee_bps=0, slippage_bps=0)
        self.assertEqual(high["backtest"]["status"], "modeled")
        self.assertLess(high["backtest"]["total_return_pct"], low["backtest"]["total_return_pct"])
        self.assertLessEqual(high["backtest"]["max_drawdown_pct"], 0)
        self.assertGreater(high["walk_forward"]["held_out_trades"], 0)
        for fold in high["walk_forward"]["folds"]:
            self.assertLess(fold["train_through"], fold["validation_from"])
            self.assertLess(fold["validation_through"], fold["test_from"])
        for row in high["events"] + high["correlations"]:
            if row["p_value"] is not None:
                self.assertGreaterEqual(row["adjusted_p"], row["p_value"])
        self.assertEqual(self.run_case(tradable=False)["backtest"]["status"], "reference_only")

    def test_tied_scores_and_sample_shortage(self):
        flat = [release(d, 42) for d in self.ds[:30]]
        result = self.run_case(flat)
        self.assertEqual(result["latest"]["percentile"], 50)
        self.assertIsNone(result["latest"]["zscore"])
        self.assertEqual(result["options_backtest"]["status"], "needs_option_quotes")

    def test_historic_seasonal_baseline(self):
        obs = []
        for yr in range(2015, 2024):
            for m in range(1, 13):
                item = release(date(yr, m, 1), yr - 2015 + m * 3)
                item["frequency"] = "monthly"
                obs.append(item)
        result = self.run_case(obs, [])
        self.assertEqual(result["latest"]["seasonal_n"], 8)
        self.assertGreater(result["latest"]["seasonal_zscore"], 0)

    def test_options_only_use_known_liquid_contracts_and_real_bid_ask(self):
        day = self.ds[101]

        def q(d, t, bid, ask, **kwargs):
            return {
                "underlying": "TEST",
                "option_symbol": "TEST-C",
                "type": "call",
                "expiration": (day + timedelta(days=30)).isoformat(),
                "strike": 100,
                "timestamp": d.isoformat() + "T" + t + "Z",
                "underlying_price": 100,
                "bid": bid,
                "ask": ask,
                "bid_size": 10,
                "ask_size": 10,
                "multiplier": 100,
                **kwargs,
            }

        base = {
            "asset": "TEST",
            "as_of": research._stamp("2024-01-01T00:00:00Z"),
            "direction": 1,
            "option_entry_time_utc": "15:00",
            "option_exit_time_utc": "20:00",
            "option_max_quote_age_minutes": 5,
            "option_target_dte": 30,
            "option_min_dte": 7,
            "option_max_dte": 60,
            "option_max_spread_pct": 15,
            "option_min_volume": 0,
            "option_min_open_interest": 0,
            "option_commission_per_contract": 0.65,
            "option_slippage_per_share": 0.01,
        }
        signals = [{"i": 101, "end": 102}]
        good = [q(day, "14:59:00", 1.9, 2), q(self.ds[102], "19:59:00", 2.5, 2.6)]
        result = research._option_backtest(good, signals, self.ds, base)
        self.assertAlmostEqual(result["executions"][0]["pnl_per_contract"], 46.70)
        # A later quote on the entry day may not substitute a better ask.
        extra = q(day, "15:01:00", 0.1, 0.11)
        self.assertEqual(research._option_backtest(good + [extra], signals, self.ds, base), result)
        missing = research._option_backtest(good[:1], signals + signals, self.ds, base)
        self.assertEqual(
            missing["unpriced"],
            {"missing_liquid_exit": 1, "after_unresolved_position": 1},
        )
        stale = research._option_backtest([q(day, "14:40:00", 1.9, 2), good[1]], signals, self.ds, base)
        self.assertEqual(stale["unpriced"]["no_fresh_liquid_entry"], 1)
        self.assertEqual(
            research._option_backtest(good, signals, self.ds, {**base, "option_min_open_interest": 1})[
                "trades"
            ],
            0,
        )
        expired = {**good[0], "expiration": day.isoformat()}
        self.assertEqual(research._option_backtest([expired], signals, self.ds, base)["trades"], 0)
        with self.assertRaisesRegex(ValueError, "conflicting contract"):
            research._option_backtest([good[0], {**good[1], "strike": 123}], signals, self.ds, base)
        with self.assertRaisesRegex(ValueError, "same underlying"):
            research._option_backtest(good, signals, self.ds, {**base, "option_underlying": "OTHER"})
        self.assertEqual(
            research._option_backtest(good, signals, self.ds, {**base, "asset": "WTI"})["status"],
            "reference_only",
        )


if __name__ == "__main__":
    unittest.main()
