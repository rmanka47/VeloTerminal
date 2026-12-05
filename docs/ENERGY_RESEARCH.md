# Energy signal research

Use **Energy Intelligence** to ask whether a change in a named physical-market series preceded a move in a specific asset. Select the series, the change to measure and the asset separately. A large US inventory buildup can be unusual even when the subsequent market response is small.

## Reading a result

- **Rolling z-score** measures the latest value in standard deviations from the mean of earlier observations. The default baseline uses 52 previous observations and requires at least 20. For a weekly inventory series, select *change* to study builds and draws instead of the inventory level.
- **Percentile and regime** compare the value with the same prior sample. Equal values receive half weight. Values at or above the 80th percentile are high, and values at or below the 20th are low.
- **Seasonal z-score** compares monthly observations to the same month in prior years. Daily and weekly series use a 15-day window on either side of the calendar anniversary. The comparison uses at most ten prior years and requires five observations across three years. Zero dispersion leaves the score unavailable.
- **Anomaly** means the rolling z-score crossed the selected threshold. A positive anomaly is a high observed value. Its direction as a trading hypothesis comes from the separately selected long or short setting. Set the tail to high, low or both.
- **Lagged correlation** compares every usable release score with a one-session return. At lag zero the return starts at the next eligible price session. A positive lag moves that return later. Negative lags describe price moves before the matched entry date. Correlation requires eight matched pairs with variation on both sides.
- **Event studies** measure signed gross returns over 1, 3, 5, 10 and 20 observed sessions. Each row reports count, mean, median, share of positive outcomes and average maximum favorable/adverse excursion. Excursions require high and low prices. Close-only histories support close-to-close returns.
- **Uncertainty** includes a 95% circular-block bootstrap interval for the mean after eight non-overlapping events. The event sign test tests the frequency of positive versus negative moves. Circular-shift tests for correlations retain the order of each sampled series. Holm adjustment accounts for the tested horizons and lags in one run. Sampling uncertainty remains when market regimes change. Explorations across more symbols and more configurations add further tests.

## Publication dates, revisions and prices

Select an as-of timestamp to replay the information available by that time. A stored value has an observation period and an availability timestamp. Later corrections update the baseline only for decisions made after their availability. An official archived report needs original timestamp evidence or a documented conservative availability bound. Newly downloaded revised history becomes usable when first recorded locally. Loading years of revised measurements today can produce a current score and a single contemporary decision. It cannot recreate years of release-time forecasts.

The engine groups records that became available together. A batch contributes at most one decision on the latest known period. A change requires adjacent reporting periods. The engine leaves a missing change blank when weeks or months are absent. All rolling statistics use only earlier periods. A rolling window counts available observations.

The engine waits for a later date before taking the next recorded session open. With closes alone it waits for the next close, then measures future closes. Date-only prices enter an as-of report after the end of their UTC date. The default maximum gap between a release and entry, or between bars in a return, is seven calendar days. A session means an observed price bar. An incomplete exchange calendar can change the measured horizon. Each price input must name or be explicitly assigned to the selected asset. Document the adjustment basis and source for imported history. WTI and Brent spot series support reference-price analysis. Equity and ETF price histories can support execution modeling when identified as tradable.

## Walk-forward tests and modeled costs

The engine needs at least 50 distinct scored entry sessions and 50 mature returns. The earliest half supplies the first training window. The next tenth supplies validation and the following tenth supplies the first held-out test. Four expanding folds advance that boundary by a tenth each time. A sample whose exit reaches the next partition is purged. Each test window ends before the next one begins.

Training ranks the configured threshold and the fixed values 1, 1.5 and 2 on mean net returns. A candidate needs three non-overlapping training trades. Validation selects among the best two, requiring two validation trades. The selected rule is frozen for that fold. A lack of eligible calibration data leaves the fold flat. One position at a time is allowed. Every new position uses the available modeled equity with one-to-one exposure.

The model charges commissions and adverse slippage independently on entry and exit notionals. Defaults are one and two basis points per side respectively. Held-out results report net total return, positive-trade percentage, expectancy, profit factor, exposure, daily marked-to-market drawdown, Sharpe and Sortino. The latter two use a zero cash rate and 252 sessions per year by default. Undefined ratios are blank. Output concerns the specified entries and exits and excludes borrowing costs, futures roll execution and margin calls. Position-specific costs and broker fills can change actual outcomes.

## Option-quote replay

Supply authorized historical quote snapshots for the same underlying and sample period as the selected daily asset. The following CSV headers are required.

```csv
underlying,option_symbol,type,expiration,strike,timestamp,underlying_price,bid,ask,bid_size,ask_size,multiplier
```

The timestamp must have a UTC offset. The expiration uses ISO date format. Type is `call` or `put`. The multiplier is the deliverable multiplier for that contract. Additional `open_interest` and `volume` columns can be used for minimum-liquidity filters. A missing value fails an enabled filter.

For a held-out long signal the replay selects one call. A short signal selects one put. At the entry decision time Velo takes the latest available quote for each eligible contract. It first chooses expiration nearest the requested target, then strike nearest the contemporaneous underlying price. The default target is 30 calendar days and the eligible range is 7–60 days. A contract must expire after the planned exit. Selection uses the entry chain before checking whether its exit exists.

Default decision clocks are 15:00 UTC for entry and 20:00 UTC for exit. Choose clocks that fall in the relevant exchange session. The default quote-age limit is five minutes, minimum displayed size is one contract and the maximum spread is 15% of midpoint. Entry pays the ask, exit receives the bid, and both sides include the configured commission and extra slippage. The default commission is $0.65 per contract per side and extra slippage is zero. These settings are modeling assumptions.

Inspect individual contracts, quote timestamps, spread, date and coverage in the source data. An unavailable exit leaves an unresolved position and stops further option entries. Reported P&L covers the closed, priced contracts. The default distribution includes no licensed historical option quotes. A current option chain cannot reconstruct a historical fill.

## Integration

`research.analyze(observations, prices, config=None, option_quotes=None)` uses Python’s standard library and returns a JSON-ready dictionary. Supply all available vintages from the local store.

| Field | Meaning |
| --- | --- |
| `latest`, `anomalies` | Current state and historical records crossing the selected threshold |
| `events`, `correlations` | One row per horizon or lag, with sample size and uncertainty |
| `walk_forward` | Fold dates, threshold selection, training/validation/test counts and held-out performance |
| `backtest`, `options_backtest` | Execution-model status, assumptions and metrics when the data supports them |
| `diagnostics`, `notes` | Available vintage count, price coverage, unmatched releases and calculation details |

Run the offline regression tests from `fincept-qt/scripts/energy_intelligence` with `python -m unittest test_research`.
