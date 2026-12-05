# Energy fundamentals

Velo reads published U.S. Energy Information Administration (EIA) histories and U.S. Bureau of Labor Statistics (BLS) oil and gas employment. You can explore previously published inventories, production, imports, exports, refinery operations and consumption proxies offline. Refreshing a series retrieves its public source file. These endpoints require neither an account nor a paid data plan.

## Coverage

| Series in Velo | Official series | Native interval | Unit | First observation in verified history |
| --- | --- | --- | --- | --- |
| Cushing WTI spot | PET.RWTC.D | Business day | USD/barrel | 1986-01-02 |
| Europe Brent spot | PET.RBRTE.D | Business day | USD/barrel | 1987-05-20 |
| U.S. commercial crude stocks, excluding SPR | PET.WCESTUS1.W | Week | Thousand barrels | 1982-08-20 |
| Cushing commercial crude stocks | PET.W_EPC0_SAX_YCUOK_MBBL.W | Week | Thousand barrels | 2004-04-09 |
| U.S. Strategic Petroleum Reserve stocks | PET.WCSSTUS1.W | Week | Thousand barrels | 1982-08-20 |
| U.S. total gasoline stocks | PET.WGTSTUS1.W | Week | Thousand barrels | 1990-01-05 |
| U.S. distillate stocks | PET.WDISTUS1.W | Week | Thousand barrels | 1982-08-20 |
| U.S. refinery utilization | PET.WPULEUS3.W | Week | Percent of operable capacity | 1990-11-02 |
| U.S. crude field production | PET.WCRFPUS2.W | Week | Thousand barrels/day | 1983-01-07 |
| U.S. crude imports | PET.WCRIMUS2.W | Week | Thousand barrels/day | 1990-01-05 |
| U.S. crude exports | PET.WCREXUS2.W | Week | Thousand barrels/day | 1991-02-08 |
| U.S. refiner net input of crude oil | PET.WCRRIUS2.W | Week | Thousand barrels/day | 1982-08-20 |
| U.S. petroleum products supplied | PET.WRPUPUS2.W | Week | Thousand barrels/day | 1990-11-09 |
| U.S. finished gasoline supplied | PET.WGFUPUS2.W | Week | Thousand barrels/day | 1991-02-08 |
| U.S. distillate supplied | PET.WDIUPUS2.W | Week | Thousand barrels/day | 1991-02-08 |
| World crude oil and lease condensate production | INTL.57-1-WORL-TBPD.M | Month | Thousand barrels/day | 1973-01-31 |
| World petroleum and other liquids production | INTL.53-1-WORL-TBPD.M | Month | Thousand barrels/day | 1993-01-31 |
| World petroleum and other liquids consumption | INTL.5-2-WORL-TBPD.A | Year | Thousand barrels/day | 1980-12-31 |
| U.S. oil and gas extraction employment, seasonally adjusted | BLS CES1021100001 | Month | Thousand jobs | 1972-01-31 |

