# A five-minute Velo interview

Use a fresh Velo profile and sign in before sharing your screen. Leave account balances hidden. Set **Options Flow → Source** to **Sample data** and keep **Investment Desk** in **PAPER · local test broker**. No paid data, connected brokerage, model API or network calls to an order venue are needed. Your personal profile can contain holdings, notes and a different paper history.

> “I’ll show how I separate a reported fact from my forecast, compare an options idea against a benchmark, and reconcile an order. The company filing is real. The replay observations and paper book are synthetic. They demonstrate the workflow. They cannot establish trading performance.”

## 1. Defend a company thesis

In **Equity Research → Thesis & Valuation**, select **BWXT → Research**. **Add starter watchlist** puts BWXT, GEV, OKLO and SMR in Watchlist. You can right-click an equity there and select **Company thesis and valuation**. Use the period ending December 31, 2025.

- **Filed evidence** — [BWXT’s 10-K](https://www.sec.gov/Archives/edgar/data/1486957/000148695726000007/bwxt-20251231.htm) was filed February 23, 2026. Revenue was $3.198 billion. Operating cash flow of $479.848 million less $184.557 million in capex gives $295.291 million of free cash flow, up from $254.781 million in 2024. This definition of free cash flow is a calculation.
- **Journal & milestones** — “I want to know how much of the improvement is repeatable. Kinectrics closed on May 20, 2025. I’d separate acquired growth from organic growth and revisit my thesis if investment needs outrun cash generation. Next I’d check the cash-flow statement and per-share dilution.” Save the thesis. NuScale’s design approval is a useful contrast. A signed order, funding, construction and commercial operation each need separate evidence.
- **Scenario valuation** — Move **Base → Revenue growth** from 6 to 9. With other defaults the model moves from $25.02 to $30.36 per share. Check **What-if only**, then type **40** into **My reference**. Say “$40 is a hypothetical hurdle. It implies 13.74% growth with my other assumptions. My base value is 24.10% below it. Even a strong business can fall short of the price.”
- The bear case delays operations two years, burns $25 million a year and issues $100 million of equity at $50. The raw residual is −$7.73 per share, floored at zero. The bull estimate is $88.49. These illustrate uncertainty, with no probabilities assigned. Choose **Save thesis & assumptions** and **Export memo…**.

## 2. Read a chain and test an idea

In **Options Flow → Market Data**, choose **Sample data**, **SPY**, **Current option chain**, then **Load sample**. Point to `SPY270115C00600000`, the January 15, 2027 $600 call. The bid is $1.90 and the ask $2.00. The spread costs $10 per 100-share contract if you immediately cross both sides, before fees. IV describes implied volatility. A long call can lose the entire premium. The paper book here and the earlier-dated replay use different contracts.

Open **Navigate → Trading & Portfolio → Investment Desk → Options replay** and select **Run SPY fixture**. Compare **Training** with **Held-out test**. The March 19, 2025 session is synthetic.

> “Every 30 minutes, if SPY has risen over five minutes, the baseline buys one standard near-the-money call closest to 14 days out and exits five minutes later. The second version also requires a qualifying bullish-call alert of at least $250,000 in the last 15 minutes. I hold contract selection, quotes, timing and costs fixed.”

| Held-out backtest | Trades | Net P/L | Return on $10,000 | Closed-trade drawdown | Higher costs |
| --- | ---: | ---: | ---: | ---: | ---: |
| Baseline | 4 | +$11.80 | +0.118% | $24.30 | −$9.40 |
| With flow filter | 2 | −$19.60 | −0.196% | $24.30 | −$30.20 |

Choose **16:30 UTC** (12:30 New York) in **Comparison**. Both arms enter at $1.18, the $1.17 ask plus a cent, and exit at $0.95, the $0.96 bid less a cent. The $23 loss plus $1.30 commissions gives **−$24.30**. The spread is already in those fills. Show **Skipped decisions**, **Higher costs** and **Protocol and coverage**. **Export decisions…** keeps both arms, skips and losses.

> “The filter did $31.40 worse here. Higher costs erased even the baseline’s gain. One synthetic session with coverage gaps cannot tell me whether flow predicts returns. I would freeze the rules, obtain licensed quotes and test on fresh sessions that I have never reviewed.”

## 3. Preview an order and account for it

1. In the **sample** SPY chain select the $600 call and **Open paper ticket**. Alternatively open **Order and risk** and type `SPY270115C00600000`. Verify **PAPER**. **Reconcile account**, then **Refresh quote**. Set **BUY**, **2**, limit **$2.00** and **Preview limit order**.
2. Show **Payoff review**. Two contracts × 100 × $2.00 plus $1.30 modeled fees gives $401.30 of opening risk against a $405 plan. Expiration break-even is $602.0065 before exit or exercise costs. A limit caps the price paid. It does not guarantee a fill.
3. **Confirm and submit…** once in PAPER. Select the order and click **Advance paper market** once for a partial fill and again for the second unit. **Reconcile account**. One order and two separate executions should remain. In **Positions and Greeks** the $1.90 sample bid marks the position at $380. The unrealized loss is **$21.30**. The $401.30 cash debit is different from the loss.
4. Explain that delta is about 100 share equivalents. Gamma changes that exposure as SPY moves. Theta estimates one day’s decay and vega estimates sensitivity to a one-percentage-point IV change. These are local sensitivities, with other inputs held fixed.
5. **Review selected order**. Enter the reason, invalidation, planned risk of $405, assessed opening risk of $401.30 and what the partial fills taught you. **Save review**. Back in PAPER, refresh the quote and submit a new one-contract $1.80 limit. Select that working order and choose **Paper rejection**. Verify **REJECTED** and no extra fills.
6. **Trade journal → Export trade log…** saves the selected environment’s complete ledger. Notes are opt-in. Use a fresh file name. Share only a reviewed demo export. Never open live accounts or API settings during a presentation.

**Repeat safely.** Reopening the same backtest reuses the saved run. A newly confirmed paper ticket creates a new order. Show existing fills or use another empty demo profile to reproduce the original quantities. [Operating guide](INVESTMENT_DESK.md) · [Replay method](SPY_REPLAY.md)
