"""Public source files for personal energy research and an optional in-memory FRED display."""

import calendar
import csv
import gzip
import io
import json
import math
import re
import zipfile
from collections import defaultdict
from datetime import UTC, date, datetime, time, timedelta
from email.utils import parsedate_to_datetime
from functools import lru_cache
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import urljoin
from urllib.request import Request, urlopen

BASE = "https://www.eia.gov"
TERMS = BASE + "/about/copyrights_reuse.php"
WPSR = BASE + "/petroleum/supply/weekly/"
INTL = BASE + "/opendata/bulk/INTL.zip"
ARCHIVE = WPSR + "archive/"
PROVIDER = "U.S. Energy Information Administration"
ROOT = Path(__file__).resolve().parent
MONTHS = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"]
MISSING = {"", "-", "--", "NA", "N/A", "W", "(s)"}
FREQUENCIES = ("daily", "weekly", "monthly", "annual")
HISTORY_LIMIT = 4_000_000
BULK_LIMIT = 48_000_000
OBSERVATION_FIELDS = ("series_id", "period", "value", "unit", "provider", "published_at", "frequency")
WEEKLY_RELEASE = "Weekly Petroleum Status Report, normally Wednesday 10:30 a.m. Eastern. Holiday exceptions apply."
PRICE_RELEASE = (
    "Business-day spot assessments, posted by EIA in batches; see the history page for release and next release."
)
STOCK = "thousand barrels"
RATE = "thousand barrels/day"


# Names and definitions refer to the EIA series; products supplied measure disappearance.
def _series(sid, label, code, unit, frequency, kind, description, geography="United States"):
    international = code.startswith("INTL.")
    spot = frequency == "daily"
    symbol = code.split(".")[1]
    url = INTL if international else f"{BASE}/dnav/pet/hist/LeafHandler.ashx?n=PET&s={symbol}&f={code.split('.')[-1]}"
    if spot:
        url = BASE + "/dnav/pet/hist/" + {"wti_spot": "RWTCd.htm", "brent_spot": "rbrted.htm"}[sid]
    return {
        "series_id": sid,
        "label": label,
        "name": label,
        "provider_series_id": code,
        "unit": unit,
        "provider": PROVIDER,
        "frequency": frequency,
        "kind": kind,
        "geography": geography,
        "description": description,
        "source_url": url,
        "terms_url": TERMS,
        "release_schedule": (
            "International Energy Statistics. Reporting lags vary by series and country."
            if international
            else PRICE_RELEASE
            if spot
            else WEEKLY_RELEASE
        ),
        "schedule_url": (
            BASE + "/international/data/world" if international else url if spot else WPSR + "schedule.php"
        ),
        "rights": (
            "EIA benchmark series; original spot assessments can have third-party rights. Personal refresh; "
            "the application distributes no price observations."
            if spot
            else "EIA data, with source and publication date attribution requested. Third-party exceptions apply."
        ),
        "seeded": not spot,
        "known_point_in_time": False,
    }


