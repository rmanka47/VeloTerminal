# Using Velo Terminal

Velo Terminal is a desktop workstation for researching investments, following markets and testing trading ideas. A student can use it to learn how a portfolio behaves. An analyst can compare companies and prepare a report. A trader can rehearse orders with simulated money or connect a supported broker for live execution.

## Getting into the workspace

1. Build and launch the desktop application using the [build guide](GETTING_STARTED.md).
2. Complete the Python environment setup when prompted. It downloads the software used by market data, charts and analytics. If you defer it, you can return to **Settings → Python Env**.
3. Sign in with a Fincept account and set the device PIN when prompted. Fincept operates the account service used by this edition. On the plan screen, **CONTINUE WITH FREE** opens the workspace. You can leave paid services, broker credentials and cloud sync unset for the example below.

## What you can do

| Workspace | What you do there |
| --- | --- |
| Markets, Watchlist and News | Look up a symbol, follow its price and chart, and read headlines from news feeds. Check the source and timestamp before comparing prices across screens. |
| Equity Research and Screener | Find companies matching financial criteria. Examine a company’s statements, earnings, filings and peers. Use its valuation tools to see how changing a growth assumption affects a discounted cash-flow estimate. |
| Portfolio | Record transactions and follow positions, gains and losses, allocation by sector and performance over time. This gives you a view of how individual positions affect the whole portfolio. |
| Backtesting | Run strategy rules on historical prices. Compare simulated returns with a benchmark and inspect the trades and maximum drawdown, the largest decline from a previous peak. |
| Equity Trading and Crypto Trading | Use a simulated account to practise entering orders. Live execution is also available for supported, connected broker or exchange accounts. |
| Other research tools | Explore economic series, price derivatives, assemble repeatable tasks in the visual workflow editor, or export a research note from Report Builder as PDF or HTML. Optional AI chat and research tools use the model provider you select. |

## Options Flow

Open **Navigate → Trading & Portfolio → Options Flow**, or press **Ctrl+Shift+P** and search for **Options Flow**. It starts with fictional sample trades stored in the app. Try **SPY**, set **Min. premium (USD)** to **250,000**, and select a row to inspect its strike, expiration, and trade details. Premium is the total dollar value of the reported options trade. **Expires this week** uses the week of the selected session.

When you have a Quant Data API subscription and have signed the provider’s market-data agreement, select **Quant Data** under **Source**, click **API key…**, and save your key. Velo keeps it in the encrypted credential store for your local profile. Pick a ticker and a U.S. trading session, then click **Refresh** to request consolidated options trades. **Load more** retrieves the next page. For ongoing updates, turn on the optional 30-second refresh while viewing the first page.

Compare **Latest trade (ET)** with **Retrieved (UTC)**. A freshly fetched historical session can still show trades from days ago. If a request fails, the screen reports the error. You can return to **Sample data** at any time.

The Quant Data screen reads options activity. Your equity quotes and broker orders continue to use the accounts configured in **Equity Trading**. Quant Data manages subscriptions and exchange agreements. [Quant Data’s API plans](https://quantdata.us/api) · [Consolidated options flow](https://quantdata.us/api/docs/endpoints/order-flow-consolidated)

### Price & Gamma and Net Drift

In **Options Flow**, choose **Sample data** and select a chart. Try **SPY** or **SPX**. Switch to **Quant Data** when you have API access, enter the ticker and session you want, and refresh the selected view.

- **Price & Gamma** marks the underlying price on a chart of net gamma exposure at each option strike. The bar length shows dollars of exposure per 1% move in the underlying. For example, if the price marker is $598 and a large bar is at $600, that concentration is $2 above the underlying. Positive and negative bars show the sign of the reported exposure. Turn on **Specific date** to limit the chart to one expiration.
- **Net Drift** tracks two running totals for the selected session. One sums net call premium, and the other sums net put premium. If the call line rises by $100,000, the provider classified $100,000 more call premium as buyer-initiated than seller-initiated over that interval. Both lines can rise together. The chart uses five-minute buckets and shows the underlying price on a separate axis when the provider includes it.

The session date identifies the trading day. On a historical session the figures describe that day even if you refresh now. [Quant Data exposure by strike](https://quantdata.us/api/docs/endpoints/exposure-by-strike) · [Quant Data net drift](https://quantdata.us/api/docs/endpoints/net-drift)

### Option nodes on the F&O chart and chain

Open **F&O → Chain → Sample chart & chain**. Choose **SPX** to try a futures overlay. Choose **SPY** for an ETF chart. Velo draws up to five horizontal lines at the listed strikes with the largest absolute net gamma for the selected expiration. Find the same strike in the chain to read its signed net GEX in dollars per 1% move. Those lines show one snapshot across the chart. Price can move through them in either direction.

With your Quant Data key saved in Options Flow, load a U.S. option chain under the free delayed source, expand **Price chart & GEX levels** and click **Load Quant Data snapshot**. Velo requests exposure for the chain’s symbol, quoted trading session and expiration. When a chain supplies only its download time, as the current Databento chain does, Velo leaves the overlay unavailable. You can still select a session explicitly in Options Flow. Five-minute candles come from Yahoo Finance and may be delayed. The chart shows the last bar time and identifies when the exact exposure time is unavailable.

On an **SPX** or **NDX** chain, the chart instrument menu also offers **ES** or **NQ** futures, respectively. For example, if ES closed 12 points above SPX in the same five-minute bar, Velo draws the 6000 SPX node at approximately 6012 on ES. The chain keeps the original 6000 strike. The chart labels this estimate and requires matching bar times.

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
