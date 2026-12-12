# Unusual Whales in Velo Terminal

In 5.1.0, use **Options Flow → Market Data → Test connections** to check a saved token for flow alerts, current option quotes and gamma by strike. The checks use up to three read-only requests. **PASS** means the response contained usable rows for that request. Check quote age separately. A sample, missing entitlement or unknown quote time cannot authorize an order. See [data access and account setup](INVESTMENT_DESK.md#unusual-whales) for the procedure. The catalog below is a reference. Account entitlements control access.

Open **Options Flow** for alerts, gamma, net premium, Indicator Charts, Data Explorer, Live Stream and Account Tools. Open **F&O → Chain** to compare index option strikes with a futures chart. Choose **Sample data** to try the terminal before subscribing. [Setup and navigation](USING_VELO.md#options-flow)

## A first session for an options and futures trader

1. **Find options activity.** In Flow Alerts, choose SPY or QQQ, select a trading session and filter by premium. Turn on **Sweeps only** to narrow the feed. Inspect the alert rule, number of trades, bid-side and ask-side premiums, and any floor, multi-leg or all-opening flags. For individual executions, turn to the option trades dataset, the live options tape or the historical tape archive.
2. **Compare flow and positioning.** In Net Premium, compare cumulative net call and put premium against the available underlying price. In Price & Gamma, look for concentrations around the reference price. The dedicated chart uses signed open-interest-based gamma exposure. Data Explorer also offers volume-based exposure fields, the provider’s GEX Levels (including walls and gamma flips), and other Greeks when available.
3. **Follow the futures contract you trade.** For ES open a dated SPX option chain. For NQ use NDX. Choose the Unusual Whales dated-contract source, find the contract and load its five-minute candles. The overlay uses matched, closed cash-index and futures bars to estimate where index-option strikes land on the selected future. A separate choice shows a Yahoo continuous future. Data Explorer can look up other supported CME products, including their statistics, trades and display factors.
4. **Check the context.** Search for an earnings date, implied volatility, a shift in open interest, a dark-pool print or Market Tide. Select a public result and use **Ask about row…** to prepare an editable draft in Velo AI Chat. The draft includes up to 24 documented fields. Sending it uses the model provider you chose. Private account results are excluded.
5. **Track a signal.** Live Stream supports one user-selected channel at a time. Ticker-scoped feeds are easier to follow during the session. Account Tools can manage your Unusual Whales watchlists or create a custom alert when you explicitly confirm an account edit.

## Add studies to a chart

In **Options Flow → Indicator Charts**, start with SPY, pick an intraday interval and choose **+ Add indicator**. Search for **Bollinger Bands** to draw a band around price, **RSI** to add a momentum pane, or **Cumulative net options premium** to compare SPY call and put premium. **Market Tide** shows activity across the US options market. GEX call walls, put walls and flip levels describe a session snapshot. The chart labels the scope so you can tell which numbers belong to your ticker. From **Equity Trading**, choose **Whale indicators…** on a US stock or ETF chart to open its symbol in this workspace.

Unusual Whales lists 53 stock technical indicators on its **$150/month API Basic** plan. Velo exposes the published functions, including studies with multiple outputs such as MACD and Bollinger Bands. An indicator’s period is measured in bars of the selected interval. Velo can also chart GEX levels, underlying net options premium, Market Tide, ETF Holdings Tide, 0DTE and weekly market premium, directional delta and vega flows, and NOPE (Net Options Pricing Effect). Intraday options activity needs an intraday chart. Start in sample mode, then switch to Unusual Whales and request data explicitly with your entitled token. [API Basic coverage](https://unusualwhales.com/api_lander#api-basic) · [Stock technical indicator documentation](https://api.unusualwhales.com/docs/api/stock/technical-indicator)

In **F&O → Chain**, use the chart’s **Add indicator…** control to apply SMA, EMA, WMA, HMA, Bollinger Bands, RSI, stochastic or MACD to the contract or ETF candles on screen. The calculation runs locally. Unusual Whales CME candles require separate access. [CME futures API](https://api.unusualwhales.com/docs)

## Access and data provenance

Velo ships an offline sample and a connector. Data availability, contractual rights, market latency, history and rate limits are set by Unusual Whales for the token you supply. The provider identifies CME access as Advanced or the futures add-on. WebSocket access generally requires Advanced or higher, with entitlement specific to each channel. Certain Cboe index prices and Periscope market-maker data require additional rights. Closing a research screen ends its stream. Saving a token does not start a purchase or place orders. [API plans and access](https://unusualwhales.com/public-api) · [WebSocket documentation](https://api.unusualwhales.com/docs/websocket)

The futures chart uses the selected contract’s named price source. Its index reference is from Yahoo Finance and may be delayed. Gamma levels are a snapshot, and reference times can differ by strike. A futures projection needs matching closed bars. Watchlist and alert edits affect your provider account only after confirmation. Execution uses Velo’s separate broker connection.

## Data Explorer inventory

The build includes **249 current read endpoints in 33 categories**, covering 248 JSON datasets and a date-specific full-tape ZIP. Each dataset below links to its provider documentation. The 12 options and futures quick picks have fixed fictional examples. Choose filters in the app, request the next page where pagination is supported, or save an entitled full-tape archive to disk. Results depend on what your account can access. The 12 personal reads appear under **My account**. [Unusual Whales OpenAPI specification](https://api.unusualwhales.com/api/openapi)

### Option trades

- **Option Trades** · `/api/option-trades` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionTradeController.index)
- **Exchange & Trade Code Breakdown** · `/api/option-trades/exchange-breakdown/{date}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionTradeController.exchange_breakdown)
- **Flow Alerts** · `/api/option-trades/flow-alerts` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionTradeController.flow_alerts)
- **Flow Alert by ID** · `/api/option-trades/flow-alerts/{id}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionTradeController.flow_alert)
- **Full Tape** · `/api/option-trades/full-tape/{date}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionTradeController.full_tape)
- **Multi-Leg Option Trades** · `/api/option-trades/multi-leg` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.MultiLegController.index)
- **Multi-Leg Trade Legs** · `/api/option-trades/multi-leg/{id}/legs` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.MultiLegController.legs)
- **Optionable Tickers** · `/api/option-trades/optionable-tickers` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionTradeController.optionable_tickers)

### Option contracts

- **Flow Data** · `/api/option-contract/{id}/flow` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionContractController.flow)
- **Historic Data** · `/api/option-contract/{id}/historic` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionContractController.history)
- **Intraday Data** · `/api/option-contract/{id}/intraday` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionContractController.intraday)
- **Volume Profile** · `/api/option-contract/{id}/volume-profile` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionContractController.volume_profile)
- **Option Structure Price** · `/api/option-structures/price` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionStructureController.price)
- **Expiry Breakdown** · `/api/stock/{ticker}/expiry-breakdown` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionContractController.expiry_breakdown)
- **Option contracts** · `/api/stock/{ticker}/option-contracts` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionContractController.option_contracts)
- **Option Trade-Stance Ranking** · `/api/stock/{ticker}/option-stance` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionContractController.option_stance)
- **Ticker Option Structure Price** · `/api/stock/{ticker}/option-structures/{structure}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.OptionStructureController.ticker_structure)

### Stock & options

- **Ticker Exchange Mapping** · `/api/stock-directory/ticker-exchanges` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.StockDirectoryController.ticker_exchanges)
- **Companies in Sector** · `/api/stock/{sector}/tickers` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.companies_in_sector)
- **ATM Chains** · `/api/stock/{ticker}/atm-chains` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.atm_chains)
- **Balance Sheets** · `/api/stock/{ticker}/balance-sheets` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.AvFundamentalController.balance_sheets)
- **Cash Flow Statements** · `/api/stock/{ticker}/cash-flows` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.AvFundamentalController.cash_flows)
- **Earnings History** · `/api/stock/{ticker}/earnings` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.AvFundamentalController.earnings)
- **Full Financials** · `/api/stock/{ticker}/financials` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.AvFundamentalController.financials)
- **Flow Alerts** · `/api/stock/{ticker}/flow-alerts` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.flow_alerts)
- **Flow per expiry** · `/api/stock/{ticker}/flow-per-expiry` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.flow_per_expiry)
- **Flow per strike** · `/api/stock/{ticker}/flow-per-strike` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.flow_per_strike)
- **Flow per strike intraday** · `/api/stock/{ticker}/flow-per-strike-intraday` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.flow_per_strike_intraday)
- **Recent flows** · `/api/stock/{ticker}/flow-recent` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.flow_recent)
- **Fundamental Breakdown** · `/api/stock/{ticker}/fundamental-breakdown` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.FundamentalController.show)
- **Greeks** · `/api/stock/{ticker}/greeks` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.greeks)
- **Historical Risk Reversal Skew** · `/api/stock/{ticker}/historical-risk-reversal-skew` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.historical_risk_reversal_skew)
- **Income Statements** · `/api/stock/{ticker}/income-statements` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.AvFundamentalController.income_statements)
- **Information** · `/api/stock/{ticker}/info` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.info)
- **Insider buy & sells** · `/api/stock/{ticker}/insider-buy-sells` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.insider_buy_sell)
- **Interpolated IV** · `/api/stock/{ticker}/interpolated-iv` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.interpolated_iv)
- **IV Rank** · `/api/stock/{ticker}/iv-rank` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.iv_rank)
- **Max Pain** · `/api/stock/{ticker}/max-pain` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.max_pain)
- **Call/Put Net/Vol Ticks** · `/api/stock/{ticker}/net-prem-ticks` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.net_prem_ticks)
- **Nope** · `/api/stock/{ticker}/nope` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.nope)
- **OHLC** · `/api/stock/{ticker}/ohlc/{candle_size}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.ohlc)
- **OI Change** · `/api/stock/{ticker}/oi-change` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.oi_change)
- **OI per Expiry** · `/api/stock/{ticker}/oi-per-expiry` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.oi_per_expiry)
- **OI per Strike** · `/api/stock/{ticker}/oi-per-strike` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.oi_per_strike)
- **Option Chains** · `/api/stock/{ticker}/option-chains` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.option_chains)
- **Option Price Levels** · `/api/stock/{ticker}/option/stock-price-levels` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.option_price_level)
- **Volume & OI per Expiry** · `/api/stock/{ticker}/option/volume-oi-expiry` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.vol_oi_per_expiry)
- **Options Volume** · `/api/stock/{ticker}/options-volume` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.options_volume)
- **Ownership** · `/api/stock/{ticker}/ownership` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.ownership)
- **Stock Quote** · `/api/stock/{ticker}/quote` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.StockQuoteController.show)
- **Stock State** · `/api/stock/{ticker}/stock-state` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.last_stock_state)
- **Off/Lit Price Levels** · `/api/stock/{ticker}/stock-volume-price-levels` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.stock_volume_price_level)
- **Technical Indicator** · `/api/stock/{ticker}/technical-indicator/{function}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.AvFundamentalController.technical_indicator)
- **Volume Unusualness** · `/api/stock/{ticker}/unusualness` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.unusualness)
- **Realized Volatility** · `/api/stock/{ticker}/volatility/realized` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.realized_volatility)
- **Volatility Statistics** · `/api/stock/{ticker}/volatility/stats` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.volatility_stats)
- **Implied Volatility Term Structure** · `/api/stock/{ticker}/volatility/term-structure` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.implied_volatility_term_structure)

