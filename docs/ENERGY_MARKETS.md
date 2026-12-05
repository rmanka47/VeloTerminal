# Energy Markets and Options Intelligence

Open **Energy Intelligence → Energy Markets** to compare companies and funds with different exposures to energy. The watchlist starts with 26 US-listed symbols. Add a US-listed ticker, give it an exposure description, or remove a symbol. Re-adding a symbol restores its saved price history. **Open Equity Research** sends the selected symbol to Velo’s equity workspace, which uses its own configured data sources. Energy Research, the signals catalog and Alerts share locally ingested energy prices. A blank price means Velo has no imported price for that symbol.

| Exposure | Initial symbols | What the position represents |
| --- | --- | --- |
| Commodity futures funds | USO, BNO, UNG | Futures-linked shares tracking WTI crude, Brent crude and US natural gas, respectively. Futures roll and expenses can affect fund returns. |
| Energy equity funds | XLE, XOP, OIH | Large US energy companies, oil and gas exploration/production and related companies, and oil services companies, respectively. |
| Producers and integrated companies | XOM, CVX, COP, OXY, EOG, DVN, FANG, APA | Company earnings depend on production, realized pricing, costs and, where applicable, downstream operations. |
| Shipping companies | FRO, STNG, DHT, INSW, TRMD, CMBT | Crude or product freight rates, utilization and costs. CMBT also operates dry bulk and other vessels. |
| Refining | VLO, MPC, PSX | Refining margins, throughput and each issuer’s other businesses. |
| Equipment and services | SLB, HAL, BKR | Producers’ exploration and development spending, equipment demand and service pricing. |