_CATALOG = {
    r["series_id"]: r
    for r in (
        _series(
            "wti_spot",
            "Cushing WTI spot price",
            "PET.RWTC.D",
            "USD/barrel",
            "daily",
            "price",
            "WTI spot price FOB at Cushing, Oklahoma.",
            "Cushing, Oklahoma",
        ),
        _series(
            "brent_spot",
            "Europe Brent spot price",
            "PET.RBRTE.D",
            "USD/barrel",
            "daily",
            "price",
            "Europe Brent spot price FOB.",
            "Europe",
        ),
        _series(
            "commercial_crude_stocks",
            "U.S. commercial crude oil stocks",
            "PET.WCESTUS1.W",
            STOCK,
            "weekly",
            "stock",
            "End-of-week stocks of crude oil excluding the Strategic Petroleum Reserve.",
        ),
        _series(
            "cushing_stocks",
            "Cushing crude oil stocks",
            "PET.W_EPC0_SAX_YCUOK_MBBL.W",
            STOCK,
            "weekly",
            "stock",
            "Ending commercial stocks at the WTI delivery hub.",
            "Cushing, Oklahoma",
        ),
        _series(
            "spr_stocks",
            "U.S. Strategic Petroleum Reserve",
            "PET.WCSSTUS1.W",
            STOCK,
            "weekly",
            "stock",
            "End-of-week crude oil held in the Strategic Petroleum Reserve.",
        ),
        _series(
            "gasoline_stocks",
            "U.S. total gasoline stocks",
            "PET.WGTSTUS1.W",
            STOCK,
            "weekly",
            "stock",
            "End-of-week stocks of total gasoline.",
        ),
        _series(
            "distillate_stocks",
            "U.S. distillate stocks",
            "PET.WDISTUS1.W",
            STOCK,
            "weekly",
            "stock",
            "End-of-week stocks of distillate fuel oil.",
        ),
        _series(
            "refinery_utilization",
            "U.S. refinery utilization",
            "PET.WPULEUS3.W",
            "%",
            "weekly",
            "ratio",
            "Percent utilization of U.S. refinery operable capacity.",
        ),
        _series(
            "crude_production",
            "U.S. crude oil production",
            "PET.WCRFPUS2.W",
            RATE,
            "weekly",
            "rate",
            "Average daily field production during the reporting week.",
        ),
        _series(
            "crude_imports",
            "U.S. crude oil imports",
            "PET.WCRIMUS2.W",
            RATE,
            "weekly",
            "rate",
            "Average daily U.S. imports of crude oil during the reporting week.",
        ),
        _series(
            "crude_exports",
            "U.S. crude oil exports",
            "PET.WCREXUS2.W",
            RATE,
            "weekly",
            "rate",
            "Average daily U.S. exports of crude oil during the reporting week.",
        ),
        _series(
            "refinery_inputs",
            "U.S. crude oil refinery inputs",
            "PET.WCRRIUS2.W",
            RATE,
            "weekly",
            "rate",
            "Average daily U.S. refiner net input of crude oil.",
        ),
        _series(
            "petroleum_products_supplied",
            "U.S. petroleum products supplied",
            "PET.WRPUPUS2.W",
            RATE,
            "weekly",
            "rate",
            "Product disappearance, a proxy for demand. It does not directly measure end-user consumption.",
        ),
        _series(
            "gasoline_products_supplied",
            "U.S. finished gasoline supplied",
            "PET.WGFUPUS2.W",
            RATE,
            "weekly",
            "rate",
            "Product supplied of finished motor gasoline, a gasoline demand proxy.",
        ),
        _series(
            "distillate_products_supplied",
            "U.S. distillate supplied",
            "PET.WDIUPUS2.W",
            RATE,
            "weekly",
            "rate",
            "Product supplied of distillate fuel oil, a distillate demand proxy.",
        ),
        _series(
            "world_crude_production",
            "World crude oil and lease condensate production",
            "INTL.57-1-WORL-TBPD.M",
            RATE,
            "monthly",
            "rate",
            "EIA's monthly world total for crude oil including lease condensate.",
            "World",
        ),
        _series(
            "world_liquids_production",
            "World petroleum and other liquids production",
            "INTL.53-1-WORL-TBPD.M",
            RATE,
            "monthly",
            "rate",
            "World supply of petroleum and other liquids, a broader measure than crude.",
            "World",
        ),
        _series(
            "world_liquids_consumption",
            "World petroleum and other liquids consumption",
            "INTL.5-2-WORL-TBPD.A",
            RATE,
            "annual",
            "rate",
            "Annual world consumption of petroleum and other liquids.",
            "World",
        ),
    )
}


# Use EIA's separate, published world aggregate and standard geography series codes.
# Some countries also have duplicate World Petroleum table (WPxx) codes in the bulk file.
_EXPORT_GEOGRAPHIES = (
    ("world", "World", "WORL", 2018),
    ("saudi_arabia", "Saudi Arabia", "SAU", 2018),
    ("russia", "Russia", "RUS", 2018),
    ("iraq", "Iraq", "IRQ", 2018),
    ("uae", "United Arab Emirates", "ARE", 2018),
    ("canada", "Canada", "CAN", 2020),
    ("norway", "Norway", "NOR", 2020),
    ("mexico", "Mexico", "MEX", 2020),
    ("brazil", "Brazil", "BRA", 2018),
)
for slug, geography, country_code, last_year in _EXPORT_GEOGRAPHIES:
    series_id = f"{slug}_crude_exports"
    _CATALOG[series_id] = _series(
        series_id,
        f"{geography} crude exports (archive through {last_year})",
        f"INTL.57-4-{country_code}-TBPD.A",
        RATE,
        "annual",
        "rate",
        "Crude oil including lease condensate exports. Annual average daily volume. "
        "The bundled EIA international export series was last updated in July 2021.",
        geography,
    )