### Greeks & exposure

- **Greek flow** · `/api/group-flow/{flow_group}/greek-flow` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.GroupFlowController.greek_flow)
- **Greek flow by expiry** · `/api/group-flow/{flow_group}/greek-flow/{expiry}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.GroupFlowController.greek_flow_expiry)
- **GEX Levels** · `/api/stock/{ticker}/gex-levels` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.gex_levels)
- **Greek Exposure** · `/api/stock/{ticker}/greek-exposure` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.greek_exposure)
- **Greek Exposure By Expiry** · `/api/stock/{ticker}/greek-exposure/expiry` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.greek_exposure_by_expiry)
- **Greek Exposure By Strike** · `/api/stock/{ticker}/greek-exposure/strike` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.greek_exposure_by_strike)
- **Greek Exposure By Strike And Expiry** · `/api/stock/{ticker}/greek-exposure/strike-expiry` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.greek_exposure_by_strike_expiry)
- **Greek flow** · `/api/stock/{ticker}/greek-flow` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.greek_flow)
- **Greek flow by expiry** · `/api/stock/{ticker}/greek-flow/{expiry}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.greek_flow_expiry)
- **GEX exposures per 1min** · `/api/stock/{ticker}/spot-exposures` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.spot_exposures_one_minute)
- **GEX exposures by strike & expiry** · `/api/stock/{ticker}/spot-exposures/expiry-strike` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.spot_exposures_by_strike_expiry_v2)
- **GEX exposures by strike** · `/api/stock/{ticker}/spot-exposures/strike` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.TickerController.spot_exposures_by_strike)

