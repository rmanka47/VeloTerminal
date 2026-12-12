# Investment Desk in Velo Terminal 5.1

[Five-minute interview](INVESTMENT_DEMO.md) · [SPY file format and methods](SPY_REPLAY.md) · [Options Flow catalog](UNUSUAL_WHALES.md) · [Energy Intelligence](ENERGY_INTELLIGENCE.md)

**Start with PAPER.** The supplied company filings are historical public records. The SPY experiment and the desk’s training broker use separate synthetic books. No licensed historical data, real account, live data entitlement, live order, profit or strategy edge was verified in this release.

## Windows setup and maintenance

1. Close all Velo windows. Back up the entire `%LOCALAPPDATA%\com.velo.Terminal\profiles` directory while the app is closed. Keep the old installer and backup together. Keep this folder private.
2. Download `VeloTerminal-5.1.0-windows-x64-setup.exe` from the [Velo releases page](https://github.com/rmanka47/VeloTerminal/releases). Use the installer for Intel/AMD 64-bit Windows. The source ZIP and the interview kit are separate. Check the download against `SHA256SUMS` with `Get-FileHash .\VeloTerminal-5.1.0-windows-x64-setup.exe -Algorithm SHA256` in PowerShell. This community build is unsigned. Follow your computer’s security policies.
3. Run setup as the same Windows user and keep the existing install location. Do not remove your profile. Start **Velo Terminal** normally. The Fincept account and local PIN still govern sign-in. On a new installation follow the existing first-run prompts. The Windows build includes a small Python runtime for the new desk and Energy workers. Other analytics can require the full setup under **Settings → Python Env**.
4. Open **Navigate → Trading & Portfolio → Investment Desk**, or use **Ctrl+K** with **Company thesis and valuation**, **Market data connection tests**, **SPY options replay**, **Order and risk review** or **Trade review journal**. Existing saved layouts may need the new component opened once. Use the [interview walkthrough](INVESTMENT_DEMO.md) before connecting accounts.
5. Save edits before leaving a profile. Back up the complete closed profile regularly. The database files, associated WAL files, exports and free-form notes can contain sensitive investment information. Do not send them to support unredacted. A copied profile is not a portable credential backup. Reconnect credentials through the app on a new device.

There is no added hosting, recurring background job, required AI API or subscription. The bundled exercises cost $0. Existing Fincept services, selected data products, broker commissions, fees, exchange entitlements, taxes and trading losses can involve separate costs. No paid service is activated by installing this update.

## What changed in the existing workstation

The starting 5.0.0 tree already had Qt dock routing, profiles, login, local SQLite storage, portfolio and watchlist repositories, paper trading, Equity Research, Energy Intelligence, chart indicators, Options Flow and broker account management. The existing equity gateway could reach several order paths without the new desk’s quote-bound confirmation. The application had no callable QORE interface and supplied no brokerage or data-provider credentials.

The release extends those native screens and adds an Investment Desk dock. The existing login service, portfolio, paper ledgers and Energy archive retain their own data. The desk uses the existing Python runner and two additional profile-local SQLite databases. There is no second application or server.

| Location relative to the active profile | Contents |
| --- | --- |
| `research/investments.sqlite` | Versioned filing extracts, accession-specific evidence, journal revisions, SEC request cooldown |
| `investment_desk/desk.sqlite` | Immutable replay inputs and results, locked cutoffs, account-scoped previews, simulated venue state, fills, audit events, limits and trade reviews |

Treat these as private local records. A replay has **BACKTEST** identity. Desk **PAPER** has a fixed local venue, isolated from existing paper portfolios and from any broker’s hosted sandbox. **LIVE** uses the selected brokerage account and never consults the sample book. Only the starter watchlist is deliberately written into the normal Watchlist feature, which follows the existing sync setting.

## Company research

Open **Equity Research → Thesis & Valuation**. Choose a starter symbol or right-click an equity in **Screener** or **Watchlist**. **Add starter watchlist** adds the four names to **Nuclear investment research** without replacing another list. Select a reporting period, filing date, accession and stored revision. Click a metric to inspect its label and inputs. **Open filing** opens the original document at the SEC.

| FY2025 source | What to verify before forecasting |
| --- | --- |
| [BWXT, filed February 23, 2026](https://www.sec.gov/Archives/edgar/data/1486957/000148695726000007/bwxt-20251231.htm) | Separate Kinectrics from organic growth. The outstanding share count on the cover has its own February 19 date. |
| [GE Vernova, filed January 29, 2026](https://www.sec.gov/Archives/edgar/data/1996810/000199681026000015/gev-20251231.htm) | Note 14 combines finance leases and other long-term borrowings. Verify classifications before overriding debt. Cash excludes the identified restricted component. An announced SMR agreement needs project-level order and funding evidence. |
| [Oklo, filed March 17, 2026](https://www.sec.gov/Archives/edgar/data/1849056/000162828026018698/oklo-20251231.htm) | The cited DOE site-use permit does not authorize commercial operation. Launch revenue is an assumption. Marketable debt securities are assets. |
| [NuScale, filed February 26, 2026](https://www.sec.gov/Archives/edgar/data/1822966/000182296626000018/smr-20251231.htm) | Standard design approval does not establish a financed project. The issuer explicitly reported no debt. Review Class A, Class B and LLC interests before choosing an economic share count. |

The bundle carries FY2024 and FY2025 annual extracts for these companies. It is not an assertion that those are the latest filings. **Fetch SEC annual filings** uses the [SEC submissions and Companyfacts APIs](https://www.sec.gov/search-filings/edgar-application-programming-interfaces). No key is needed. Enter a genuine name or organization and contact email in the app for the SEC fair-access User-Agent. It is sent to the SEC. A ticker lookup may be required outside the starters. Requests are serial, with a 90-second profile-wide refresh cooldown and a ten-minute cooldown after HTTP 403 or 429. Keep existing observations during an outage. See [SEC automated access guidance](https://www.sec.gov/about/webmaster-frequently-asked-questions).

The normalizer checks issuer identity, annual form, accession, reporting dates, units and comparable consolidated facts. Free cash flow subtracts PP&E spending from operating cash flow. This is a derived measure. An incomplete borrowing bridge stays unavailable. The SEC text annotations apply to the named FY2025 accessions only. New accessions do not inherit them. A corrected input creates a different filing version. Keep journal evidence tied to that version. Consolidated tags cannot fully capture all custom tags, classes, convertibles, lease obligations or noncontrolling interests.

**Scenario valuation** uses five operating years. The unlevered after-tax operating cash margin is before capex and after assumed working capital and other operating cash adjustments. Revenue compounds at the entered rate. Annual cash flow equals revenue times the cash margin less capex as a share of sales. The model adds opening cash and new equity proceeds, subtracts debt, and divides by existing plus newly issued shares. A delay inserts loss years and shifts operating flows later. Future flows and the perpetuity include the discount rate and annual dilution. The terminal growth rate must be below the discount rate. A negative residual remains visible next to a limited-liability floor of zero.

Overrides are in millions of USD or millions of shares. Enter a dated USD price or use **Copy USD quote** with a matching observed research quote and verified currency. The copied source and observation time stay in the memo. A stale research reference stays stale. Editing a copied number makes it a manual input. Use **What-if only** for a hypothetical price. Implied growth holds other assumptions fixed and solves for annual sales growth in the supported range of −90% to 200%. An unsupported solution stays unavailable. No analyst consensus or scenario probability is supplied.

Record thesis, falsifier and next evidence separately. For each project distinguish announcement, design approval, site approval or permit, binding order, final investment decision, funded construction and commercial operation. Corporate events have a separate label. A source and evidence date document an observation. A due date alone is a question for later review. The journal does not infer later milestones. **Export memo…** includes your text and assumptions. Review it before sharing.

## Unusual Whales

1. **Options Flow → Market Data** has a local source and an Unusual Whales source. Use **Sample data → Load sample** to practise with BWXT, GEV, OKLO, SMR or SPY. A sample cannot pass a provider connection test. Real data never falls back to this source on failure.
2. If you already have authorized API access, obtain a token through your [provider account](https://unusualwhales.com/public-api) and review the [current API documentation](https://api.unusualwhales.com/docs). In Velo choose Unusual Whales and **API token…**. Use the app’s secure credential dialog. Keep tokens out of chat, screenshots, logs, import files and source code.
3. Choose an active symbol such as SPY. Clear expiry and side filters for the first check. **Test connections** issues up to three sequential read-only requests using provider quota. A valid response with usable rows gives **PASS**. A rejected request, incompatible response or empty filtered page can give **FAIL**. Look at the evidence column. **UNVERIFIED** means no positive test yet for that feature and configuration.
4. Use **Request snapshot** for one feature. Chain data is paged. Verify the expiry, side and timestamps before interpreting it. Replace a rejected or expired token in the same dialog. Wait through any reported provider cooldown before retrying. After a disconnect, reconnect explicitly and repeat the check. Do not infer historical, streaming, SPX market-maker or other entitlement from a successful REST call or a plan’s price.

| Account check | Provider path | Interpretation |
| --- | --- | --- |
| Flow alerts | `/api/option-trades/flow-alerts` | Reported activity matching the provider’s alert rules. A direction tag alone cannot establish intent. |
| Current option chain | `/api/stock/{ticker}/option-contracts` | Contract terms, bid/ask, spread, volume, open interest and available analytics. Quote, trade and Greek timestamps have different meanings. |
| Gamma exposure by strike | `/api/stock/{ticker}/spot-exposures/strike` | Provider-modeled exposure. Check the units before comparing it to a position Greek. |

The existing shared provider client handles tokens and quotas. Source labels distinguish **SAMPLE**, **DELAYED**, **STALE**, **LIVE** and missing coverage. **PASS** is an account/content check. A bid/ask with an unreported quote clock remains stale even when the request has just succeeded. The research header may show a delayed Yahoo Finance quote or a broker observation. **Review contract risk** transfers the contract ID only. Execution always needs an independent eligible broker quote. The replay engine uses imported records and makes no provider call.

## Execution, controls and reconciliation

The new desk supports single-leg **DAY limit** orders in USD for whole shares and standard American equity/ETF options. Buy to open or add to a long position. Sell to reduce or close verified available units. No short sales, written options, baskets, multi-leg strategies, margin sizing, market orders, adjusted contracts, same-day expiry entries or automated exercise management. An actual long option can still be exercised by its broker. Expiration and physical settlement can create obligations beyond a premium-only illustration. Manage those directly with the broker, especially if a contract approaches expiry.

**Paper procedure.** The training book covers five equities or ETFs and 30 synthetic calls and puts. Each step has a fixed venue clock and displayed size. Use **Reconcile account**, **Refresh quote**, **Preview limit order** and the manual confirmation. **Advance paper market** allows the simulated venue to process the selected working order, subject to its limit and displayed quantity. It does not force a fill. **Paper rejection** deliberately rejects only a working unfilled fixture order. This action has no live equivalent. The existing Equity Trading virtual portfolio still works separately.

**Order controls.** The new account defaults are ten units, $10,000 maximum order value and $2,500 maximum incremental defined loss per order. Change them in **Order and risk → Risk limits → Apply limits**. Those limits apply per order. Track daily losses and portfolio drawdown separately. For a long buy the desk uses quantity × limit × multiplier plus estimated fees. For a closing sale it shows the additional fee exposure. Prior losses remain part of the position. The estimate uses $0.65 per option contract per side and $0 for shares. Actual live fees can differ. A fee absent from the broker response stays unknown. Live buying power is bounded by available cash and applicable broker/options buying power, with a conservative reservation for working purchases.

| Action | What happens |
| --- | --- |
| Disarm LIVE | Invalidates the desk’s local session and revokes an unused approval during final checks. It cannot recall a transmitted instruction. |
| Stop new orders | Persists the block for the selected desk account. Working orders stay at the venue. Cancellation remains available when the broker identity and connection can be verified. To resume, clear the switch, apply limits and reconcile again. |
| Cancel selected | Requests cancellation of an acknowledged order. Verify the resulting status and any fills. A cancellation can race a fill. |
| Preview replacement | Price-only replacement of a completely unfilled working order. Match symbol, side and quantity. Confirm again. Cancel a partially filled remainder and reconcile before considering a new ticket. |
| Equity Kill Switch | Disarms the desk, stops live deployments, rejects queued instructions and requests cancellation of **all** working orders on active LIVE accounts, including protective orders. **Positions stay open.** Check each venue immediately. The control skips paper accounts. |

For stocks and options, older live routing paths cannot bypass this reviewed ticket. This includes previous live one-click, order modification, bulk and automated exit paths. The separate crypto systems have not been certified by this work. Keep the broker’s own trading interface accessible. Never rely on the app as the only way to manage exposure.

### Before any real order

The initial live adapter targets **Alpaca Trading API**, chosen because this repository already has its account connection. Tests used controlled responses. A funded brokerage remains unverified. No prop-firm, futures, other broker, Unusual Whales or QORE credential can substitute for the required brokerage account.

1. Independently verify [broker eligibility, permissions and options support](https://docs.alpaca.markets/docs/options-trading), the [Trading API](https://docs.alpaca.markets/reference/getaccount-1), and your [stock and option market data rights](https://docs.alpaca.markets/docs/about-market-data-api). The adapter explicitly requests SIP for shares and OPRA for options. It has no indicative or sample fallback. Velo requires an active, unblocked account and for options both approved and trading levels of at least 2. Verify options buying power and applicable commissions at the broker.
2. In **Order and risk → Broker accounts…**, add or select Alpaca. Enter credentials only into the broker form and connect. Select that account in **Equity Trading** and explicitly choose **LIVE** for that broker. A built-in or broker paper key cannot be converted into a live account. Reconnect older credentials if the environment marker is missing.
3. Return to **Investment Desk → Order and risk**. Switch from PAPER to LIVE, deliberately select the connected live account and use **Reconcile account**. Check account identity, restrictions, buying power, open orders, positions and executions against the broker’s own view. Resolve unknown working orders there. After a disconnect, account switch or stale snapshot, reconcile again. Manual refresh is required.
4. Set appropriate limits. Look up the exact ticker or OCC symbol and use **Refresh quote** during the regular market session. Read-only checks can finish here. Do not send a real order to test connectivity. The broker clock must be within five seconds of local UTC, the account snapshot within 90 seconds, and the broker quote within 15 seconds. Missing sizes, stale or crossed prices, failed reconciliation, ambiguous account identity and missing permissions block new submissions.
5. Only when you independently intend to trade, arm LIVE for that session, inspect the preview and provide the separate per-order confirmation. Changing the ticket clears the preview. Preflight checks the broker again and consumes a one-use local approval. The submitted preview and client order ID are recorded before transmission. A timeout or uncertain acknowledgement is treated as unknown. Never retry blindly. Reconcile by the existing reference and inspect the broker directly.
6. Follow partial fills, rejects, cancellations and positions under **Orders**, **Fills and costs**, **Positions and Greeks** and **Audit**. Reconcile after every change. Live position marks without an independent observation time are marked unverified or stale. The account response does not supply independently dated option Greeks. No synthetic or unrelated Greeks are inserted for a real holding.

The app intentionally fails closed on inconsistent records, unknown status, incomplete history or an active order outside the desk. The current adapter limits one snapshot to fewer than 500 working orders and up to ten fill pages of 100, with conservative blocking on truncation. Broker-side corrections, corporate actions, external orders or exercise may require manual reconciliation. If a mismatch persists, preserve the profile and audit log and use the broker directly. Do not delete the ledger or create another account to bypass a discrepancy.

## Trade review and privacy

Select an order and choose **Review selected order**. Enter the rationale, invalidation, risk budget, actual assessed risk and lesson. Recheck the frozen preview, quantities, execution prices, fees and net cash flow. Cash spent to acquire a position is different from realized profit or loss. Paper marks use the bid. Position delta is in share equivalents. Gamma is delta change per dollar, theta is per day and vega is per volatility percentage point on the fixture. The $1 rise/fall examples use delta and half gamma, excluding fees, volatility changes and decay.

**Export trade log…** outputs the selected environment’s complete order, fill and audit history to a new CSV, including rejections and losses. Reviews are optional, private text is excluded by default, and the report excludes account balances, venue credentials and real broker identifiers. Dates, symbols, prices and quantities still disclose trading behavior. Never display or export a real account for the interview. Use **BACKTEST** exports only for research and **PAPER** logs only to discuss the workflow.

## Validation and next steps

Run these checks from the repository root with Python 3.11 or later. They need no real credentials.

```sh
python -B -m unittest discover -s fincept-qt/scripts/investment_research -v
python -B -m unittest discover -s fincept-qt/scripts/investment_desk -v
python -B -m unittest discover -s fincept-qt/scripts/energy_intelligence -v
```

With the Qt test build configured, build `fincept_unit_tests` and run `ctest --test-dir <build> --output-on-failure`. The provider tests inject local transports. No test needs a live submission. The managed Windows release includes production runtime files and the matching source archive includes the tests.

For the optional desktop navigation check, use a fresh, disposable profile without credentials in an offline test environment. Set `VELO_SMOKE_DESK_LINKS=1` for that process and run `VeloTerminal.exe --smoke-test --profile desk-link-check`. The screen walk verifies that the thesis follows a change of issuer, the chain receives the ticker and a training contract opens in PAPER. It changes the active symbol and never submits a ticket. The usual PIN lock still applies.

Before relying on real connections, verify Windows hardware behavior, the account’s REST response shapes and quote clocks, read-only broker reconciliation and an independently authorized broker sandbox. Then validate a licensed import across multiple disjoint sessions, keep a fresh holdout, and review the QORE contract if one becomes available. Test net execution with a broker fee schedule and compare broker confirmations independently. Historical options, order queues, fills and profitability cannot be reconstructed from daily underlying prices.
