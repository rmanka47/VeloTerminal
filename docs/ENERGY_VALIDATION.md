# Energy Intelligence validation

## Historical source checks

The native maritime pages were exercised with the same JSON snapshots produced by the production archive worker. Both bundled archives opened locally through the regional source picker.

| Archive | Observed result |
| --- | --- |
| NOAA / USCG, Texas coast, January 1, 2023 | 2,210 accepted position reports, 40 mapped tankers, 360 selectable playback times and four port-day records. Selecting a vessel displayed its reported speed, course, time and continuous track. Filtering to the US Gulf export region retained the covered Texas ports. |
| Fintraffic Portnet, Sköldvik, May 1, 2025 | Four arrivals and seven departures across ten identified tankers. The two paired voyages connected Kokkola and Pori to Sköldvik. Both arrival records reported cargo aboard. The source left commodity and quantity unspecified. |
| Local custody-document test | A clearly synthetic loading record with 4,000 bbl and stated bounds of 3,990–4,010 bbl appeared in Cargo evidence with its method and document reference. The document omitted actual sailing and arrival times. Completed voyages remained empty. Reopening the saved evidence restored the record. |

The tests also exercised marker clustering, density mode, region and vessel searches, playback, source-reported event provenance and distinct vessel counting when a source supplied an IMO identifier alone. The Texas and Finnish examples have different footprints and observation periods. [Maritime source coverage and reproduction](ENERGY_MARITIME.md)

## Large archive imports

The production Python importer read two generated gzip CSVs and wrote each to a fresh, temporary SQLite database. The inputs contained fictional class-A tankers, one report per vessel per minute, unique MMSIs and predictable positions. Each file listed vessels in loop order within each UTC minute, beginning February 3, 2020. Vessel and fix limits therefore exercised different code paths.

| Generated input | Source rows scanned | Positions and vessels in SQLite | Vessels and fixes sent to Qt | Import wall time | Local snapshot reload |
| --- | ---: | ---: | ---: | ---: | ---: |
| 2,500 vessels × 12 minutes, 30,000 rows | 30,000 | 6,000 positions, 500 vessels | 100 vessels, 1,200 fixes | 1.88 s | 10 ms |
| 300 vessels × 250 minutes, 75,000 rows | 60,000 | 60,000 positions, 300 vessels | 100 vessels, 10,000 fixes | 5.04 s | 26 ms |

Both results marked coverage partial. A database query verified the number of saved positions and distinct vessels. Reopening the active snapshot reproduced the import result. The serialized snapshots measured 278,754 and 1,877,257 bytes, respectively. Peak process memory in the two-case run was approximately 85 MiB.

The measurement covered decompression, parsing, validation, historical summaries and database persistence. Fixture generation ran before the clock started. The benchmark used Python 3.12.14 on a shared Linux x86-64 worker with a four-CPU execution quota. Each import ran once. Reproduction uses `energy_intelligence.maritime.maritime_command(db, "maritime_import", {"path": csv_path})`, followed by `maritime_command(db, "maritime", {})` on the same database. [Import format, limits and evidence rules](ENERGY_MARITIME.md)

## Map and playback rendering

The probe instantiated the production Qt 6.8.3 maritime widget, passed in an archive snapshot, and rendered the bundled Natural Earth map offscreen. After the map was ready it changed the playback slider 20 times and captured the complete widget after each change. The first two cases ran three times at 1,100 × 710. Frame times include synchronous UI updates and image capture. Map-tile preparation runs separately.

| Input presented to the widget | Mapped / listed | Apply snapshot | Median playback update and capture | Highest run p95 |
| --- | ---: | ---: | ---: | ---: |
| Broad-fleet importer output, 1,200 fixes | 100 / 100 | 6–17 ms | 11–14 ms | 34 ms |
| Dense importer output, 10,000 fixes | 100 / 100 | 34–75 ms | 12–17 ms | 54 ms |
| Test-only oversized snapshot, 2,500 vessels sent directly to Qt | 2,000 / 250 | 122 ms | 33 ms | 58 ms |
| Installed Texas archive at 390 × 844 | 40 / 40 | 9 ms | 9 ms | 28 ms |

The oversized test replicated archived test positions with distinct fictional vessel identifiers to exercise Qt's independent display limits. The normal importer caps the returned vessel list at 100. Charts retain each ship's last reported fix at the selected time, and the slider exposes up to 360 distinct observation times. Timing varies with machine load and display hardware.

## Narrow-width checks

Global Tanker Tracker, Port Intelligence and Shipping Analytics were opened in a naturally resizable **390 × 844** Qt window. The pane reported a 307 px minimum width. The source buttons, region filter and chart controls fit the window, the map occupied its full width, and the data tables offered horizontal scrolling for additional columns. The test inspected widget bounds and minimum control sizes, and captured each page. The initial 556 px minimum led to a small-screen toolbar reflow before this final check.

The research desk was separately rendered at **390 × 700**. Its controls wrapped, and the test exercised direction, UTC cutoff, fee and options settings, alert retention, and the clear-on-navigation behavior of temporary FRED data through a simulated UI transport. These are narrow desktop layout checks. Phone previews are viewable images of Velo's Windows interface.

## Data ingestion and research replay

The worker was exercised from an empty SQLite profile. It imported official EIA WTI and Brent history files retrieved during validation, returned 8,449 common dates for the WTI-minus-Brent spread, retained dated EIA release records, and produced all five requested event horizons. EIA subsequently returned HTTP 403 from the validation host. Velo records the failure, imposes a provider-wide cooldown, and keeps the last successful observations. Imports of original public-agency files remain available during an outage.

A historical test using commercial crude inventory changes and WTI spot found no statistically significant effect after multiple-testing correction. The experiment used a partial release archive. Its result and sample size depend on the cutoff, transformation, threshold and market history. The model marks WTI spot as a reference instrument. Authenticated FRED, Alpha Vantage and Unusual Whales calls require an operator credential. Offline tests validate their response handling. The options replay was exercised with explicitly fictional test quotes. No real-money trading or paid API call was part of validation.

The source includes offline tests for schema upgrades, idempotent and atomic writes, concurrent refresh leases, revision ordering, source identity, shared rate limits, availability bounds, alert deduplication and retention, and failure recovery. Run the suite from the repository root with `python -B -m unittest discover -s fincept-qt/scripts/energy_intelligence -p "test_*.py"`.