### Options pulse

- **Options Pulse by Sector/Industry** · `/api/options-pulse/sectors` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.NasdaqPulseController.sectors)
- **Options Pulse Scanner** · `/api/options-pulse/top` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.NasdaqPulseController.top)
- **Market-wide Options Pulse** · `/api/options-pulse/total` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.NasdaqPulseController.total)
- **Options Pulse for a ticker** · `/api/stock/{ticker}/options-pulse` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.NasdaqPulseController.ticker)

### Volatility

- **Interpolated IV Distribution** · `/api/stock/{ticker}/interpolated-iv/distribution` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.VolatilityController.interpolated_iv_distribution)
- **Volatility Anomaly Score** · `/api/stock/{ticker}/volatility/anomaly` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.VolatilityController.anomaly)
- **Volatility Character** · `/api/stock/{ticker}/volatility/character` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.VolatilityController.character)
- **Volatility Context** · `/api/stock/{ticker}/volatility/context` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.VolatilityController.context)
- **Options Positioning Sentiment** · `/api/stock/{ticker}/volatility/option-sentiment` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.VolatilityController.option_sentiment)
- **Realized Volatility Windows** · `/api/stock/{ticker}/volatility/realized/windows` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.VolatilityController.realized_volatility_windows)
- **Implied Volatility Term Structure Distribution** · `/api/stock/{ticker}/volatility/term-structure/distribution` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.VolatilityController.term_structure_distribution)
- **Variance Risk Premium** · `/api/stock/{ticker}/volatility/variance-risk-premium` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.VolatilityController.variance_risk_premium)
- **Variance Risk Premium Windows** · `/api/stock/{ticker}/volatility/variance-risk-premium/windows` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.VolatilityController.variance_risk_premium_windows)
- **Top Volatility Anomalies** · `/api/volatility/anomaly/top` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.VolatilityController.anomaly_top)
- **Top Volatility Character** · `/api/volatility/character/top` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.VolatilityController.character_top)
- **Top Options Positioning Sentiment** · `/api/volatility/option-sentiment/top` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.VolatilityController.option_sentiment_top)
- **VIX Term Structure** · `/api/volatility/vix-term-structure` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.VolatilityController.vix_term_structure)

