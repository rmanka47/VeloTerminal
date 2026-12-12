# Using Velo Terminal

Velo Terminal is a desktop workstation for researching investments, following markets and testing trading ideas. A student can use it to learn how a portfolio behaves. An analyst can compare companies and prepare a report. A trader can rehearse orders with simulated money or connect a supported broker for live execution.

## Getting into the workspace

1. Build and launch the desktop application using the [build guide](GETTING_STARTED.md).
2. Complete the Python environment setup when prompted. It downloads the software used by market data, charts and analytics. If you defer it, you can return to **Settings → Python Env**.
3. Sign in with a Fincept account and set the device PIN when prompted. Fincept operates the account service used by this edition. On the plan screen, **CONTINUE WITH FREE** opens the workspace. You can leave paid services, broker credentials and cloud sync unset for the example below.

## Dashboard latency

**API LAT** beside **MEM** shows how long the latest successful Fincept health check took. A red **725 ms** beside green **READY** means the service answered successfully in 0.725 seconds. The status says nothing about quote freshness, broker connectivity or order execution. Check the timestamp and provider on the quote and use broker acknowledgments and fills to review execution.

Hover over **API LAT** or the Fincept row in **Connection Health** to see the endpoint, local check time and a breakdown when available.

| Reading | What it measures |
| --- | --- |
| Start to send | Time from starting the check through sending the request, including any new connection and encryption setup. |
| Waiting for headers | The network trip and the time the service needs to respond. Velo cannot separate those two from the client alone. |
| Receiving response | Time from receipt of the headers until the response finishes. |
| Additional wait for Velo’s UI | Time after the response finished until the app thread handled it. This is shown separately from API LAT. |

The number is the full duration of one request. Green is under 100 ms, amber is 100–299 ms and red starts at 300 ms. **---** means the first check is pending. **ERR** means the check failed. Hover to see the failure and elapsed time. Velo omits the phase breakdown if a redirect, retry or missing timing signal makes it unreliable.

While a dashboard subscriber is visible, Velo normally checks `https://api.fincept.in/health` every two minutes. It keeps the connection available for three minutes between checks when the network permits, and fetches a new response on each check. A failure normally retries after 30 seconds. Server instructions may extend those intervals up to one hour. Refreshing during the minimum wait retains the original reading and check time. Each request has a five-second deadline.

## What you can do

| Workspace | What you do there |
| --- | --- |
| Markets, Watchlist and News | Look up a symbol, follow its price and chart, and read headlines from news feeds. Check the source and timestamp before comparing prices across screens. |
| Equity Research and Screener | Find companies matching financial criteria. Examine a company’s statements, earnings, filings and peers. Use its valuation tools to see how changing a growth assumption affects a discounted cash-flow estimate. |
| Portfolio | Record transactions and follow positions, gains and losses, allocation by sector and performance over time. This gives you a view of how individual positions affect the whole portfolio. |
| Backtesting | Run strategy rules on historical prices. Compare simulated returns with a benchmark and inspect the trades and maximum drawdown, the largest decline from a previous peak. |
| Investment Desk | Compare two SPY replays, preview a limit order, reconcile fills and write a post-trade review. The default local test account operates on a fixed sample book. |
| Equity Trading and Crypto Trading | Keep existing paper workflows, inspect broker accounts, or request cancellations. New live stock and option submissions are restricted to the reviewed Investment Desk route. Exchange workflows remain separate. |
| Other research tools | Explore economic series, price derivatives, assemble repeatable tasks in the visual workflow editor, or export a research note from Report Builder as PDF or HTML. Optional AI chat and research tools use the model provider you select. |

## Investment research and trading

Start in **Equity Research → Thesis & Valuation** or right-click an equity in Watchlist or Screener. Read the [short interview script](INVESTMENT_DEMO.md), [account and operating guide](INVESTMENT_DESK.md) and [SPY import contract](SPY_REPLAY.md). The new stock and option desk starts in PAPER. Its local training orders have their own ledger. The existing paper account and Portfolio keep their original histories.

**Important for earlier versions** — The equity Kill Switch requests cancellation of working live orders, including protective orders. It does not flatten positions. Review remaining exposure with the broker. **Stop new orders** on Investment Desk blocks new submissions and replacements for the selected account while preserving cancellation access.