BLS_CES = "https://download.bls.gov/pub/time.series/ce/ce.data.10a.MiningAndLogging.Employment"
_CATALOG["oil_gas_employment"] = {
    "series_id": "oil_gas_employment",
    "label": "U.S. oil and gas extraction employment",
    "name": "U.S. oil and gas extraction employment",
    "provider_series_id": "CES1021100001",
    "unit": "thousand jobs",
    "provider": "U.S. Bureau of Labor Statistics",
    "frequency": "monthly",
    "kind": "monthly level",
    "geography": "United States",
    "description": "Seasonally adjusted payroll employment in oil and gas extraction.",
    "source_url": BLS_CES,
    "terms_url": "https://www.bls.gov/bls/linksite.htm",
    "release_schedule": "Monthly Employment Situation report, with subsequent CES revisions.",
    "schedule_url": "https://www.bls.gov/schedule/news_release/empsit.htm",
    "rights": "BLS public-domain series. Attribute the U.S. Bureau of Labor Statistics.",
    "seeded": True,
    "known_point_in_time": False,
}


def list_series():
    """Return independent dictionaries suitable for a chart picker."""
    return [get_series_metadata(key) for key in _CATALOG]


def get_series_metadata(series_id):
    meta = _CATALOG[series_id].copy()
    evidence = _seed()["series"].get(series_id, {}).get("meta", {})
    meta.update(
        history_start=evidence.get("upstream_start"),
        history_end=evidence.get("upstream_end"),
        source_asof=evidence.get("source_asof"),
        snapshot_asof=_seed()["retrieved_at"],
        status="Bundled history and on-demand EIA refresh" if meta["seeded"] else "Personal on-demand EIA refresh",
    )
    return meta


def _read(url, limit):
    req = Request(url, headers={"User-Agent": "Velo-Terminal/energy-research (personal EIA history)"})
    with urlopen(req, timeout=35) as response:
        data = response.read(limit + 1)
        if len(data) > limit:
            raise ValueError("EIA response exceeds the supported size.")
        return data, response.headers.get("Last-Modified")


def _value(text):
    if text is None or str(text).strip() in MISSING:
        return None
    if isinstance(text, bool):
        raise TypeError("Boolean observation")
    value = float(str(text).strip().replace(",", ""))
    if not math.isfinite(value):
        raise ValueError("Nonfinite observation")
    return value


def _observation(spec, period, value):
    return {
        "series_id": spec["series_id"],
        "period": period.isoformat(),
        "value": value,
        "unit": spec["unit"],
        "provider": spec["provider"],
        "published_at": None,
        "frequency": spec["frequency"],
    }


def _insert(values, period, value):
    if value is None:
        return
    if period in values and values[period] != value:
        raise ValueError(f"Conflicting observations in a single EIA file for {period}")
    values[period] = value


class _HistoryPage(HTMLParser):
    """Read just the EIA history rows and the identity of the linked Excel workbook."""

    def __init__(self):
        super().__init__()
        self.rows = []
        self.row = None
        self.cell = None
        self.workbooks = set()
        self.release_date = None

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if tag == "a":
            href = attrs.get("href", "")
            if "/hist_xls/" in href.lower():
                self.workbooks.add(href.rsplit("/", 1)[-1].lower())
        elif tag == "tr":
            self.row = []
        elif tag == "td":
            self.cell = [attrs.get("class", ""), ""]

    def handle_data(self, data):
        if self.cell is not None:
            self.cell[1] += data

    def handle_endtag(self, tag):
        if tag == "td" and self.cell is not None:
            cell_class, text = self.cell
            text = " ".join(text.split())
            if self.row is not None:
                self.row.append((cell_class, text))
            match = re.fullmatch(r"Release Date:\s*(\d+/\d+/\d{4})", text)
            if match:
                self.release_date = datetime.strptime(match[1], "%m/%d/%Y").date()
            self.cell = None
        elif tag == "tr" and self.row is not None:
            if self.row and self.row[0][0] == "B6":
                self.rows.append(self.row)
            self.row = None