### FLEX options

- **FLEX option contracts** · `/api/flex-options` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.FlexOptionsController.contracts)
- **FLEX option contract history** · `/api/flex-options/chain/{chain}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.FlexOptionsController.chain)
- **FLEX market overview** · `/api/flex-options/market` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.FlexOptionsController.market)
- **FLEX ticker history** · `/api/flex-options/{ticker}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.FlexOptionsController.ticker)

### CME futures

- **Futures Contracts** · `/api/futures/contracts` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.FuturesController.contracts)
- **Futures Display Factors** · `/api/futures/display_factors` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.FuturesController.display_factors)
- **Futures Display Factor** · `/api/futures/display_factors/{security_id}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.FuturesController.display_factor)
- **Futures Display Factor History** · `/api/futures/display_factors/{security_id}/history` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.FuturesController.display_factor_history)
- **Futures Flow** · `/api/futures/flow` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.FuturesController.flow)
- **Futures Candles (OHLCV)** · `/api/futures/{contract}/candles` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.FuturesController.candles)
- **Futures Session Stats** · `/api/futures/{contract}/stats` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.FuturesController.stats)
- **Futures Trades (Time & Sales)** · `/api/futures/{contract}/trades` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.FuturesController.trades)

### Market

- **Correlations** · `/api/market/correlations` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.MarketController.correlations)
- **Daily Market Report** · `/api/market/daily-report` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.MarketReportController.daily_report)
- **Economic calendar** · `/api/market/economic-calendar` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.MarketController.events)
- **FDA Calendar** · `/api/market/fda-calendar` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.MarketController.fda_calendar)
- **Total Insider Buy & Sells** · `/api/market/insider-buy-sells` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.MarketController.insider_buy_sells)
- **Market Tide** · `/api/market/market-tide` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.MarketController.market_tide)
- **OI Change** · `/api/market/oi-change` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.MarketController.oi_change)
- **Sector Etfs** · `/api/market/sector-etfs` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.MarketController.sector_etfs)
- **Top Net Impact** · `/api/market/top-net-impact` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.MarketController.top_net_impact)
- **Total Options Volume** · `/api/market/total-options-volume` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.MarketController.total_options_volume)
- **Sector Tide** · `/api/market/{sector}/sector-tide` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.MarketController.sec_indst)
- **ETF Tide** · `/api/market/{ticker}/etf-tide` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.MarketController.etf_tide)
- **Net Flow Expiry** · `/api/net-flow/expiry` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.NetFlowController.expiry)

### Dark pools

- **Recent Darkpool Trades** · `/api/darkpool/recent` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.DarkpoolController.darkpool_recent)
- **Ticker Darkpool Trades** · `/api/darkpool/{ticker}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.DarkpoolController.darkpool_ticker)
- **Darkpool Price Levels** · `/api/darkpool/{ticker}/price-levels` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.DarkpoolController.darkpool_price_levels)