## Energy Intelligence

Open **Navigate → Markets & Data → Energy Intelligence**. Choose **Oil Supply and Demand** to inspect a dated inventory release, or **Global Tanker Tracker** for a regional archive. **Historical Research** tests a selected time series against subsequent market prices. Sources and coverage appear in **Energy Overview**. [Energy Intelligence user and maintenance guide](ENERGY_INTELLIGENCE.md)

## Options Flow

Open **Navigate → Trading & Portfolio → Options Flow**, or press **Ctrl+Shift+P** and search for **Unusual Whales**. Velo opens with fictional sample data. Start with SPY. Use the ticker, session and expiration controls available on the current tab.

| View | How to use it |
| --- | --- |
| **Flow Alerts** | Select an alert to see which rule it triggered, its contract, the number of trades and the premium. One alert can group several executions. Filter by ticker, minimum premium, sweeps or contracts expiring that week. Details flag sweep, floor, multi-leg and all-opening activity when the provider reports it. |
| **Price & Gamma** | Compare the reference price with open-interest-based gamma exposure at each strike. Choose all expirations or one expiration. Exposure is expressed in dollars per 1% underlying move. The reference is the price used in the calculation. For an index it may be estimated from the at-the-money strike. |
| **Net Premium** | Compare cumulative net call premium with cumulative net put premium for one trading session. A line rising by $100,000 means $100,000 more premium traded at the ask than at the bid during that interval. Each series uses one-minute buckets across expirations. The separate price axis appears when the feed supplies the underlying candle close. |
| **Indicator Charts** | Choose **SPY**, an intraday interval and **+ Add indicator**. Add a moving average to price, then RSI beneath it. Try Market Tide to compare SPY with market-wide options premium, or GEX levels to locate the call wall, put wall and gamma flip for the session. Use **Load chart** after choosing the provider source when you want fresh data. |
| **Data Explorer** | Find a dataset by category or search, set its supported parameters and fetch it. Select a row to inspect its individual fields. **Ask about row…** opens an unsent AI Chat draft for public results. The 12 options and futures quick picks include Market Tide, gamma walls and flips, open-interest changes, volatility, dark pools and CME candles. Use search for the full catalog. |
| **Live Stream** | Pick a channel and, where required, enter a ticker or dated futures symbol. Click **Connect** to join that channel. Clicking **Disconnect** or leaving the view ends the subscription. The screen keeps a bounded recent list and reports skipped events during heavy bursts. |
| **Account Tools** | Review the planned provider-side change and confirm it to create an alert or manage a stock or option watchlist. Your saved alerts, watchlists and Trading Journal data can be read under **Data Explorer → My account**. |

