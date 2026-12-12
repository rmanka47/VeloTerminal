"""Offline coverage of the same SEC -> versioned thesis -> memo path used by Qt."""

import copy
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from urllib.error import HTTPError

import filings
import worker


class AnnualFilingsTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name) / "research/investments.sqlite"
        self.db = worker.connect(self.path)
        self.addCleanup(self.db.close)

    def call(self, action="view", symbol="BWXT", **options):
        return worker.dispatch(self.db, dict(action=action, symbol=symbol, **options))

    def test_isolated_worker_can_find_local_modules_and_persist(self):
        # The embeddable Windows interpreter runs without site or PYTHONPATH.
        def run(request):
            proc = subprocess.run(
                [sys.executable, "-BI", worker.__file__, "--db", str(self.path)],
                input=json.dumps(request),
                encoding="utf-8",
                capture_output=True,
                check=True,
            )
            self.assertNotIn("Traceback", proc.stderr)
            return json.loads(proc.stdout)

        row = run(dict(action="view", symbol="BWXT"))
        row["plan"]["thesis"] = "Check cash conversion \u2192 capex"
        result = run(dict(action="save", symbol="BWXT", filing=row["filing"], plan=row["plan"], version=0))
        self.assertEqual(result["version"], 1)
        self.assertEqual(self.call()["plan"]["thesis"], row["plan"]["thesis"])

    def test_dated_facts_and_derived_values(self):
        view = self.call()
        r = view["report"]
        self.assertEqual(
            (r["accession"], r["filed"], r["period"]), ("0001486957-26-000007", "2026-02-23", "2025-12-31")
        )
        self.assertIn("bwxt-20251231.htm", r["document"])
        m = r["metrics"]
        self.assertEqual(m["revenue"]["value"], 3198425000)
        self.assertEqual(m["capex"]["unit"], "USD")
        self.assertEqual(m["fcf"]["basis"], "DERIVED")
        self.assertEqual(m["fcf"]["value"], 479848000 - 184557000)
        self.assertEqual(m["debt"]["value"], 2015983000)
        self.assertEqual(m["shares"]["end"], "2026-02-19")
        self.assertEqual(m["shares"]["unit"], "shares")
        self.assertAlmostEqual(m["share_change"]["value"], 100 * (91445088 / 91483708 - 1))
        self.assertIn("0001486957-25-000008", m["share_change"]["filings"])
        self.assertEqual(view["events"][0]["source"], r["document"])
        self.assertEqual(len(view["filings"]), 2)

    def test_all_starter_companies_and_missing_inputs(self):
        for symbol in filings.TICKERS:
            view = self.call(symbol=symbol)
            self.assertEqual(len(view["filings"]), 2)
            self.assertTrue(view["report"]["source"].startswith("https://data.sec.gov/"))
            self.assertIn(view["events"][0]["stage"], filings.STAGES)
            if symbol != "BWXT":
                self.assertNotIn("value", view["valuations"][1])
        self.assertEqual(self.call(symbol="SMR")["events"][0]["stage"], "Design approval")
        self.assertEqual(self.call(symbol="OKLO")["events"][0]["stage"], "Site approval / permit")
        gev = self.call(symbol="GEV")["report"]["metrics"]
        self.assertEqual((gev["cash"]["basis"], gev["cash"]["value"]), ("DERIVED", 8469000000))
        self.assertNotIn("debt", gev)
        self.assertEqual(self.call(symbol="XYZ1")["filings"], [])
        with self.assertRaises(ValueError):
            self.call("save", "XYZ1", plan=worker.default_plan(), version=0)
        with self.assertRaises(ValueError):
            self.call(symbol="SMR", filing=self.call()["filing"])

    def test_primary_document_notes_are_accession_specific(self):
        smr = self.call(symbol="SMR")
        report = smr["report"]
        self.assertEqual(report["metrics"]["debt"]["value"], 0)
        self.assertEqual(report["metrics"]["debt"]["basis"], "10-K TEXT")
        self.assertIn("318,480,601", report["filing_note"])
        self.assertNotIn("shares", report["metrics"])
        self.assertIn("shares", smr["valuations"][1]["reason"])
        self.assertIn("Class B", self.call("memo", "SMR", plan=smr["plan"])["memo"])
        self.assertIn("$265 million", self.call(symbol="GEV")["report"]["filing_note"])
        self.assertIn("assets", self.call(symbol="OKLO")["report"]["filing_note"])
        probe = dict(report, metrics={}, accession="0001822966-26-999999")
        probe.pop("filing_note")
        filings.supplement_annual_filing(probe)
        self.assertNotIn("debt", probe["metrics"])
        self.assertNotIn("filing_note", probe)

    def test_normalizer_requires_same_accession_end_unit_and_full_year(self):
        acc = "0000001234-26-000005"
        old = "0000001234-25-000005"
        sub = dict(
            cik="1234",
            name="Synthetic issuer",
            tickers=["TEST"],
            filings=dict(
                recent=dict(
                    form=["10-K", "10-K/A"],
                    accessionNumber=[acc, old],
                    reportDate=["2025-12-31", "2024-12-31"],
                    filingDate=["2026-02-10", "2025-03-02"],
                    primaryDocument=["annual.htm", "cover.htm"],
                )
            ),
        )
        tags = {}

        def put(name, unit="USD", **row):
            base = dict(val=4500, accn=acc, end="2025-12-31", filed="2026-02-10", form="10-K")
            base.update(row)
            tags.setdefault(name, dict(units={}))["units"].setdefault(unit, []).append(base)

        put("Revenues", start="2025-01-01")
        put("Revenues", start="2025-10-01", val=50)
        put("Revenues", start="2025-01-01", val=1234, accn=old)
        put("Revenues", start="2025-01-01", val=2222, unit="EUR")
        put("Revenues", start="2025-01-01", val=math.inf)
        put("NetCashProvidedByUsedInOperatingActivities", start="2025-01-01", val=450)
        put("PaymentsToAcquirePropertyPlantAndEquipment", start="2025-01-03", val=120)
        put("CashAndCashEquivalentsAtCarryingValue", end="2024-12-31")
        put(
            "CommonStockSharesOutstanding",
            "shares",
            accn=old,
            form="10-K/A",
            filed="2025-03-02",
            end="2024-12-31",
        )
        facts = {"cik": 1234, "facts": {"us-gaap": tags}}
        rows = filings.normalize("TEST", facts, sub, "2026-02-15")
        self.assertEqual(len(rows), 1)
        m = rows[0]["metrics"]
        self.assertEqual(m["revenue"]["value"], 4500)
        self.assertNotIn("fcf", m)
        self.assertNotIn("cash", m)
        put("Revenues", start="2025-01-01", val=7000)
        self.assertNotIn("revenue", filings.normalize("TEST", facts, sub, "2026-02-15")[0]["metrics"])
        with self.assertRaises(ValueError):
            filings.normalize("MISMATCH", facts, sub, "2026-02-15")

    def test_same_document_is_idempotent_and_corrections_versioned(self):
        view = self.call()
        f = view["report"]
        plan = view["plan"]
        plan["thesis"] = "This was based on the earlier version."
        self.call("save", filing=view["filing"], version=0, plan=plan)
        with self.db:
            self.assertEqual(worker.insert_filing(self.db, f), view["filing"])
            f["received"] = "2027-01-01T00:00:00+00:00"
            f["metrics"]["revenue"]["value"] += 1
            revised = worker.insert_filing(self.db, f)
        self.assertNotEqual(revised, view["filing"])
        self.assertEqual(self.call()["version"], 0)
        self.assertEqual(self.call(filing=view["filing"])["plan"]["thesis"], plan["thesis"])
        self.assertEqual(len(self.call()["filings"]), 3)

    def test_memo_and_stale_revision_conflict(self):
        p = self.call()["plan"]
        p.update(
            thesis="Test conversion",
            invalidates="Cost overrun",
            next_evidence="Next filing",
            milestones=[dict(project="Research", stage="Binding order", due="2027-03-31")],
            reference=50,
            reference_asof="2026-03-04T16:00:00-05:00",
        )
        row = self.call("save", plan=p, version=0)
        self.assertEqual(row["version"], 1)
        self.assertEqual(row["plan"]["milestones"][0]["basis"], "User tracking question")
        with self.assertRaisesRegex(ValueError, "newer revision"):
            self.call("save", plan=p, version=0)
        p["thesis"] = "Check again"
        self.assertEqual(self.call("save", plan=p, version=1)["history"][-1]["thesis"], "Test conversion")
        memo = self.call("memo", plan=p)["memo"]
        for term in (
            "2025-12-31",
            "2026-02-23",
            "Check again",
            "Cost overrun",
            "Next filing",
            "User tracking question",
            "3,198,425,000 USD",
            "SEC Companyfacts",
            "Implied revenue growth",
            "Raw equity per share",
            "Consensus estimates",
        ):
            self.assertIn(term, memo)
        self.assertNotIn(str(self.path), memo)

    def test_user_evidence_needs_date_source_and_valid_stage(self):
        p = self.call()["plan"]
        for changes in [
            dict(source="https://www.sec.gov/"),
            dict(evidence_date="2025-01-01"),
            dict(source="file:///a", evidence_date="2026-01-01"),
            dict(due="2026-13-15"),
            dict(due="2026-02-01", stage="Guaranteed"),
        ]:
            p["milestones"] = [{**dict(project="Test", stage=filings.STAGES[0]), **changes}]
            with self.assertRaises(ValueError):
                self.call("save", plan=p, version=0)
        p["milestones"] = [
            dict(
                project="Test",
                stage="Announcement",
                evidence_date="2026-01-01",
                source="https://www.sec.gov/",
            )
        ]
        self.assertEqual(self.call("save", plan=p, version=0)["version"], 1)

    def test_explicit_refresh_throttles_429_preserves_previous_filings(self):
        before = self.call()["filing"]
        with patch.object(
            worker, "refresh", side_effect=HTTPError("https://data.sec.gov/", 429, "Slow down", {}, None)
        ) as fetch:
            with self.assertRaisesRegex(ValueError, "429"):
                self.call("refresh")
            with self.assertRaisesRegex(ValueError, "cooldown"):
                self.call("refresh")
            fetch.assert_called_once()
        self.assertEqual(self.call()["filing"], before)

    def test_sec_access_needs_operator_contact_and_restricts_hosts(self):
        with patch.dict(os.environ, {}, clear=True), patch.object(filings, "fetch_json") as fetch:
            with self.assertRaises(ValueError):
                filings.refresh("BWXT", "")
            fetch.assert_not_called()
            fetch.side_effect = [
                {
                    "cik": "1486957",
                    "name": "BWXT",
                    "tickers": ["BWXT"],
                    "filings": {
                        "recent": {
                            k: []
                            for k in (
                                "form",
                                "accessionNumber",
                                "reportDate",
                                "filingDate",
                                "primaryDocument",
                            )
                        }
                    },
                },
                {"cik": 1486957},
            ]
            with patch.object(filings.time, "sleep"), self.assertRaisesRegex(ValueError, "No supported"):
                filings.refresh("BWXT", "Research research@example.org")
            self.assertTrue(all(c.args[0].startswith("https://data.sec.gov/") for c in fetch.call_args_list))

    def test_assumption_is_separate_from_a_dated_quote_and_memo_retains_basis(self):
        p = self.call()["plan"]
        p.update(reference=40, reference_basis="WHAT_IF")
        v = self.call("save", plan=p, version=0)
        self.assertLess(v["valuations"][1]["upside"], 0)
        self.assertAlmostEqual(v["valuations"][0]["upside"], -100)
        self.assertTrue(v["valuations"][2]["upside"] > 0)
        self.assertIn("HYPOTHETICAL price assumption", self.call("memo", plan=self.call()["plan"])["memo"])
        p.update(reference_asof="2026-02-25T20:15:00Z")
        with self.assertRaisesRegex(ValueError, "what-if"):
            self.call("calculate", plan=p)
        p["reference_basis"] = "SCREEN"
        with self.assertRaisesRegex(ValueError, "source"):
            self.call("calculate", plan=p)
        p["reference_source"] = "DELAYED · Example · REGULAR"
        note = self.call("memo", plan=p)["memo"]
        self.assertIn("DELAYED · Example · REGULAR", note)
        self.assertIn("2026-02-25T20:15:00Z", note)
        self.assertNotIn("HYPOTHETICAL", note)

    def test_cases_reverse_dcf_sensitivity_and_funding(self):
        v = self.call()
        p = v["plan"]
        base = v["valuations"][1]["value"]
        self.assertAlmostEqual(base, 25.02, places=2)
        p.update(reference=base, reference_asof="2026-03-03T15:01:43Z")
        p["scenarios"][1]["growth"] = 9
        cases = self.call("calculate", plan=p)["valuations"]
        self.assertAlmostEqual(cases[1]["value"], 30.36, places=2)
        self.assertAlmostEqual(cases[1]["implied_growth"], 6, places=8)
        self.assertEqual(cases[0]["upside"], -100)
        self.assertLess(cases[0]["residual"], 0)
        self.assertEqual(cases[0]["value"], 0)
        self.assertEqual(self.call()["plan"]["scenarios"][1]["growth"], 6)
        args = p["scenarios"][1]
        args.update(delay=2, burn=25, dilution=3, growth=6)
        delayed = self.call("calculate", plan=p)["valuations"][1]["value"]
        self.assertLess(delayed, base)
        args.update(raise_m=100, issue_price=5)
        funded = self.call("calculate", plan=p)["valuations"][1]["value"]
        self.assertAlmostEqual(funded, (delayed * 91.445088 + 100) / (91.445088 + 20), places=8)

    def test_unavailable_and_invalid_valuation_inputs(self):
        p = self.call(symbol="OKLO")["plan"]
        p["overrides"] = {"revenue": 0, "debt": 0}
        self.assertIn("pre-revenue", self.call("calculate", "OKLO", plan=p)["valuations"][0]["reason"])
        p["overrides"]["revenue"] = 300
        self.assertIn("value", self.call("calculate", "OKLO", plan=p)["valuations"][1])
        for key, bad in [
            ("discount", 1),
            ("growth", math.nan),
            ("delay", 1.5),
            ("capex", -1),
            ("issue_price", 0),
        ]:
            copy_p = copy.deepcopy(p)
            copy_p["scenarios"][0][key] = bad
            with self.assertRaises(ValueError):
                self.call("save", plan=copy_p, version=0)
        for stamp in ("", "2025-01-02T16:00:00", "2999-01-01T00:00:00Z"):
            with self.assertRaises(ValueError):
                self.call("save", plan=dict(p, reference=10, reference_asof=stamp), version=0)
