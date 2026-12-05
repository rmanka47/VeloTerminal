# Velo Energy Intelligence

**Windows x64 · Velo Terminal 5.0.0**

Energy Intelligence is a research workspace for connecting changes in the physical oil market to instruments you trade. For example, you can find a published US crude inventory draw, see how unusual it was for the season, and measure what happened to WTI spot or an energy ETF over the following five sessions. A tanker report, a government inventory reading, an ETF close and an options trade each describe a different event. Velo keeps their source, units and timing visible.

Open **Markets & Data → Energy Intelligence** in Velo Terminal. The section selector opens all ten pages. The command palette also recognizes their names. The Windows x64 distribution includes the Energy worker and its private Python interpreter. You can open the installed archives and run studies without a market-data subscription. No subscription, key purchase or paid provider request was made to build or validate the workspace.

## A first session

1. Open **Oil Supply and Demand**. Choose **US commercial crude inventories**, then **View series**. Read one row’s period, units, provider and availability. Use **Fetch original release…** when you want a particular Weekly Petroleum Status Report as it appeared at the time.
2. In **Oil Supply and Demand**, select WTI and choose **Fetch provider history**, or **Import agency history…** with an official EIA WTI history file you already have. Spot price records are excluded from the installed archive. When prices are available, open **Historical Research**, select commercial crude inventories, choose **Period change**, and select WTI as the benchmark. Choose a five-session holding period and **Run event study**. Read the sample size, entry timing and coverage before interpreting the average return. For a question about an ETF or a futures contract, use prices for the actual instrument and identify any contract-roll convention.
3. Open **Global Tanker Tracker → Regional archives…** and choose the US Gulf example. Select a tanker to see its dated observations. Then choose the Finnish example and open **Shipping Analytics**. Two voyages there have recorded departure and arrival ports. The product and quantity on board remain unknown.
4. Open **Energy Overview → Data source status & rights** to see which sources supplied the evidence, which require a manual request, and which need an optional credential. **Request history** shows previous attempts and provider errors.

## The ten pages

| Page | What to do and what the result means |
|---|---|
| **Energy Overview** | Choose **Read local snapshots** for the latest stored values and evidence. Check the observation date before using a value. **Fetch Gulf weather notices** retrieves active US National Weather Service bulletins for the covered area. The bulletin time identifies when the notice was observed. |
| **Global Tanker Tracker** | Open a regional archive or use **Import AIS archive…** for a historical civilian tanker CSV. The map uses offline Natural Earth geography. Select a track to inspect timestamps, reported speed, course and available identifiers. Gaps break the line. A region labeled uncovered has no eligible observations in the selected archive. |
| **Port Intelligence** | Compare observed arrivals, departures, waits and completed dwell times. Inspect an event to distinguish a source-reported actual port call from an inference based on positions. A low-speed approach can reflect weather, anchoring or operations. Unobserved days and berth capacity remain unknown. |
| **Oil Supply and Demand** | Explore inventories, production, refinery utilization, imports, exports, product supplied, employment and international series. Check each series’ native frequency, units and dates. Stock levels use barrels and many flows use barrels per day. Annual export histories and monthly production describe different periods and measures. |
| **Shipping Analytics** | Inspect voyage endpoints, regional history and comparable-day activity. **Import cargo evidence…** accepts documented commercial loading or discharge records. Open a record for the cited source, original amount, assumptions and range. Physical-barrel conversions need measured volume or suitable documented cargo density. |
| **Energy Markets** | Select or edit a symbol from the energy watchlist. Use **Import daily prices…** for authorized OHLC data and declare its source and adjustment basis. **Fetch daily prices** can use an optional Alpha Vantage personal key. Review the last priced session before using the series in a study. |
| **Options Intelligence** | Choose a covered US-listed ticker, dataset and any required session or expiration. **Load from gateway** requests a snapshot. Available views include flow/sweeps, net premium, OI changes, IV, Greeks, GEX and dark-pool equity prints. A print or a gamma level alone does not establish who opened a directional position. |
| **Signal Discovery** | Select an observation series, transformation, market benchmark, horizon and direction, then **Scan exposures**. The physical-series table ranks threshold crossings and labels stale periods. Double-click a series to examine its company basket, historical event counts, risk notes and optional options context. Testing many symbols and settings makes chance findings more likely. |
| **Historical Research** | Set an information cutoff, run the event study, and inspect forward returns, uncertainty and walk-forward results. **Model tradable bars** requires suitable prices for the selected asset. **Load options quote CSV…** supports dated contract-level bid/ask evidence for options simulations. |
| **Alerts** | Choose a stored series, metric, comparison and threshold, then **Add alert rule**. Set cooldown hours and opt into **Show Velo notification** if desired. **Evaluate rules** checks local observations. Triggered alerts retain the source and evidence for the observation that fired. |