### Lit trades

- **Recent Lit Flow Trades** · `/api/lit-flow/recent` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.LitFlowController.lit_flow_recent)
- **Ticker Lit Flow Trades** · `/api/lit-flow/{ticker}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.LitFlowController.lit_flow_ticker)

### Screeners

- **Unusual Options Activity** · `/api/option-activity/unusual` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.ScreenerController.unusual_activity)
- **Analyst Rating** · `/api/screener/analysts` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.ScreenerController.analyst_ratings)
- **Hottest Chains** · `/api/screener/option-contracts` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.ScreenerController.contract_screener)
- **Stock Screener** · `/api/screener/stocks` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.ScreenerController.stock_screener)
- **Stock screener query language** · `/api/screener/stocks/dsl` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.ScreenerController.stock_screener_query_help)

### ETFs

- **Exposure** · `/api/etfs/{ticker}/exposure` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.EtfController.exposure)
- **Holdings** · `/api/etfs/{ticker}/holdings` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.EtfController.holdings)
- **Inflow & Outflow** · `/api/etfs/{ticker}/in-outflow` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.EtfController.in_outflow)
- **Information** · `/api/etfs/{ticker}/info` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.EtfController.info)
- **Sector & Country weights** · `/api/etfs/{ticker}/weights` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.EtfController.weights)

### Short activity

- **Short Screener** · `/api/short_screener` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.ShortController.short_screener)
- **Short Data** · `/api/shorts/{ticker}/data` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.ShortController.short_data)
- **Failures to Deliver** · `/api/shorts/{ticker}/ftds` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.ShortController.failures_to_deliver)
- **V2 Short Interest and Float** · `/api/shorts/{ticker}/interest-float/v2` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.ShortController.short_interest_and_float_v2)
- **Short Volume and Ratio** · `/api/shorts/{ticker}/volume-and-ratio` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.ShortController.short_volume_and_ratio)
- **Short Volume By Exchange** · `/api/shorts/{ticker}/volumes-by-exchange` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.ShortController.short_volume_by_exchange)

### Seasonality

- **Market Seasonality** · `/api/seasonality/market` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.SeasonalityController.market_seasonality)
- **Month Performers** · `/api/seasonality/{month}/performers` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.SeasonalityController.month_performers)
- **Average return per month** · `/api/seasonality/{ticker}/monthly` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.SeasonalityController.monthly)
- **Price change per month per year** · `/api/seasonality/{ticker}/year-month` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.SeasonalityController.year_month)

### Earnings

- **Afterhours** · `/api/earnings/afterhours` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.EarningsController.afterhours)
- **Premarket** · `/api/earnings/premarket` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.EarningsController.premarket)
- **Historical Ticker Earnings** · `/api/earnings/{ticker}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.EarningsController.ticker)

### Companies

- **Company Dividends** · `/api/companies/{ticker}/dividends` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CompaniesController.dividends)
- **Forward Earnings Estimates** · `/api/companies/{ticker}/earnings-estimates` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CompaniesController.earnings_estimates)
- **Company Profile** · `/api/companies/{ticker}/profile` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CompaniesController.profile)
- **Company Stock Splits** · `/api/companies/{ticker}/splits` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CompaniesController.splits)
- **Earnings Call Transcript** · `/api/companies/{ticker}/transcripts/{quarter}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CompaniesController.transcript)

### News

- **News Headlines** · `/api/news/headlines` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.NewsController.headlines)

### SEC filings

- **SEC Filings** · `/api/sec-filings` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.SecFilingsController.index)

### Insiders

- **Transactions** · `/api/insider/transactions` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.InsiderController.transactions)
- **Sector Flow** · `/api/insider/{sector}/sector-flow` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.InsiderController.sector_flow)
- **Insiders** · `/api/insider/{ticker}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.InsiderController.insiders)
- **Ticker Flow** · `/api/insider/{ticker}/ticker-flow` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.InsiderController.ticker_flow)

### Institutions

- **Institutional Activity** · `/api/institution/{name}/activity/v2` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.InstitutionController.activity_v2)
- **Institutional Holdings** · `/api/institution/{name}/holdings` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.InstitutionController.holdings)
- **Sector Exposure** · `/api/institution/{name}/sectors` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.InstitutionController.sectors)
- **Institutional Option Holders** · `/api/institution/{ticker}/option-holders` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.InstitutionController.option_holders)
- **Institutional Ownership** · `/api/institution/{ticker}/ownership` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.InstitutionController.ownership)
- **List of Institutions** · `/api/institutions` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.InstitutionController.list)
- **Latest Filings** · `/api/institutions/latest_filings` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.InstitutionController.latest_filings)