def _daily_row(cells):
    label = re.fullmatch(r"(\d{4}) ([A-Z][a-z]{2})-\s*(\d+) to ([A-Z][a-z]{2})-\s*(\d+)", cells[0][1])
    if not label or [c for c, _ in cells[1:]] != ["B3"] * 5:
        raise ValueError("Unrecognized EIA daily history layout")
    start = date(int(label[1]), MONTHS.index(label[2]) + 1, int(label[3]))
    end = start + timedelta(days=4)
    if start.weekday() != 0 or (end.month, end.day) != (MONTHS.index(label[4]) + 1, int(label[5])):
        raise ValueError("EIA daily row has inconsistent dates")
    return [(start + timedelta(days=i), _value(value)) for i, (_, value) in enumerate(cells[1:])]


def _weekly_row(cells):
    label = re.fullmatch(r"(\d{4})-([A-Z][a-z]{2})", cells[0][1])
    if not label or [c for c, _ in cells[1:]] != ["B5", "B3"] * 5:
        raise ValueError("Unrecognized EIA weekly history layout")
    result = []
    for i in range(1, len(cells), 2):
        day = cells[i][1]
        value = _value(cells[i + 1][1])
        if not day:
            if value is not None:
                raise ValueError("Weekly observation lacks an end date")
            continue
        month, end_day = map(int, day.split("/"))
        if month != MONTHS.index(label[2]) + 1:
            raise ValueError("Inconsistent month in EIA weekly history")
        result.append((date(int(label[1]), month, end_day), value))
    return result


def _history(spec, body):
    page = _HistoryPage()
    page.feed(body.decode("utf-8-sig", errors="strict"))
    page.close()
    _, symbol, freq = spec["provider_series_id"].split(".")
    if f"{symbol}{freq}.xls".lower() not in page.workbooks or not page.rows:
        raise ValueError("EIA returned an unrecognized page or a different petroleum series")
    values = {}
    parse = _daily_row if freq == "D" else _weekly_row
    for row in page.rows:
        for period, value in parse(row):
            _insert(values, period, value)
    if not values:
        raise ValueError("EIA returned no numeric observations")
    return [_observation(spec, d, v) for d, v in sorted(values.items())], page.release_date


def _intl_records(source):
    targets = {s["provider_series_id"]: s for s in _CATALOG.values() if s["source_url"] == INTL}
    records = {}
    target_codes = tuple(code.encode() for code in targets)
    with zipfile.ZipFile(source) as archive:
        info = archive.getinfo("INTL.txt")
        if info.file_size > 350_000_000:
            raise ValueError("Invalid EIA International bulk archive size")
        with archive.open(info) as f:
            for line in f:
                # Every record in the EIA bulk format has its series_id before the data array.
                if not any(code in line[:256] for code in target_codes):
                    continue
                obj = json.loads(line)
                spec = targets.get(obj.get("series_id"))
                if spec is None:
                    continue
                if obj.get("units") != "thousand barrels per day" or obj.get("f") != spec["provider_series_id"][-1]:
                    raise ValueError("EIA changed the units or frequency of an international series")
                values = {}
                for month, raw in obj["data"]:
                    period = (
                        date(int(month), 12, 31)
                        if spec["frequency"] == "annual"
                        else _month_end(int(month[:4]), int(month[4:]))
                    )
                    _insert(values, period, _value(raw))
                if not values:
                    raise ValueError("Empty EIA International history")
                records[spec["series_id"]] = (
                    [_observation(spec, d, v) for d, v in sorted(values.items())],
                    obj.get("last_updated"),
                )
    if set(records) != {s["series_id"] for s in targets.values()}:
        raise ValueError("The expected EIA International series were absent")
    return records


@lru_cache(maxsize=1)
def _fetch_international(hour):
    blob, _ = _read(INTL, BULK_LIMIT)
    return _intl_records(io.BytesIO(blob))


