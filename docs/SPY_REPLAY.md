# SPY replay and data contract

Use **Investment Desk → Options replay → Run SPY fixture** with no subscription. For the importer choose **Import SPY session…** and open the [sample dataset](../fincept-qt/scripts/investment_desk/fixtures/spy_session_sample.json). It is a hand-authored example with deliberate data gaps. Both actions should produce the same saved run. The local simulator has no connection to any order venue.

## What is being compared

For each session, create half-hour decision times starting 30 minutes after the NYSE cash open. Require an exit five minutes later strictly before the close. Start with $10,000 in each arm of each chronological partition.

1. Require two point-in-time SPY observations, one at the decision and one five minutes earlier. Each must have been available by its own cutoff and be at most ten seconds old at that cutoff. Require the later price to be greater.
2. Among contracts already known, take an unadjusted 100-share SPY call with 7–30 calendar days to an exchange trading-day expiry. Rank by distance from 14 days, then distance of strike from spot, then identifier. Never choose a replacement contract because a later exit happens to exist.
3. The **baseline** follows this setup. The **flow filter** adds one condition. At least one SPY alert already available in the preceding 15 minutes must be classified `bullish_call` and have premium of $250,000 or more. The left endpoint is excluded. A qualifying alert is a vendor classification, with no assurance of trade intent. Without an alert or verified window coverage the filter records an unknown observation.
4. Buy one contract at the displayed ask plus $0.01 per share. Exit at the displayed bid less $0.01 five minutes later. Charge $0.65 per contract on each side. The separate higher-cost run uses $0.03 per share and $1.30 per side. Spread is already paid through the bid and ask. The spread-versus-midpoint field is diagnostic and is never charged twice.
5. Require positive, uncrossed, whole-cent bid and ask, at least one displayed unit on both sides and quote age of at most ten seconds. A more recent unusable quote invalidates earlier quotes. The simulator never turns a trade print into a quote. An unavailable exit leaves the entry **unresolved**, suspends subsequent entries in that partition for that arm and withholds a complete return. There is no invented exit.

The model approximates immediate execution of one displayed unit. It does not simulate queue priority, routing latency, auction conditions, price improvement, market impact, adjusted deliverables, complex orders, shorts, early exercise, assignment, expiry settlement or taxes. A broker can fill differently. No positions carry across the split.

## Import format

Use a UTF-8 JSON object up to 16 MiB, with 1–62 distinct sessions and at most 75,000 observations. See the sample for spelling, type and structure. Unknown keys, duplicate JSON keys and conflicting snapshots are rejected. Use numeric JSON values, a Boolean for `adjusted` and timestamps with seconds and an explicit offset, such as `2025-03-19T10:00:00-04:00` or `2025-03-19T14:00:00Z`. Fractional seconds may have up to nine digits. Sub-microsecond times round forward to avoid admitting future data. A conflict at the resulting precision requires a better source or consolidation before import.

| Top-level field | Meaning |
| --- | --- |
| `schema`, `symbol`, `currency`, `calendar` | `velo.spy-session/1`, `SPY`, `USD`, `NYSE_RTH` |
| `source` | Name the source, retrieval or export version and provenance. Never include a key, private URL or account number. |
| `data_class` | `SAMPLE` for any constructed example. `HISTORICAL` is the operator’s declaration of authorized market history. The importer blocks relabeling the bundled tape. It cannot verify an unrelated file’s origin. |
| `flow_definition` | Identify the alert vendor, universe, classification and deduplication methodology used at decision time. |
| `holdout_start` | Prespecified split timestamp inside the supplied history. Pick it before reviewing outcomes. |
| `contracts` | For each OCC `contract`, provide `strike`, `expiry` (YYYY-MM-DD), `right` (C or P), `multiplier`, `adjusted` and `known_at`. Terms must agree with the identifier. Include the entire contemporaneous selection universe. |
| `sessions` | Each session has a NY cash-market `date`, `spots` and `quotes`. The other arrays below are optional. |

Each observation has a `timestamp` and `available_at` except a coverage interval, which has its own start, end and availability. Availability is the first time the observation could actually have informed the decision. Supplying a download date as an event time or backdating open interest will invalidate the experiment.

| Session array | Additional fields |
| --- | --- |
| `spots` | Positive `price` for SPY |
| `quotes` | `contract`, `bid`, `ask`, `bid_size`, `ask_size`. Sides or sizes can be null to record unavailable liquidity. Quantities are contracts. |
| `prints` | `contract`, `price` and `size`. Counted as trade coverage only. |
| `analytics` | `contract`, `field` and `value`. Independently timestamp IV, delta, gamma, theta, vega, rho and open interest via `iv`, `delta`, `gamma`, `theta`, `vega`, `rho`, `open_interest`. Document units. An older open-interest observation can be dated before this session. |
| `flow` | Stable `id`, `classification` of `bullish_call` or `other`, and `premium_usd`. Scope the feed to SPY. |
| `flow_coverage` | `start`, `end`, `available_at` for each completely observed interval. Coverage must have been available by the decision. A subsequent complete-day download cannot establish contemporaneous absence. |

The calendar uses the terminal’s NYSE holiday, special-closure and standard early-close rules from 2007 onward. It adjusts for US daylight saving time, including in the embedded Windows runtime. It deliberately limits the comparison to cash-session hours. Verify unusual closures and any missing or halted sessions against [NYSE hours and calendars](https://www.nyse.com/markets/hours-calendars).

## Research controls and interpretation

The chronological split purges trades crossing the cutoff and excludes test decisions whose lookback overlaps training. The recipe is fixed with no trained parameters. The first split is locked to the same contract and event contents within the profile, independent of row order and the provider label. Changing the market history creates a different experiment. A lock cannot undo earlier exposure to the results or prevent selection bias across different datasets.

**Protocol and coverage** shows the rules, times, counts and caveats. **Executions**, **Skipped decisions** and **Unresolved positions** let you inspect individual outcomes. Double-click a row to inspect the decision. The chart tracks realized cumulative net P/L. Drawdown is the largest peak-to-trough loss on closed trades only. Trade return uses the opening cash debit including entry fees. Partition returns use $10,000. Fewer than 20 held-out sessions, fewer than ten trades in either arm, missing decision data or a synthetic source are reasons for an inconclusive result. Larger counts alone cannot establish an edge.

The sample has 24 spots, 24 quotes, one trade print, eight alerts, 11 coverage intervals and six analytics observations on March 19, 2025. Its noon New York split leaves four training and eight held-out decisions per arm. The noon decision is embargoed. The [walkthrough](INVESTMENT_DEMO.md) explains a losing example. Reserve new unseen history for testing any new idea.

## Reproducibility and QORE

Velo stores canonical input, SHA-256 data version, engine identifier, rule set and complete result in the active profile. Rerunning the same dataset, engine and rules reopens the stored result. **Export decisions…** produces a CSV for both arms. **Export engine request…** includes the full dataset and rules under `velo.replay-request/1`. Use the nested `dataset` object if reimporting that file. Share only material your license allows.

The project did not supply a callable QORE interface. The local reference comparison implements `ReplayAdapter.compare(Dataset)` in [replay.py](../fincept-qt/scripts/investment_desk/replay.py). No QORE code is forked, invoked or impersonated. To connect it later, map the versioned request to its documented API, validate the response against the `velo.replay-result/1` structure, give the adapter its own engine ID and compare every decision, rejection and cost on the frozen fixture before accepting parity.