### Congress

- **Recent Reports By Trader** · `/api/congress/congress-trader` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CongressController.congress_trader)
- **Recent Late Reports** · `/api/congress/late-reports` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CongressController.congress_late_reports)
- **List of Politicians with Trade Data** · `/api/congress/politicians` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CongressController.congress_politicians)
- **Recent Congress Trades** · `/api/congress/recent-trades` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CongressController.congress_recent_trades)
- **Unusual Congressional Trades** · `/api/congress/unusual-trades` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.UnusualTradesController.recent)
- **Unusual Trades by Ticker** · `/api/congress/unusual-trades/by-tickers` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.UnusualTradesController.by_tickers)
- **Unusual Trades Chart Data** · `/api/congress/unusual-trades/chart-data` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.UnusualTradesController.chart_data)
- **Unusual Trades Aggregate Stats** · `/api/congress/unusual-trades/stats` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.UnusualTradesController.stats)
- **Annual Disclosures List** · `/api/politician-portfolios/disclosures` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PoliticianPortfoliosController.disclosures)
- **Politician Portfolio Holders by Ticker** · `/api/politician-portfolios/holders/{ticker}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PoliticianPortfoliosController.holds_ticker)
- **Politicians List** · `/api/politician-portfolios/people` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PoliticianPortfoliosController.people)
- **Politician Trades** · `/api/politician-portfolios/recent_trades` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PoliticianPortfoliosController.recent_trades)
- **Politician Portfolios** · `/api/politician-portfolios/{politician_id}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PoliticianPortfoliosController.portfolios)

### Public policy

- **Candidates with company-linked contributions** · `/api/politics/fec/candidates` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PoliticsFecController.candidates)
- **Companies with political activity** · `/api/politics/fec/companies` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PoliticsFecController.companies)
- **Company lobbying totals and issues** · `/api/politics/fec/company/{ticker}/lobbying` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PoliticsFecController.lobbying)
- **People associated with a company** · `/api/politics/fec/company/{ticker}/people` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PoliticsFecController.people)
- **Company political contributions** · `/api/politics/fec/contributions` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PoliticsFecController.contributions)
- **Politician's trades** · `/api/politics/politician/trades` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PoliticsFecController.politician_trades)
- **President's Posts** · `/api/potus/posts` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PotusController.posts)
- **President's Schedule** · `/api/potus/schedule` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PotusController.schedule)

### Market intelligence

- **Sliding-Window Analytics** · `/api/analytics/sliding` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.IntelController.analytics_sliding)
- **Fixed-Window Analytics** · `/api/analytics/window` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.IntelController.analytics_window)
- **IPO Calendar** · `/api/calendar/ipo` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.IntelController.ipo_calendar)
- **Active or Delisted Securities** · `/api/companies/listings` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.IntelController.listings)
- **Top Movers** · `/api/market/movers` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.IntelController.movers)

### Economy

- **Economic Indicator** · `/api/economy/{indicator}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.EconomyController.show)

### Commodities

- **Commodity Series** · `/api/commodities/{name}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CommoditiesController.show)

### FX

- **FX Historical Series** · `/api/forex/history` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.ForexController.history)
- **FX Intraday Series** · `/api/forex/intraday` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.ForexController.intraday)
- **FX Spot Rate** · `/api/forex/rate` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.ForexController.rate)

### Digital currencies

- **Digital Currency Historical Series** · `/api/digital-currencies/history` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.DigitalCurrenciesController.history)
- **Digital Currency Intraday Series** · `/api/digital-currencies/intraday` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.DigitalCurrenciesController.intraday)

### Crypto