def _bls_ces(spec, raw):
    rows = csv.reader(io.StringIO(raw.decode("utf-8-sig")), delimiter="\t")
    if [k.strip() for k in next(rows, [])][:4] != ["series_id", "year", "period", "value"]:
        raise ValueError("Unrecognized BLS CES history")
    points = {}
    for row in rows:
        if not row or row[0].strip() != spec["provider_series_id"]:
            continue
        if not re.fullmatch(r"M(?:0[1-9]|1[0-2])", row[2].strip()):
            continue  # M13, where supplied, is a separate annual statistic.
        period = _month_end(int(row[1]), int(row[2].strip()[1:]))
        _insert(points, period, _value(row[3]))
    if not points:
        raise ValueError("The BLS file has no observations for the selected CES series")
    return [_observation(spec, d, v) for d, v in sorted(points.items())]


def fetch_series(series_id):
    """Fetch published current-vintage history on demand. No key or account is used."""
    spec = _CATALOG[series_id]
    if spec["source_url"] == INTL:
        data, _ = _fetch_international(int(datetime.now(UTC).timestamp()) // 3600)[series_id]
        return [r.copy() for r in data]
    raw, _ = _read(spec["source_url"], HISTORY_LIMIT)
    return _bls_ces(spec, raw) if spec["source_url"] == BLS_CES else _history(spec, raw)[0]


def fetch_group(series_id):
    """One network file, all chart series it contains, for a single persistent-store refresh."""
    if _CATALOG[series_id]["source_url"] != INTL:
        return {series_id: fetch_series(series_id)}
    hour = int(datetime.now(UTC).timestamp()) // 3600
    return {sid: [row.copy() for row in data] for sid, (data, _) in _fetch_international(hour).items()}


def import_history(series_id, path):
    """Import a saved official EIA history HTML or an INTL.zip without any network access."""
    spec = _CATALOG[series_id]
    file = Path(path)
    size_limit = BULK_LIMIT if spec["source_url"] == INTL else HISTORY_LIMIT
    if file.stat().st_size > size_limit:
        raise ValueError("Local EIA source exceeds the supported size")
    if spec["source_url"] == INTL:
        return _intl_records(file)[series_id][0]
    raw = file.read_bytes()
    return _bls_ces(spec, raw) if spec["source_url"] == BLS_CES else _history(spec, raw)[0]


def _month_end(year, month):
    return date(year, month, calendar.monthrange(year, month)[1])


@lru_cache(maxsize=1)
def _seed():
    with gzip.open(ROOT / "fundamentals_seed.json.gz", "rt", encoding="utf-8") as handle:
        return json.load(handle)


def seed_metadata():
    """Return receipt time and series-by-series source, release date, period range and count."""
    return {
        "retrieved_at": _seed()["retrieved_at"],
        "series": {k: v["meta"].copy() for k, v in _seed()["series"].items()},
    }


def seed_series(series_id):
    spec = _CATALOG[series_id]
    items = _seed()["series"].get(series_id, {}).get("points", [])
    return [_observation(spec, date.fromisoformat(d), v) for d, v in items]


def _bucket_end(day, frequency):
    if frequency == "weekly":
        # Friday labels match the end of EIA's Saturday-through-Friday petroleum reporting week.
        return day + timedelta(days=(4 - day.weekday()) % 7)
    return _month_end(day.year, day.month) if frequency == "monthly" else date(day.year, 12, 31)


def rollup(series_id, rows, frequency):
    """Aggregate published observations without upsampling or inventing missing values.

    Stock = last observed balance in the bucket. Price = mean of observed quote days.
    Rate/ratio = calendar-day-weighted mean over covered days, including split EIA weeks.
    Native units are retained. Source coverage and cutoff dates travel with derived rows.
    """
    spec = _CATALOG[series_id]
    native = spec["frequency"]
    if frequency not in FREQUENCIES or FREQUENCIES.index(frequency) < FREQUENCIES.index(native):
        raise ValueError(f"{native} data cannot be resolved at {frequency} frequency")
    points = {}
    for row in rows:
        if row["series_id"] != series_id or row["unit"] != spec["unit"] or row["frequency"] != native:
            raise ValueError("Cannot combine series, units or frequencies in a rollup")
        day = date.fromisoformat(row["period"])
        value = _value(row["value"])
        if value is not None:
            if day in points and points[day] != row:
                raise ValueError("Choose one vintage per period before rolling up")
            points[day] = dict(row)
    if frequency == native:
        return [r for _, r in sorted(points.items())]
    buckets = defaultdict(list)
    for day, row in sorted(points.items()):
        if spec["kind"] in {"stock", "price", "monthly level"} or native == "daily":
            start = day
        elif native == "weekly":
            start = day - timedelta(days=6)
        else:
            start = day.replace(day=1)
        while start <= day:
            end = _bucket_end(start, frequency)
            covered_until = min(end, day)
            buckets[end].append((row, (covered_until - start).days + 1))
            start = covered_until + timedelta(days=1)
    output = []
    for period, parts in sorted(buckets.items()):
        source_end = parts[-1][0]["period"]
        weight = sum(n for _, n in parts)
        value = (
            float(parts[-1][0]["value"])
            if spec["kind"] == "stock"
            else sum(float(row["value"]) * n for row, n in parts) / weight
        )
        result = _observation(spec, period, value)
        relevant = parts[-1:] if spec["kind"] == "stock" else parts
        for field in ("published_at", "available_at"):
            values = [r.get(field) for r, _ in relevant]
            if all(values):
                # Normalize offsets before comparison, even for user-imported vintage rows.
                times = [datetime.fromisoformat(v) for v in values]
                if any(stamp.tzinfo is None for stamp in times):
                    raise ValueError("Availability must include a time zone")
                result[field] = _utc(max(times))
        result.update(
            frequency=frequency,
            source_observations=len(parts),
            weight=weight,
            first_observation=parts[0][0]["period"],
            last_observation=source_end,
            aggregation={
                "stock": "last observation",
                "price": "mean reported prices",
                "monthly level": "mean observed monthly levels",
            }.get(spec["kind"], "covered calendar-day weighted mean"),
        )
        output.append(result)
    return output


_ARCHIVE_LABELS = {
    "Commercial (Excluding SPR)": "commercial_crude_stocks",
    "Cushing": "cushing_stocks",
    "SPR": "spr_stocks",
    "Total Motor Gasoline": "gasoline_stocks",
    "Distillate Fuel Oil": "distillate_stocks",
}


def _utc(stamp):
    return stamp.astimezone(UTC).isoformat(timespec="seconds").replace("+00:00", "Z")


def _archive_page_url(release):
    day = release.strftime("%Y_%m_%d")
    return f"{ARCHIVE}{release.year}/{day}/wpsr_{day}.php"


def _us_date(text):
    month, day, year = text.split()
    return date(int(year), MONTHS.index(month[:3]) + 1, int(day.strip(",")))


def _archive_page(release, page):
    from html import unescape

    markup = page.decode("utf-8", errors="replace")
    text = " ".join(unescape(re.sub(r"<[^>]+>", " ", markup)).split())
    label = r"([A-Za-z]+ \d{1,2}, \d{4})"
    match = re.search(r"Data for week ending " + label + r"\s*\|\s*Release Date:\s*" + label, text, re.IGNORECASE)
    file = re.search(r"""href=["']((?:csv|download)/table4\.csv)["']""", markup, re.IGNORECASE)
    if not match or not file or _us_date(match[2]) != release:
        raise ValueError("This date has no recognized EIA Weekly Petroleum Status Report archive")
    period = _us_date(match[1])
    if not 0 < (release - period).days <= 14:
        raise ValueError("Inconsistent reporting week in EIA archive page")
    return period, urljoin(_archive_page_url(release), file[1])


def _archive_records(release, period, url, source, modified, retrieved_at):
    rows = csv.reader(io.StringIO(source.decode("utf-8-sig")))
    header = next(rows)
    if header[0] != "STUB_1" or datetime.strptime(header[1], "%m/%d/%y").date() != period:
        raise ValueError("The archived CSV has a different reporting week or schema")
    # The archive establishes a date, not a minute. 05:00 UTC on the following day
    # is at or after the end of that Eastern calendar date, in both winter and summer.
    available = datetime.combine(release + timedelta(days=1), time(5), tzinfo=UTC)
    last_modified = parsedate_to_datetime(modified) if modified else None
    # A later replacement can be used only after the modification. Without a modification
    # boundary use our own receipt as the availability of this particular file's values.
    available = max(available, last_modified or retrieved_at)
    found = {}
    for cols in rows:
        if not cols or cols[0] not in _ARCHIVE_LABELS:
            continue
        sid = _ARCHIVE_LABELS[cols[0]]
        if sid in found:
            raise ValueError("Duplicate stock measure in archived EIA Table 4")
        value = _value(cols[1])
        if value is None:
            continue
        obs = _observation(_CATALOG[sid], period, round(value * 1000, 6))  # Table 4 uses million barrels.
        obs.update(
            available_at=_utc(available),
            release_date=release.isoformat(),
            known_point_in_time=last_modified is not None,
            source_url=url,
            archive_page=_archive_page_url(release),
            provider_last_modified=_utc(last_modified) if last_modified else None,
        )
        found[sid] = obs
    if "commercial_crude_stocks" not in found:
        raise ValueError("No commercial crude inventory observation in archived Table 4")
    return list(found.values())


def fetch_archive_inventory(release_date):
    """Fetch the current-week column of archived EIA Table 4 for an actual WPSR release date."""
    release = date.fromisoformat(release_date) if isinstance(release_date, str) else release_date
    if not isinstance(release, date) or release > datetime.now(UTC).date():
        raise ValueError("Choose a past or current WPSR release date")
    page, _ = _read(_archive_page_url(release), HISTORY_LIMIT)
    period, url = _archive_page(release, page)
    csv_file, modified = _read(url, 128_000)
    return _archive_records(release, period, url, csv_file, modified, datetime.now(UTC))


def seed_archive_inventory():
    """Return verified archived report rows with conservative historical availability."""
    result = []
    for entry in _seed()["archives"]:
        for sid, value in entry["values"].items():
            obs = _observation(_CATALOG[sid], date.fromisoformat(entry["period"]), value)
            obs.update({k: v for k, v in entry.items() if k not in {"values", "period"}})
            result.append(obs)
    return result


FRED_TERMS = "https://fred.stlouisfed.org/legal/"
FRED_NOTICE = (
    "This product uses the FRED® API but is not endorsed or certified by the Federal Reserve Bank of St. Louis."
)
FRED_AGREEMENT = "By using Velo’s FRED feature, you agree to be bound by the FRED® API Terms of Use."
FRED_BOARD = "Board of Governors of the Federal Reserve System (US)"
FRED_BLS = "U.S. Bureau of Labor Statistics"
_FRED_SERIES = {
    "IPG211S": ("Industrial production: oil and gas extraction", FRED_BOARD),
    "INDPRO": ("Industrial production: total index", FRED_BOARD),
    "CPIAUCSL": ("Consumer price index: all urban consumers", FRED_BLS),
    "UNRATE": ("Unemployment rate", FRED_BLS),
    "DGS10": ("10-year Treasury constant maturity yield", FRED_BOARD),
    "FEDFUNDS": ("Effective federal funds rate", FRED_BOARD),
    "DTWEXBGS": ("Nominal broad U.S. dollar index", FRED_BOARD),
}


def fred_catalog():
    """Verified series identities only. No FRED observations are stored or bundled."""
    return [
        {
            "series_id": sid,
            "name": label,
            "label": label,
            "provider": provider,
            "source_url": f"https://fred.stlouisfed.org/series/{sid}",
            "terms_url": FRED_TERMS,
        }
        for sid, (label, provider) in _FRED_SERIES.items()
    ]


def _fred_request(operation, params):
    from urllib.error import HTTPError, URLError
    from urllib.parse import urlencode
    from urllib.request import HTTPRedirectHandler, build_opener

    class NoRedirect(HTTPRedirectHandler):
        def redirect_request(self, req, fp, code, msg, headers, newurl):
            return None

    # FRED requires api_key in the query. The URL and response errors must never be logged or returned.
    request = Request(
        "https://api.stlouisfed.org/fred/" + operation + "?" + urlencode(params),
        headers={
            "User-Agent": "Velo-Terminal/FRED-personal-view",
            "Accept": "application/json",
            "Cache-Control": "no-store",
        },
    )
    try:
        with build_opener(NoRedirect()).open(request, timeout=20) as resp:
            raw = resp.read(1_500_001)
            if len(raw) > 1_500_000:
                raise ValueError("FRED response exceeds the display limit.")
    except HTTPError as e:
        reason = {
            400: "Check the API key, series and vintage date.",
            401: "Check your personal API key.",
            403: "This key or request was denied.",
            429: "Wait before trying again.",
        }.get(e.code, "Try again later.")
        raise ValueError(f"FRED returned HTTP {e.code}. {reason}") from None
    except (URLError, TimeoutError, OSError):
        raise ValueError("FRED could not be reached.") from None
    try:
        data = json.loads(raw)
    except (ValueError, UnicodeDecodeError):
        raise ValueError("FRED returned an unreadable response.") from None
    if not isinstance(data, dict) or "error_code" in data:
        raise ValueError("FRED rejected this request. Check your key and selection.")
    return data


def fred_snapshot(series_id, key, vintage_date=None):
    """Two explicit GETs for a transient FRED/ALFRED display. Never call from the local store."""
    series_id = str(series_id).strip().upper()
    if series_id not in _FRED_SERIES:
        raise ValueError("Select one of the supported FRED series.")
    if not isinstance(key, str) or not re.fullmatch(r"[a-z0-9]{32}", key.strip()):
        raise ValueError("Enter your personal 32-character lowercase FRED API key.")
    current = datetime.now(UTC).date()
    as_of = None
    if vintage_date:
        try:
            as_of = date.fromisoformat(str(vintage_date))
        except ValueError:
            raise ValueError("The ALFRED vintage must be a calendar date in YYYY-MM-DD form.") from None
        if as_of > current or as_of < date(1776, 7, 4):
            raise ValueError("The selected ALFRED vintage date is outside the supported range.")
    args = {"series_id": series_id, "api_key": key.strip(), "file_type": "json"}
    if as_of is not None:
        args.update(realtime_start=as_of.isoformat(), realtime_end=as_of.isoformat())
    info = _fred_request("series", args).get("seriess")
    if not isinstance(info, list) or len(info) != 1 or info[0].get("id") != series_id:
        raise ValueError("FRED has no series metadata for the selected vintage.")
    fields = info[0]
    required = ("title", "units", "frequency", "seasonal_adjustment")
    if not all(isinstance(fields.get(k), str) and fields[k] for k in required):
        raise ValueError("FRED did not identify the series' units, frequency or adjustment.")
    source = _FRED_SERIES[series_id][1]
    meta = {
        "series_id": series_id,
        "name": fields["title"],
        "label": fields["title"],
        "unit": fields["units"],
        "provider": source,
        "frequency": fields["frequency"].lower(),
        "adjustment": fields["seasonal_adjustment"],
        "source_url": f"https://fred.stlouisfed.org/series/{series_id}",
        "terms_url": FRED_TERMS,
        "credit": f"{source}, retrieved from FRED®, Federal Reserve Bank of St. Louis.",
    }
    # Bound volume for this individual view, return the latest 500 source periods in chronological order.
    args.update(sort_order="desc", limit="500", observation_end=(as_of or current).isoformat())
    data = _fred_request("series/observations", args).get("observations")
    if not isinstance(data, list) or len(data) > 500:
        raise ValueError("FRED observations had an unexpected shape.")
    points = {}
    for record in data:
        period = date.fromisoformat(record["date"])
        if period > (as_of or current):
            raise ValueError("FRED returned a period later than the requested view.")
        if record["value"] != ".":
            _insert(points, period, _value(record["value"]))
    return {
        "metadata": meta,
        "rows": [_observation(meta, day, val) for day, val in sorted(points.items())],
        "status": (
            "ALFRED snapshot for the selected calendar date. Intraday publication times are unknown."
            if as_of
            else "Current FRED snapshot. Earlier observations can be revised."
        ),
        "as_of": as_of.isoformat() if as_of else None,
        "notice": FRED_NOTICE,
        "terms_url": FRED_TERMS,
    }
