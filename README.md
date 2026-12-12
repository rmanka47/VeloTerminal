# Velo Terminal

![Velo Terminal](fincept-qt/resources/branding/velo-wordmark.svg)

Velo Terminal is a desktop workstation for researching markets, tracking portfolios and testing trading ideas. You can look up a company, read its financial statements, compare it with peers, and check how a trading rule would have behaved on historical prices. The intended users are students, independent investors, analysts and quantitative researchers.

## Install on Windows

On a 64-bit Intel or AMD Windows PC, download the installer, double-click it and follow setup. Open **Velo Terminal** from the Start menu. On first launch, choose **Begin setup** to install the Python tools, or **Skip for now** to go straight to sign-in.

[Windows installer and matching source](https://github.com/rmanka47/VeloTerminal/releases/latest)

Version 5.1.1 keeps the dashboard’s Fincept API connection available between checks. Hover over **API LAT** to see how much time Velo spent sending the request, waiting for the reply and receiving it. [How to read the timing](docs/USING_VELO.md#dashboard-latency)

Version 5.1.0 adds **Equity Research → Thesis & Valuation**, **Options Flow → Market Data** and **Navigate → Trading & Portfolio → Investment Desk**. Try the [interview walkthrough](docs/INVESTMENT_DEMO.md) to inspect an annual filing, compare a SPY options setup with its benchmark and reconcile an order in the local PAPER account. The included quotes are synthetic. No brokerage or data subscription is needed for the walkthrough.

[Investment Desk guide and live prerequisites](docs/INVESTMENT_DESK.md) · [Import timestamped SPY quotes](docs/SPY_REPLAY.md)

Version 5.0.0 introduced **Navigate → Markets &amp; Data → Energy Intelligence**, a research workspace for physical petroleum markets, dated tanker activity, statistical event studies and local alerts. The bundled historical observations work offline. [Energy Intelligence guide](docs/ENERGY_INTELLIGENCE.md)

Version 4.9.0 introduced **Options Flow → Indicator Charts → + Add indicator**. Choose a US stock or ETF, overlay a moving average or Bollinger Bands, and compare RSI, MACD and options flow beneath the price. The sample works offline. Open **Options Flow** for flow alerts, gamma by strike, net premium, a searchable data explorer and live streams. Open **F&O → Chain → Sample chart & chain** to try the ES and NQ overlays without a key. [Setup and examples](docs/USING_VELO.md#options-flow) · [Complete coverage](docs/UNUSUAL_WHALES.md)

## What you can do

| Question | Where to work | What you get |
| --- | --- | --- |
| How is this company doing? | Equity Research, Screener, Markets, News | Price history, filings, company fundamentals, peer comparisons and headlines where the selected source supplies them |
| What drives my portfolio? | Watchlist, Portfolio | A list of instruments to follow, holdings, gains and losses, allocation and risk measures |
| Would a trading rule have worked in the past? | Backtesting | A simulated history, benchmark comparisons and the size of past declines |
| How does placing an order work? | Paper trading | A simulated order, position and account balance using virtual funds |
| How do I review stock or option risk? | Investment Desk → Order and risk | Preview a single-leg DAY limit order, inspect the cost and reconcile fills. Live Alpaca access is off by default and unverified against a funded account. |
| What about other live equity brokers? | Equity Trading | Existing account views and cancellations remain. New live stock and option instructions require the reviewed Investment Desk route. Crypto exchange workflows remain separate. |
| Can I automate or share my research? | Notebooks, Node Editor, AI Chat, Report Builder | Python calculations, repeatable workflows, analysis using a configured model and reports you can export |

[Read the practical user guide](docs/USING_VELO.md) · [Open the two-page PDF guide](docs/Velo-Terminal-Guide.pdf) · [Build Velo on your computer](docs/GETTING_STARTED.md)

![Velo Terminal sign-in screen](images/Velo-Sign-In.png)

## Accounts, data and cost

The application is written in C++ and Qt, runs analytics in Python and stores workspace data locally in SQLite. First-run setup downloads the analytics environment. Some analytics screens also call Fincept’s API. Normal sign-in uses the original project's Fincept account service and local device PIN. Cloud sync is optional and defaults to off.

The source is free. Data providers set their own prices, delays, coverage and redistribution terms. Cloud models may charge per request or token. A model running locally with Ollama can avoid a hosted-model bill. Trades in a live account can incur fees and losses. To try the trading workflow with virtual funds, select the built-in paper account.

## Origin and license

Velo Terminal is an independently branded modification of the Fincept Terminal open edition from the supplied 4.5.3 source tree. Changes dated December 2, 2026 include the Velo name and artwork, application and installer identity, interface branding and documentation. Fincept Corporation holds the upstream copyright, © 2025–2026. The upstream names and logo are its trademarks. Fincept continues to operate its own account, data and paid services. Its Enterprise offering is a separate product.

The fork is distributed under the GNU Affero General Public License, version 3 or later, without warranty. Keep the copyright and license notices when sharing copies. If you distribute binaries, supply the corresponding source as the license requires. If you run a modified version for remote users, offer those users the corresponding source. Third-party materials retain their accompanying notices. The other screenshots in `images/` and the older translated upstream readmes describe the original project.

[Full license](LICENSE) · [Upstream source project](https://github.com/Fincept-Corporation/FinceptTerminal)