- **Crypto Token Candles** · `/api/crypto/candles/{interval}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.get_candles)
- **Crypto Tokens** · `/api/crypto/list_tokens` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.list_tokens)
- **Crypto Options Chain** · `/api/crypto/options/chain` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoOptionsController.chain)
- **Crypto Options Chain History** · `/api/crypto/options/chain/history` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoOptionsController.chain_history)
- **Crypto Options Instruments** · `/api/crypto/options/instruments` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoOptionsController.instruments)
- **Crypto Options Timeseries** · `/api/crypto/options/timeseries` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoOptionsController.timeseries)
- **Crypto Volatility Indexes** · `/api/crypto/options/volatility/latest` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoOptionsController.latest_volatility_metrics)
- **Crypto Volatility Index History** · `/api/crypto/options/volatility/metrics` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoOptionsController.volatility_metrics)
- **Crypto Options Volatility Surface** · `/api/crypto/options/volatility/surface` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoOptionsController.volatility_surface)
- **Crypto Options Term Structure** · `/api/crypto/options/volatility/term-structure` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoOptionsController.term_structure)
- **Crypto Volatility Indexes Today** · `/api/crypto/options/volatility/today` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoOptionsController.todays_volatility_metrics)
- **Crypto Pool Stats** · `/api/crypto/pool/{pool}/stats` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.get_pool_stats)
- **Crypto Pool Trades** · `/api/crypto/pool/{pool}/trades` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.list_pool_trades)
- **Crypto Active Pools** · `/api/crypto/pools/active` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.list_active_pools)
- **Crypto Token** · `/api/crypto/token/{token}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.get_token)
- **Crypto Token Trade Stats** · `/api/crypto/token/{token}/stats` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.get_token_stats)
- **Crypto Token Traders** · `/api/crypto/token/{token}/traders` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.list_token_traders)
- **Crypto Trades** · `/api/crypto/trades` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.list_trades)
- **Crypto Large Swaps** · `/api/crypto/trades/large` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.list_large_swaps)
- **Crypto Wallet PnL** · `/api/crypto/wallet/{wallet}/stats` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.get_wallet_stats)
- **Crypto Wallet Trades** · `/api/crypto/wallet/{wallet}/trades` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.list_wallet_trades)
- **Crypto Active Wallets** · `/api/crypto/wallets/active` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.list_active_wallets)
- **Crypto Whale Transactions** · `/api/crypto/whale-transactions` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.whale_transactions)
- **Recent Crypto Whale Trades** · `/api/crypto/whales/recent` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.whales_recent)
- **Crypto OHLC Candles** · `/api/crypto/{pair}/ohlc/{candle_size}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.ohlc)
- **Crypto Pair State** · `/api/crypto/{pair}/state` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.CryptoController.state)

### Prediction markets

- **Prediction Market Insiders** · `/api/predictions/insiders` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PredictionController.insiders)
- **Prediction Market Details** · `/api/predictions/market/{asset_id}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PredictionController.market)
- **Prediction Market Liquidity** · `/api/predictions/market/{asset_id}/liquidity` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PredictionController.liquidity)
- **Prediction Market Positions** · `/api/predictions/market/{asset_id}/positions` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PredictionController.positions)
- **Search Prediction Market Users** · `/api/predictions/search-users` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PredictionController.search_users)
- **Prediction Smart Money** · `/api/predictions/smart-money` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PredictionController.smart_money)
- **Prediction Markets for a Ticker** · `/api/predictions/ticker/{ticker}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PredictionController.ticker)
- **Unusual Prediction Markets** · `/api/predictions/unusual` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PredictionController.unusual)
- **Prediction Market User** · `/api/predictions/user/{user_id}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PredictionController.user)
- **Prediction Market Whales** · `/api/predictions/whales` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PredictionController.whales)

### Private markets

- **List Private Markets Companies** · `/api/private-markets/companies` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PrivateMarketsController.companies)
- **Private Markets Company Profile** · `/api/private-markets/companies/{npm_ticker}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PrivateMarketsController.company_profile)
- **Private Markets Funding Rounds** · `/api/private-markets/companies/{npm_ticker}/funding` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PrivateMarketsController.funding)
- **Private Markets Investors for Company** · `/api/private-markets/companies/{npm_ticker}/investors` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PrivateMarketsController.investors)
- **Private Markets Management** · `/api/private-markets/companies/{npm_ticker}/management` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PrivateMarketsController.management)
- **Private Markets Pricing History** · `/api/private-markets/companies/{npm_ticker}/pricing` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PrivateMarketsController.pricing)
- **Top Private Markets Investors** · `/api/private-markets/investors` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PrivateMarketsController.top_investors)
- **Private Markets Investor Profile** · `/api/private-markets/investors/{name}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PrivateMarketsController.investor_profile)
- **Search Private Markets** · `/api/private-markets/search` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PrivateMarketsController.search)

### Alert tools

- **Alert filters** · `/api/alerts/filters` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.AlertsController.filters)
- **Query grammar** · `/api/alerts/query/grammar` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.AlertsController.dsl_grammar)

### My account