A stock is oil held at the end of a reporting period. A production or import rate describes average barrels per day during that period. Products supplied measures disappearance from the U.S. supply system and serves as a demand proxy. WTI and Brent are dated physical-market spot assessments. A futures position has its own exchange, contract month, price and trading hours. [EIA petroleum data](https://www.eia.gov/petroleum/data.php) · [Spot-price definitions](https://www.eia.gov/dnav/pet/TblDefs/pet_pri_spt_tbldef2.asp)

### International export reports

The bundled EIA international reports include **345 annual observations** on crude oil and lease condensate exports. Each value is the average thousand barrels exported per day during that year. EIA last updated these export series on July 9, 2021. The table gives each series' actual coverage.

| Reporting area | Official EIA series | Years | Observations |
| --- | --- | --- | --- |
| World, published aggregate | INTL.57-4-WORL-TBPD.A | 1980–2018 | 39 |
| Saudi Arabia | INTL.57-4-SAU-TBPD.A | 1980–2018 | 39 |
| Russia | INTL.57-4-RUS-TBPD.A | 1992–2018 | 27 |
| Iraq | INTL.57-4-IRQ-TBPD.A | 1980–2018 | 39 |
| United Arab Emirates | INTL.57-4-ARE-TBPD.A | 1980–2018 | 39 |
| Canada | INTL.57-4-CAN-TBPD.A | 1980–2020 | 41 |
| Norway | INTL.57-4-NOR-TBPD.A | 1980–2020 | 41 |
| Mexico | INTL.57-4-MEX-TBPD.A | 1980–2020 | 41 |
| Brazil | INTL.57-4-BRA-TBPD.A | 1980–2018 | 39 |

The 2018 global value of 46,656.13 thousand barrels per day comes directly from EIA's world aggregate. The individual countries are a selected group. Recent global crude production is a separate monthly measure. These historical export reports contain no destination, vessel, port or cargo observations. [EIA International Energy Statistics](https://www.eia.gov/international/data/world) · [Official EIA bulk download](https://www.eia.gov/opendata/bulk/INTL.zip)

## Release timing and revisions

The 26 bundled histories contain 28,009 observations, including 659 BLS monthly employment figures. Velo collected the EIA files and BLS payroll file on December 4, 2026, U.S. Eastern time. The bundle was assembled December 5 at 04:41 UTC. The November BLS figure was 113.5 thousand seasonally adjusted oil and gas extraction jobs. The December 2 U.S. petroleum release included the week ending November 27. The two spot histories available at verification covered through December 1. The international extract included production through July 2026 and annual consumption through 2025. The metadata records each file's source, vintage date, SHA-256 digest and period range. The weekly report normally comes out at 10:30 a.m. Eastern on Wednesday. EIA publishes holiday exceptions. Spot histories can update in batches. [Weekly release schedule](https://www.eia.gov/petroleum/supply/weekly/schedule.php) · [EIA international bulk file](https://www.eia.gov/opendata/bulk/INTL.zip)

Each current history can include corrections to earlier values. Its report date describes the file as a whole. Each observation retains a measurement period and an unknown publication timestamp. In a point-in-time study, apply the recorded receipt time to ordinary history snapshots. Subsequent refreshes can introduce new vintages of the same period. Missing observations and withheld values stay missing. Negative spot prices remain valid.

The bundle separately contains 735 observations from 147 dated Weekly Petroleum Status Reports. Each archive page supplies a week-ending date and a release date. Velo matches those dates against the current-week column of the issue's archived Table 4. It converts million barrels to thousand barrels and retains commercial crude, Cushing, SPR, total gasoline and distillate stocks. The bundled issues cover dates from September 2021 through July 2024, with gaps, plus the November 25, 2026 issue. The official archive provides additional issues. [WPSR archive](https://www.eia.gov/petroleum/supply/weekly/archive/) · [Example dated issue](https://www.eia.gov/petroleum/supply/weekly/archive/2026/2026_11_25/wpsr_2026_11_25.php)

For example, the November 25 issue gives 418.906 million barrels of U.S. commercial crude for the week ending November 20. The archive establishes the release day. Velo makes that value available for historical analysis from November 26 at 05:00 UTC. This conservative time falls after the Eastern release day year-round. If an archive file was modified later, the later time applies. If modification evidence is missing, the live adapter uses retrieval time and leaves historical availability unconfirmed. Intraday event studies require separately evidenced intraday release timestamps. [Original Table 4 CSV](https://www.eia.gov/petroleum/supply/weekly/archive/2026/2026_11_25/download/table4.csv)

## Calendar views

Velo exposes the native frequency and coarser views. Weekly buckets end Friday. Monthly and annual buckets use calendar ends.

- **Stocks** use the last observed balance in the bucket. Velo carries the observation's actual date with the result.
- **Spot prices** use the arithmetic mean of reported quote days. Holidays and missing quotes contribute zero observations.
- **Daily rates and utilization** use the mean weighted by covered calendar days. A weekly estimate covers seven days ending on its reported date. When a week crosses a month boundary, each month receives its share of covered days. Monthly rates contribute the actual number of days in their calendar month.
- **Monthly employment levels** use an equal-weighted mean of observed months for an annual view.
- **Coverage** travels with each aggregate. A partial period contains only observations available so far. A derived observation cannot be used before its necessary inputs were available. The units stay unchanged.

## Source access and reuse

EIA requests attribution with the publication date when its data is reproduced. The seed contains EIA stock and flow statistics. EIA's terms also identify third-party exceptions. The exact WTI and Brent series are tagged “Public Domain: Citation Requested” on FRED. EIA's petroleum spot-price source material references Refinitiv, an LSEG business. Velo retrieves the two benchmark histories directly from EIA for personal use on request and omits their values from the installer's redistributed seed. [EIA reuse terms](https://www.eia.gov/about/copyrights_reuse.php) · [EIA spot-price source](https://www.eia.gov/dnav/pet/TblDefs/pet_TD_SourceDesc_LSEG.htm) · [WTI listing](https://fred.stlouisfed.org/series/DCOILWTICO) · [Brent listing](https://fred.stlouisfed.org/series/DCOILBRENTEU)

FRED is a separate service. Its API uses a registered key, and the FRED terms cover service use, attribution and restrictions on third-party content. This module retrieves both benchmarks from EIA. The U.S. Census International Trade API answered the crude-oil HS 2709 import query with its “Missing Key” registration page; the module's weekly U.S. import and export measures come from EIA's U.S. petroleum report. JODI offers monthly country files and posts site copyright. Permission to redistribute those files in an installer was unconfirmed. The international production, consumption and export series in this release come from EIA's International Energy Statistics bulk file. That file identifies EIA as the source, and all twelve selected series carry a copyright field of “None.” [FRED terms](https://fred.stlouisfed.org/legal/) · [Census International Trade API](https://www.census.gov/data/developers/data-sets/international-trade.html) · [JODI Oil downloads](https://www.jodidata.org/oil/database/data-downloads.aspx) · [EIA Open Data](https://www.eia.gov/opendata/bulkfiles.php)

UN Comtrade is an additional candidate for trade reported by country, partner, commodity code and period. These customs records can carry a trade value, net weight or supplementary quantity. A dollar value or a shipment weight alone does not establish a barrel volume. A usable extension would need source-specific reuse permissions for the intended distribution, country and period coverage, commodity classification and a verified quantity unit. This release contains no UN Comtrade data. [UN Comtrade](https://comtradeplus.un.org/) · [UN terms of use](https://www.un.org/en/about-us/terms-of-use)

BLS designates its publications as public domain and requests appropriate attribution. Velo uses BLS's own payroll flat file and independently verified its series identity from the BLS CES catalog. Periods are calendar months, and revision timestamps for individual estimates are unknown in this extract. The agency's direct API was also verified to serve recent values without registration. [BLS public-domain policy](https://www.bls.gov/bls/linksite.htm) · [CES series catalog](https://download.bls.gov/pub/time.series/ce/ce.series) · [Source payroll file](https://download.bls.gov/pub/time.series/ce/ce.data.10a.MiningAndLogging.Employment)

## Optional FRED and ALFRED macro viewer

**This product uses the FRED® API but is not endorsed or certified by the Federal Reserve Bank of St. Louis.** By using Velo’s FRED feature, you agree to be bound by the FRED® API Terms of Use. FRED requires a registered personal key for each user and recommends a distinct key per application. Register the key for your personal Velo use. [FRED terms](https://fred.stlouisfed.org/legal/) · [Key registration](https://fredaccount.stlouisfed.org/apikeys) · [API key instructions](https://fred.stlouisfed.org/docs/api/api_key.html)

The viewer supports seven official-source series. The linked series pages identify them as “Public Domain: Citation Requested.” The original statistical agency and FRED appear with the selected dataset.

| Series | Original provider | FRED listing |
| --- | --- | --- |
| Oil and gas extraction industrial production | Federal Reserve Board | [IPG211S](https://fred.stlouisfed.org/series/IPG211S) |
| Total industrial production | Federal Reserve Board | [INDPRO](https://fred.stlouisfed.org/series/INDPRO) |
| Consumer price index, all urban consumers | BLS | [CPIAUCSL](https://fred.stlouisfed.org/series/CPIAUCSL) |
| Unemployment rate | BLS | [UNRATE](https://fred.stlouisfed.org/series/UNRATE) |
| Ten-year Treasury constant maturity yield | Federal Reserve Board | [DGS10](https://fred.stlouisfed.org/series/DGS10) |
| Effective federal funds rate | Federal Reserve Board | [FEDFUNDS](https://fred.stlouisfed.org/series/FEDFUNDS) |
| Nominal broad U.S. dollar index | Federal Reserve Board | [DTWEXBGS](https://fred.stlouisfed.org/series/DTWEXBGS) |

An explicit lookup makes up to two requests to FRED. One obtains metadata and units for the selected vintage, including changes in index bases. The other obtains up to 500 recent observations. For a historical ALFRED snapshot the same calendar date is supplied as both real-time boundaries. A snapshot time has day precision. Original observation dates and missing values are respected. An unavailable series/vintage or rejected key produces an error. The integration was checked against published documentation and mocked authenticated responses. A personal API key was unavailable for an authenticated live check. [Observation API](https://fred.stlouisfed.org/docs/api/fred/series_observations.html) · [Real-time periods](https://fred.stlouisfed.org/docs/api/fred/realtime_period.html)

FRED's general and API terms prohibit storing, caching, archiving or incorporating FRED content in a database. The terms also restrict use in software and AI training. This viewer presents its response in memory for that request and excludes the data from the installer, persistent history, scanner, AI and export. Direct-agency BLS payroll employment measures jobs; FRED's oil and gas industrial production index measures output. [FRED terms](https://fred.stlouisfed.org/legal/)

## Adapter and offline imports

The Python standard-library adapter lives in `fincept-qt/scripts/energy_intelligence/fundamentals.py`. Its entry points are available on Windows without installing data-science packages.

| Function | Output |
| --- | --- |
| `list_series()`, `get_series_metadata(id)` | Catalog, units, geography, original ID, provider URL, reuse terms, coverage and schedule |
| `seed_metadata()`, `seed_series(id)` | Offline seed receipt and source records, or chronological observations for one series |
| `fetch_series(id)` | Current published history on explicit refresh. All twelve international series share one bulk download through `fetch_group(id)`. The verified ZIP was approximately 25 MB. |
| `import_history(id, path)` | Locally saved EIA petroleum Navigator history HTML, the official `INTL.zip`, or the original BLS CES employment text file. The adapter checks the series identity, dates, units where supplied and schema. |
| `fetch_archive_inventory(release_date)`, `seed_archive_inventory()` | Dated archived Table 4 observations, archive evidence URLs, release date and conservative availability |
| `fred_catalog()`, `fred_snapshot(series_id, key, vintage_date=None)` | View-only FRED selection and ephemeral response. |
| `rollup(id, rows, frequency)` | Native or lower-frequency observations, with component counts and measurement dates on aggregates |

The petroleum history pages also link official XLS workbooks. Velo uses the equivalent HTML history table for standard-library parsing. A download failure is surfaced to the caller. Previously stored history remains available. During verification EIA served the actual histories, bulk file and dated archives over HTTP 200. Its edge later returned HTTP 403 for all EIA requests from the test environment. The worker ingestion, paired WTI/Brent spread, grouped international import and dated archive paths were then exercised using those original captured HTTP bodies. The offline seed remains usable if a refresh is denied. No account, credential or payment was used.