Velo checked the listed companies against the SEC ticker directory and the equity funds against their issuers. Euronav changed its US ticker from **EURN** to **CMBT**. Velo uses CMBT and keeps its history separate from EURN. Devon completed its merger with Coterra on May 7, 2026 and retained **DVN**. Exchange listings and options availability can change. [SEC listing directory](https://www.sec.gov/files/company_tickers_exchange.json) · [CMB.TECH listing](https://cmb.tech/investors/share-information/nyse) · [Euronav name change](https://cmb.tech/public/17092024_PR-name-change_ENG.pdf) · [Devon merger completion](https://www.sec.gov/Archives/edgar/data/1090012/000119312526211971/d799973dex991.htm)

Fund mandates come from the issuer. [USO](https://www.uscfinvestments.com/uso) · [BNO](https://www.uscfinvestments.com/bno) · [UNG](https://www.uscfinvestments.com/ung) · [XLE](https://www.ssga.com/us/en/institutional/etfs/state-street-energy-select-sector-spdr-etf-xle) · [XOP](https://www.ssga.com/us/en/intermediary/etfs/state-street-spdr-sp-oil-gas-exploration-production-etf-xop) · [OIH](https://www.vaneck.com/us/en/investments/oil-services-etf-oih/)

## Price histories

**Fetch daily prices** requests Alpha Vantage’s compact daily OHLCV series through the optional gateway. A free personal key can return up to 100 recent unadjusted daily sessions for a supported ticker. The free allowance is generally 25 requests per day. Each fetch is manual, and an identical ticker request can reuse a 15-minute in-memory result. Do not use personal data under a commercial license assumption. No prices or credentials ship with the watchlist. [Compact daily endpoint](https://www.alphavantage.co/documentation/#daily) · [Free quota](https://www.alphavantage.co/support/) · [Provider terms](https://www.alphavantage.co/terms_of_service/)

Select a symbol and choose **Import daily prices…**. Use a CSV you have permission to process locally. Each row needs one exchange session in YYYY-MM-DD format and USD open, high, low and close. Optional columns are volume, symbol, currency and adjustment. Header names ignore case. Enter the data source and choose its adjustment basis. The chart shows the source, final session, basis and import time. The watchlist displays the latest imported close.

Imports accept up to 25,000 sessions and 8 MiB per file. Velo validates the whole file before applying changes. Subsequent imports for one symbol must use the same source and adjustment basis. A corrected overlapping bar updates the displayed price and preserves its earlier version with the local receipt time. Research can replay the bar known at a UTC cutoff. A cutoff before the first local receipt has no price history. The research tool can read the full stored series. The chart displays the latest 4,000 sessions. A local copy of closing prices represents historical sessions and can become stale. For price and volatility alerts, choose `MARKET:XOM:CLOSE` or `MARKET:XOM:RV20`, substituting a symbol with imported or fetched history. RV20 uses the sample standard deviation of 20 log returns over 21 observed closes, annualized with 252 sessions and expressed as a percent. Missing trading sessions and corporate actions in unadjusted prices can affect the result. A correction recomputes affected windows and preserves the earlier alert inputs at their earlier cutoff.

## Options data

Open **Energy Intelligence → Options Intelligence**, choose a watchlist symbol and dataset, and select **Load from gateway** to make one read-only REST request. Most datasets accept a session. Greeks require an exact expiration, and the option chain accepts an optional expiration. The volume dataset returns the most recent daily summaries available. **Preview schema** opens the existing Unusual Whales Data Explorer in offline mode. Its published schema and examples can refer to other symbols.

| Selection | Provider data displayed |
| --- | --- |
| Options flow alerts and Sweep alerts | Option side, rule, sweep flag, premium, bid- and ask-side premiums, size and available trade counts. The sweeps view applies the provider’s sweep filter. Each request takes a page of up to 50 alerts. |
| Minute net premium and call/put flow | Reported minute call and put net premium, volume and underlying close. Each row is one minute. |
| Daily options volume, premium and OI | Call and put volume, gross and net premium, open interest and provider-classified bullish/bearish premium across up to 30 days. |
| Open interest changes | Current versus previous OI, change, volume and the last bid, ask and fill where present. |
| Volatility and IV rank | IV, rank, realized volatility and provider high/low values. |
| Contract Greeks | Call and put delta, gamma, theta, vega, rho, vanna, charm and volatility by strike for the selected expiry. |
| Gamma, vanna and charm exposure | Separate call/put exposures by strike on an open-interest or volume basis. These estimates depend on the provider’s model. |
| Open-interest gamma levels | Snapshot time, call wall, put wall, gamma magnet, flip and nearby flips. |
| Dark-pool equity prints | Equity price, size, premium, cancellation flag, execution/report times and quoted NBBO. |
| Option chain, last trade and bid/ask | Identified contracts, provider bid/ask, last trade price and time, IV, volume, sweep volume, open interest, premiums and Greeks. Last trade time does not establish when the quote was observed. |

The provider advertises US options trades, current contract NBBO, dark-pool prints and GEX on API Basic at **$150/month**. It advertises two years of lookback for Basic. The specific endpoints, history depth, symbols, nullable fields and dates available to the account depend on provider entitlements. Velo displays HTTP 403 or missing data explicitly. The Energy workspace uses request snapshots. Unusual Whales reserves WebSockets and some SPX-specific dealer data for higher tiers. Historical tick-by-tick option NBBO replay, direct order entry and broker fills are outside this module. [Plan and limits](https://unusualwhales.com/api_lander#api-basic) · [Official API reference](https://api.unusualwhales.com/docs) · [Endpoint catalog in Velo](UNUSUAL_WHALES.md)

When the daily volume dataset returns timestamped-by-session actual values, Velo stores call and put volume, OI, gross and net premium under IDs such as `UW:XOM:NET_CALL_PREMIUM`. Each observation carries the provider’s session, units, source and Velo’s first receipt time. These observations become available to Research and Alerts from local receipt onward. The gateway keeps other options responses in memory and the desktop only displays the requested page. Missing numbers stay blank.

## Optional local gateway

Energy works without an Unusual Whales account. An operator who already has an entitled token can run the included `scripts/energy_intelligence/uw_gateway.py` with Python 3.10 or newer. No new package is required. On Windows with the Python launcher, run `py -3 uw_gateway.py` from that directory. The server prompts privately for the token. An operator may instead set `VELO_ENERGY_UW_SERVER_TOKEN` in the gateway process environment. To enable free-key daily prices by themselves, run `py -3 uw_gateway.py --alpha-vantage` and enter your Alpha Vantage key at the prompt. To enable both providers, use `--alpha-vantage --unusual-whales`. The optional server-only environment variable for Alpha Vantage is `VELO_ENERGY_AV_SERVER_KEY`. Keep that environment separate from the desktop process. Velo never starts the gateway automatically.

The gateway binds only to `127.0.0.1:19673`. Run it on a trusted single-user workstation that is authorized under the data provider’s terms. Other processes running on that workstation can reach the endpoint. The gateway accepts the desktop’s fixed local request format, rejects browser-origin requests and foreign Host headers, and makes fixed HTTPS GET requests to documented Unusual Whales routes or the single Alpha Vantage compact daily endpoint. It never forwards arbitrary URLs or follows redirects. Each provider has its own isolated credential and cache. Unusual Whales requests can reuse a result for 60 seconds, with at most 20 cached results. Alpha Vantage keeps up to 32 cached tickers for 15 minutes. Rate limits and provider retry timing are respected. Stop the gateway with Ctrl+C. The desktop, local research database and logs do not receive the provider token.

Offline tests cover the 26-symbol watchlist, reversible edits, invalid/duplicate OHLC, missing volume, stable imports, dataset paths and projected fields against Velo’s documented catalog, error handling, gateway header checks, cross-origin rejection, cache reuse, historical price revisions, realized volatility, first-seen timestamps and atomic rollback. The gateway tests use mocked upstream responses. Actual paid credentials and account-specific entitlements were not exercised.