When you have an **Unusual Whales API token**, choose **Unusual Whales** under **Source**, open **API key…** and save the token. Velo stores it encrypted in the local profile, using a separate entry from older Quant Data credentials. Select a view and explicitly request data. Check both the trading session and the time shown. An API refresh can return historical or delayed data. Your provider entitlements determine which datasets, history and streams you can use. [Provider API and plans](https://unusualwhales.com/public-api) · [Full Velo dataset and stream inventory](UNUSUAL_WHALES.md)

### Option nodes on the F&O chart and chain

Open **F&O → Chain → Sample chart & chain**. Choose **SPX** for an ES example, **NDX** for NQ, or **SPY** / **QQQ** for the original ETF strikes. The chart and chain show up to five listed strikes with the largest absolute net gamma exposure for that expiration. The sign is retained. One exposure snapshot is displayed across the chart.

Use **Add indicator…** beside the F&O price chart to calculate a study from the displayed five-minute candles. A moving average follows the contract price. RSI, stochastic and MACD appear beneath it. A longer period needs more candles before it can show a value.

With your token saved, select a dated U.S. option chain under the free delayed source, expand **Price chart & GEX levels** and click **Load Unusual Whales GEX**. Velo matches the underlying, verified trading session and expiration. A chain that reports only its retrieval date cannot be joined to exposure. Each strike may have a different latest recalculation time.

For CME prices, choose **ES dated contracts · Unusual Whales** on SPX, or the corresponding **NQ** choice on NDX. Click **Find CME contracts**, choose a contract and click **Load 5m candles**. This path uses the selected futures contract’s candles and requires the relevant provider entitlement. The continuous-futures choice uses Yahoo Finance and may be delayed. The cash-index reference uses Yahoo Finance. Velo requires a matching pair of closed five-minute bars to estimate an index strike’s futures level. For example, when ES trades 8.25 points above SPX, Velo plots the 6,000 SPX strike at 6,008.25 on ES. The chain keeps the original 6,000 strike. Prices and gamma levels are research data. Order routing remains with your connected broker.

## Try a paper trade without spending money

Suppose you want to see how a small price change affects one share. This exercise uses the built-in paper account, virtual cash and a public quote.

1. Open **Equity Research**, search for **AAPL** and select Apple Inc. Check the currency and quote time. In **Financials**, select **ANNUAL** and look at the most recent available revenue and compare it with the preceding year. Add the ticker to a watchlist if you want to return to it.
2. Open **Equity Trading** and select the built-in paper account. Its ticket identifies the prices as delayed public data and the fills as simulated. Search for **AAPL** and wait for a usable quote. If the public feed is unavailable, retry later.
3. Enter a simulated buy order for one share. Inspect the order status. If it fills, check the fill price, remaining virtual cash and resulting position. The next price update can change the displayed gain or loss while the simulated share count stays the same.

The built-in account never sends an order to a broker. A live order entered through a separately connected brokerage or exchange account can commit actual funds and incur trading fees.

## What stays on the computer and what uses a service

The desktop interface, local databases, paper-trade ledger and Python calculations run on your computer. Cloud sync is off by default. Enabling it can send supported records, including watchlists and portfolios, to Fincept’s service.

Sign-in, fresh prices, filings, news and economic series use network services. Some macroeconomic data and QuantLib calculations also use the Fincept API and depend on that service being available. Sources include Yahoo Finance, public agencies, news feeds and any brokers or data providers you configure. Coverage, quote delays, API limits, fees and rights to share data depend on each source. Exchange data subscriptions are purchased separately.

AI requests go to the selected model provider. A local Ollama installation can run compatible models on your hardware. A hosted model can use Fincept credits or bill your provider API account. Brokerage charges, paid data, hosted AI and premium account plans are separate from the desktop source.

## Contact details for public data feeds

For SEC filings, set `EDGAR_IDENTITY` in the environment used to launch Velo. Supply your name or organization followed by an email address where the SEC can reach you. Alternatively, set `VELO_DATA_CONTACT` to a contact email. Velo can use that address to identify its SEC requests and include it in requests to public feeds such as OpenStreetMap, Wikimedia and the Bureau of Labor Statistics catalogue.

Crossref also accepts `CROSSREF_EMAIL` if you prefer to use a separate address for its requests. These addresses are sent to the corresponding data providers. No subscription or payment is involved.

## Source references

- [First-run setup](../fincept-qt/src/screens/setup/SetupScreen.cpp) · [Sign-in and PIN](../fincept-qt/src/app/WindowFrame_Auth.cpp) · [Plan selection](../fincept-qt/src/screens/auth/PricingScreen.cpp)
- [Equity research](../fincept-qt/src/screens/equity_research/EquityResearchScreen.cpp) · [Portfolio analytics](../fincept-qt/src/services/portfolio/PortfolioAnalyticsService.cpp) · [Backtest measures](../fincept-qt/src/screens/backtesting/BtOverviewView.cpp) · [Report formats](../fincept-qt/src/screens/report_builder/ReportExportJob.cpp)
- [Built-in paper account](../fincept-qt/src/trading/BrokerAccount.h) · [Trading screen](../fincept-qt/src/screens/equity_trading/EquityTradingScreen.cpp) · [Order routing](../fincept-qt/src/trading/UnifiedTrading.cpp)
- [Service endpoints](../fincept-qt/src/core/config/AppConfig.cpp) · [QuantLib requests](../fincept-qt/src/services/quantlib/QuantLibClient.cpp) · [Market quotes](../fincept-qt/src/services/markets/MarketDataService.cpp) · [News feeds](../fincept-qt/src/services/news/NewsService_Feeds.cpp) · [Cloud sync defaults](../fincept-qt/src/storage/sync/CloudSyncSettings.cpp) · [AI providers](../fincept-qt/src/services/llm/ProviderCatalog.cpp)