- **Alerts** · `/api/alerts` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.AlertsController.alerts)
- **Alert configurations** · `/api/alerts/configuration` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.AlertsController.configs)
- **Portfolio accounts** · `/api/portfolio/accounts` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PortfolioController.accounts)
- **Portfolio catalysts** · `/api/portfolio/catalysts` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PortfolioController.catalysts)
- **Portfolio edge** · `/api/portfolio/edge` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PortfolioController.edge)
- **Portfolio holdings** · `/api/portfolio/holdings` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PortfolioController.holdings)
- **Portfolio performance** · `/api/portfolio/performance` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PortfolioController.performance)
- **Portfolio Trade Rank** · `/api/portfolio/rank` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PortfolioController.rank)
- **Portfolio ticker** · `/api/portfolio/ticker/{ticker}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PortfolioController.ticker)
- **Portfolio trades** · `/api/portfolio/trades` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.PortfolioController.trades)
- **Option watchlists** · `/api/watchlists/options` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.WatchlistController.option_index)
- **Stock watchlists** · `/api/watchlists/stocks` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.WatchlistController.stock_index)

## Account tools

These nine operations cover creating a custom alert, creating or editing options and stocks watchlists, and managing stock-watchlist membership. Use the provider’s IDs from your own account. Each online change has a separate confirmation.

- **Create alert configuration** · `POST /api/alerts/configuration` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.AlertsController.create_config)
- **Create option watchlist** · `POST /api/watchlists/options` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.WatchlistController.option_create)
- **Delete option watchlist** · `DELETE /api/watchlists/options/{id}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.WatchlistController.option_delete)
- **Update option watchlist** · `PUT /api/watchlists/options/{id}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.WatchlistController.option_update)
- **Create stock watchlist** · `POST /api/watchlists/stocks` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.WatchlistController.stock_create)
- **Delete stock watchlist** · `DELETE /api/watchlists/stocks/{id}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.WatchlistController.stock_delete)
- **Update stock watchlist** · `PUT /api/watchlists/stocks/{id}` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.WatchlistController.stock_update)
- **Add tickers to stock watchlist** · `POST /api/watchlists/stocks/{id}/add-tickers` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.WatchlistController.stock_add_tickers)
- **Remove tickers from stock watchlist** · `POST /api/watchlists/stocks/{id}/remove-tickers` · [Provider documentation](https://api.unusualwhales.com/docs/operations/PublicApi.WatchlistController.stock_remove_tickers)

## Live Stream inventory

The provider documents the following 49 subscription forms. An unsuffixed market feed and a ticker-specific subscription are listed separately when both exist. Set a supported ticker for `TICKER` or the exact case-sensitive CME identifier for a block-trade `SYMBOL`. A dated contract can look like `ESZ6`. The screen retains up to 100 recent events and reports skipped events during bursts. [Provider stream documentation](https://api.unusualwhales.com/docs/websocket)

- **Options tape and alerts** — `option_trades`, `option_trades:TICKER`, `flow-alerts`, `custom_alerts`.
- **Prices and equity trades** — `price`, `price:TICKER`, `lit_trades`, `off_lit_trades`, `quotes`, `quotes:TICKER`.
- **Futures** — `futures_trades`, `futures:TICKER`, `futures_blocks`, `futures_blocks:SYMBOL`.
- **Greeks and positioning** — `gex`, `gex:TICKER`, `gex_strike`, `gex_strike:TICKER`, `gex_strike_expiry`, `gex_strike_expiry:TICKER`, `periscope`, `periscope:TICKER`, `greeks`, `greeks:TICKER`, `greek_flow`, `greek_flow:TICKER`, `greek_flow_expiry`, `greek_flow_expiry:TICKER`.
- **Net flow and tide** — `market_tide`, `otm_market_tide`, `net_flow:TICKER`, `interval_flow`.
- **Volatility** — `interpolated_iv`, `interpolated_iv:TICKER`, `iv_term_structure`, `iv_term_structure:TICKER`, `risk_reversal_skew`.
- **News, technicals and screeners** — `news`, `contract_screener`, `trading_halts`, `stock_screener`, `ta_1d_live:TICKER`.
- **SEC filings and ownership** — `sec:filings`, `sec:insider_trades`, `sec:13f_alerts`, `sec:13f_filings`, `sec:13dg_filings`, `sec:company_reports`, `sec:497_filings`.

Velo uses the replacements for three deprecated endpoints. These are institutional activity V2, short interest and float V2, and spot exposures by expiry and strike. The coverage above describes the published REST and WebSocket interfaces that Velo implements. Enterprise transports such as Kafka and the provider’s hosted MCP server are separate services.