## Which data is current?

An **observation period** is when something happened. A **publication or availability time** is when a researcher could have used it. **Fetch time** is when the app retrieved the file. For instance, the NOAA Gulf sample contains real January 2023 positions. Opening it today displays those positions with their original times. Current-vintage government downloads can include revisions to much older observations. The dated EIA release archive provides stronger evidence for reconstructing past decisions. A newly fetched revised series is normally available to a backtest only from receipt.

The free government files are suitable for dated fundamental research. WTI and Brent in the release are physical spot series. A current CL quote, an ES futures candle, a real-time CME feed and a verified executable option bid/ask each require their own instrument-specific source and entitlement. The energy watchlist contains equities and ETFs across production, refining, services and shipping, with different sensitivities to oil. Recent Finnish port information is aggregated. Identifiable historical AIS imports require observations at least 72 hours old. The local map has reference regions around international chokepoints, while each archive determines the actual observation coverage.

## Optional data connections

| Source | Setup and limits |
|---|---|
| **EIA, BLS, NOAA, Fintraffic and NWS** | The included public-data paths need no key. Use **Fetch provider history** for a selected eligible fundamental, **Regional archives…** for supported Finnish port reporting, or the weather button for a current bulletin. NOAA points in this release come from historical files. Each provider has its own release calendar and geographic coverage. HTTP restrictions or throttling can leave a previously stored value in view. |
| **FRED / ALFRED** | **Oil Supply and Demand → FRED snapshot…** accepts the user’s personal FRED API key for a selected view-only request. That response is transient. Check the underlying series’ redistribution terms before sharing provider data. [FRED keys and terms](https://fred.stlouisfed.org/docs/api/api_key.html) |
| **Alpha Vantage** | Optional free personal key for compact daily US market bars. The provider’s standard free allowance is 25 requests per day. Use **Fetch daily prices** for the selected symbol with the gateway enabled. The energy watchlist can exceed that daily allowance. Fetch the tickers you actually need. [Daily endpoint](https://www.alphavantage.co/documentation/#daily) · [Provider limits](https://www.alphavantage.co/support/) |
| **Unusual Whales** | Optional if you already hold an entitled API token. The provider advertises **API Basic at $150/month**. **Load from gateway** uses an account request and the endpoint, symbol and lookback permissions on your account. Higher-tier streaming, a historical option quote archive and CME contract pricing have separate coverage requirements. Account entitlements were not tested with a paid key. [Provider plan](https://unusualwhales.com/api_lander#api-basic) · [API documentation](https://api.unusualwhales.com/docs) |
| **Local imports** | Use market-price, original-release, AIS, custody or options quote files that you may process locally. Keep the originals, source, date, time zone and rights with the project. The source register also identifies evaluated providers that have no connected feed in this version. |

### Starting the optional gateway on Windows

Open PowerShell in the installed folder containing **VeloTerminal.exe**. This command prints the bundled gateway’s options without contacting a provider.

```powershell
.\energy-runtime\python.exe .\scripts\energy_intelligence\uw_gateway.py --help
```

To use an existing Unusual Whales API entitlement, start the gateway in that window.

```powershell
.\energy-runtime\python.exe .\scripts\energy_intelligence\uw_gateway.py --unusual-whales
```

For Alpha Vantage only, use `--alpha-vantage`. For both providers, pass both flags. Enter your key at the private prompt for each enabled provider. An operator can instead supply `VELO_ENERGY_UW_SERVER_TOKEN` and/or `VELO_ENERGY_AV_SERVER_KEY` in the gateway process environment. Keep credentials out of spreadsheets and command-line arguments. The gateway listens on `127.0.0.1:19673` on the same Windows machine, so other processes running under that computer’s users can reach it. Use a trusted single-user workstation, keep the gateway window open during requests, and press **Ctrl+C** to stop it. Velo starts the Energy workspace independently of this optional process.

## Maintenance and backups

- **Profile location.** The standard Windows default profile stores the Energy database at `%LOCALAPPDATA%\com.velo.Terminal\energy\energy.sqlite`. A named profile uses `%LOCALAPPDATA%\com.velo.Terminal\profiles\<profile-name>\energy\energy.sqlite`. An accepted `VELO_DATA_DIR` override replaces the standard `com.velo.Terminal` root. The app installation folder holds the program and bundled seed data.
- **Backup and restore.** Close every Velo window using that profile and let active operations finish. Copy the whole `energy` folder, including any SQLite `-wal` and `-shm` companions that remain. Keep imported source documents separately. To restore, close Velo, save a copy of the current folder, and restore the backed-up folder into the same profile. Replacing a profile’s database replaces its local observations, rules, watchlist edits and imports.
- **Scheduling and retention.** **Energy Overview → Save schedule** stores **Automatic checks off**, hourly, every six hours or daily. A visible, idle workspace checks at most one due free fundamentals dataset per tick and evaluates local rules. The schedule does not run a Windows background service or submit paid options requests. Alert history can be kept indefinitely, 90 days or 365 days. Saving a shorter retention period removes older triggered-alert messages. Original measurements and source histories are kept separately.
- **When a value looks stale.** Read the source status, release schedule, latest dated observation and last successful request. After a failed request, keep the dated result and respect any cooldown. A 403 can indicate source or account access restrictions. A 429 means the provider is rate limiting requests. For options, also check that the local gateway is running, the symbol is covered and the selected expiration exists.

For a first trading study, prioritize one economic release, one liquid instrument and one forward horizon. Keep the first hypothesis fixed, include fees and slippage, and check later periods the model did not train on. Current watchlists favor surviving instruments. Changing thresholds after viewing results, revised releases, thin option quotes, missing trading days and small samples can all inflate apparent performance. When the historical option bid or ask is missing, leave that fill unpriced. Source-backed observations can inform a trading decision. These pages place no orders.

For future coverage, first preserve original release evidence and collect daily prices for the instruments you actually watch. Next, confirm the contract identifiers, bid/ask history, usage rights and cost of any proposed futures or options feed before connecting it. Extend maritime coverage one region at a time using documented observation effort and historical port records. These steps make a new source’s contribution measurable before anyone commits to a subscription.

## Guides and verification

- Series definitions, release calendars, vintages, international coverage and provider rights. [Energy fundamentals](ENERGY_FUNDAMENTALS.md)
- AIS and Portnet sources, documented cargo conversion, geofences, regional baselines and CSV layouts. [Maritime data and cargo evidence](ENERGY_MARITIME.md)
- Watchlist coverage, pricing, Unusual Whales datasets, gateway limits and quote handling. [Energy markets and options](ENERGY_MARKETS.md)
- Time alignment, uncertainty, walk-forward validation, execution assumptions and contract selection. [Signal research and backtesting](ENERGY_RESEARCH.md)
- Tested archive contents, native-page behavior and release checks. [Validation record](ENERGY_VALIDATION.md)
