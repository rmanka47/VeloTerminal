"""Read and index the Velo SPY point-in-time interchange. All clocks are offset-aware."""

import json
import math
import re
from bisect import bisect_right
from collections import defaultdict
from datetime import date, datetime, timedelta, timezone
from importlib.util import module_from_spec, spec_from_file_location
from pathlib import Path

# Reuse the terminal's NYSE schedule without importing the strategy-engine SDK.
_spec = spec_from_file_location(
    "velo_cash_schedule", Path(__file__).resolve().parents[1] / "strategies/fincept_engine/market_calendar.py"
)
calendar = module_from_spec(_spec)
_spec.loader.exec_module(calendar)
UTC = timezone.utc
SCHEMA = "velo.spy-session/1"
FILE_LIMIT = 16 * 1024 * 1024
ROW_LIMIT = 75000
FIELDS = ("iv", "delta", "gamma", "vega", "theta", "rho", "open_interest")
CONTRACT = re.compile(r"(SPY[0-9]?)[ ]*(\d{6})([CP])(\d{8})")


def stamp(value):
    if not isinstance(value, str):
        raise ValueError("Supply ISO timestamps with a numeric UTC offset or Z.")
    precise = re.fullmatch(r"(\d{4}-\d\d-\d\d[T ]\d\d:\d\d:\d\d)(?:\.(\d{1,9}))?(Z|[+-]\d\d:\d\d)", value)
    if not precise:
        raise ValueError("Supply an ISO timestamp with seconds and a UTC offset or Z.")
    # Python truncates nanoseconds. A timestamp one nanosecond AFTER a
    # decision must never become eligible at the decision. Round to the
    # next microsecond and reject any resulting contradictory snapshots.
    fraction = precise[2] or ""
    try:
        t = datetime.fromisoformat(value.replace("Z", "+00:00"))
        if fraction[6:].strip("0"):
            t += timedelta(microseconds=1)
    except (ValueError, OverflowError) as exc:
        raise ValueError("Invalid ISO timestamp.") from exc
    if t.tzinfo is None:
        raise ValueError("Ambiguous timestamp; include its UTC offset.")
    return t.astimezone(UTC)


def utc(t):
    return t.isoformat().replace("+00:00", "Z")


def number(value, *, nonnegative=False):
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        raise ValueError("Expected a finite JSON number.")
    if abs(value) > 1e15 or (nonnegative and value < 0):
        raise ValueError("Numeric value outside the supported range.")
    return value


def size(value):
    value = number(value, nonnegative=True)
    if int(value) != value:
        raise ValueError("Sizes count whole shares or contracts.")
    return int(value)


def label(value, limit):
    if not isinstance(value, str) or not value.strip() or len(value) > limit or not value.isprintable():
        raise ValueError("Missing or invalid text field.")
    return value.strip()


def check_keys(row, allowed):
    if not isinstance(row, dict) or set(row) - set(allowed):
        raise ValueError("Unexpected field in replay input. See the Velo SPY session schema.")


def local_zone(day):
    # Sessions occur on weekdays. Both post-2007 US DST transitions occur on a
    # Sunday, so a session has one fixed offset, including on embedded Windows Python.
    first = calendar.nth_weekday(day.year, 3, calendar.SUNDAY, 2)
    last = calendar.nth_weekday(day.year, 11, calendar.SUNDAY, 1)
    return timezone(timedelta(hours=-4 if first <= day < last else -5))


def session_times(day):
    if day.year < 2007 or not calendar.is_trading_day(day):
        raise ValueError("Session outside the supported post-2007 NYSE cash calendar.")
    zone = local_zone(day)
    return tuple(
        datetime.combine(day, t, zone).astimezone(UTC)
        for t in (calendar.MARKET_OPEN, calendar.market_close_time(day))
    )


class Timeline:
    """Latest observation received by a decision. A late old tick cannot erase a newer one."""

    def __init__(self, rows):
        self.times = []
        self.rows = []
        latest = None
        seen = {}
        for row in sorted(rows, key=lambda r: (r["known"], r["time"])):
            key = row["time"], row["known"]
            if key in seen and seen[key] != row:
                raise ValueError("Conflicting observations with identical instrument and timestamps.")
            seen[key] = row
            if latest is None or row["time"] >= latest["time"]:
                latest = row
                self.times.append(row["known"])
                self.rows.append(row)

    def at(self, decision):
        index = bisect_right(self.times, decision)
        return self.rows[index - 1] if index else None


class Session:
    def __init__(self, raw, contracts):
        check_keys(raw, ("date", "spots", "quotes", "prints", "flow", "flow_coverage", "analytics"))
        self.day = date.fromisoformat(raw["date"])
        self.open, self.close = session_times(self.day)
        if self.close > datetime.now(UTC):
            raise ValueError("Only completed sessions can enter historical replay.")
        for key in ("spots", "quotes", "prints", "flow", "flow_coverage", "analytics"):
            if not isinstance(raw.get(key, []), list):
                raise ValueError("Session data must be arrays.")
        self.counts = {
            k: len(raw.get(k, []))
            for k in ("spots", "quotes", "prints", "flow", "flow_coverage", "analytics")
        }
        self.spots = Timeline(self.observation(r, ("price",), ("price",)) for r in raw["spots"])
        quotes = defaultdict(list)
        for r in raw["quotes"]:
            q = self.observation(r, ("contract", "bid", "ask", "bid_size", "ask_size"), ())
            symbol = self.contract(r, contracts)
            # Preserve bad/one-sided quotes in sequence. The simulator must see
            # the latest invalidation instead of falling back to an older quote.
            for col in ("bid", "ask", "bid_size", "ask_size"):
                value = r.get(col)
                q[col] = None if value is None else size(value) if col.endswith("_size") else number(value)
            quotes[symbol].append(q)
        self.quotes = {s: Timeline(rows) for s, rows in quotes.items()}
        marks = defaultdict(list)
        for r in raw.get("analytics", []):
            m = self.observation(r, ("contract", "field", "value"), (), prior_session=True)
            s = self.contract(r, contracts)
            name = r["field"]
            if name not in FIELDS:
                raise ValueError("Unrecognized optional analytics field.")
            m["value"] = (
                size(r["value"]) if name == "open_interest" else number(r["value"], nonnegative=name == "iv")
            )
            marks[s, name].append(m)
        self.marks = {k: Timeline(rows) for k, rows in marks.items()}
        for r in raw.get("prints", []):
            self.contract(r, contracts)
            self.observation(r, ("contract", "price", "size"), ("price",))
            size(r["size"])  # Prints are counted for coverage and never used as quotes.
        self.flows = {}
        for r in raw.get("flow", []):
            row = self.observation(r, ("id", "classification", "premium_usd"), ())
            identifier = label(r["id"], 100)
            if r["classification"] not in ("bullish_call", "other"):
                raise ValueError("Use a documented bullish_call classification or other.")
            row.update(
                id=identifier,
                classification=r["classification"],
                premium=number(r["premium_usd"], nonnegative=True),
            )
            if identifier in self.flows and self.flows[identifier] != row:
                raise ValueError("Conflicting alerts for one source event ID.")
            self.flows[identifier] = row
        self.windows = []
        for raw_window in raw.get("flow_coverage", []):
            check_keys(raw_window, ("start", "end", "available_at"))
            start, end, known = (stamp(raw_window[k]) for k in ("start", "end", "available_at"))
            if not self.open <= start <= end <= self.close or known < end:
                raise ValueError("Invalid completed flow coverage interval.")
            self.windows.append((start, end, known))

    def observation(self, row, fields, positive, prior_session=False):
        check_keys(row, ("timestamp", "available_at", *fields))
        t, known = stamp(row["timestamp"]), stamp(row["available_at"])
        earliest = self.open - timedelta(days=366) if prior_session else self.open
        if not earliest <= t <= self.close or known < t:
            raise ValueError("Observation is outside regular session or available before observed.")
        out = {"time": t, "known": known}
        for key in positive:
            out[key] = number(row[key])
            if out[key] <= 0:
                raise ValueError("Prices must be positive.")
        return out

    @staticmethod
    def contract(r, contracts):
        symbol = r["contract"]
        if symbol not in contracts:
            raise ValueError("Event references unknown contract terms.")
        return symbol

    def flow_at(self, start, end, minimum):
        hits = [
            r
            for r in self.flows.values()
            if start < r["time"] <= end
            and r["known"] <= end
            and r["classification"] == "bullish_call"
            and r["premium"] >= minimum
        ]
        if hits:
            # Bound GUI output even when a complete tape has many qualifying alerts.
            hits.sort(key=lambda r: (r["known"], r["id"]))
            evidence = [
                {
                    "id": r["id"],
                    "timestamp": utc(r["time"]),
                    "available_at": utc(r["known"]),
                    "premium_usd": r["premium"],
                    "classification": r["classification"],
                }
                for r in hits[:5]
            ]
            return True, evidence, len(hits)
        # Only a completed, contemporaneously observable interval establishes
        # that a missing alert meant no qualifying print in this window.
        through = start
        for a, b, known in sorted(self.windows):
            if known <= end and a <= through:
                through = max(through, b)
            if through >= end:
                return False, [], 0
        return None, [], None


def read_contracts(rows):
    if not isinstance(rows, list) or not rows or len(rows) > 8000:
        raise ValueError("Supply 1–8,000 distinct contract specifications.")
    contracts = {}
    for row in rows:
        check_keys(row, ("contract", "strike", "right", "expiry", "multiplier", "adjusted", "known_at"))
        symbol = label(row["contract"], 24)
        match = CONTRACT.fullmatch(symbol)
        expiry = date.fromisoformat(row["expiry"])
        strike = number(row["strike"])
        adjusted = row["adjusted"]
        if not match or not isinstance(adjusted, bool) or strike <= 0:
            raise ValueError("Supply explicit SPY OCC terms and adjustment status.")
        root, d, right, strike_digits = match.groups()
        if d != expiry.strftime("%y%m%d") or right != row["right"] or strike != int(strike_digits) / 1000:
            raise ValueError("Contract identifier conflicts with its expiry, strike or right.")
        if symbol in contracts or (root != "SPY" and not adjusted):
            raise ValueError("Duplicate contract or unmarked adjusted root.")
        multiplier = size(row["multiplier"])
        if multiplier <= 0:
            raise ValueError("Missing positive option multiplier.")
        contracts[symbol] = {
            "symbol": symbol,
            "right": right,
            "expiry": expiry,
            "strike": strike,
            "multiplier": multiplier,
            "adjusted": adjusted,
            "known": stamp(row["known_at"]),
        }
    return contracts


class Dataset:
    def __init__(self, raw):
        check_keys(
            raw,
            (
                "schema",
                "data_class",
                "source",
                "symbol",
                "currency",
                "calendar",
                "holdout_start",
                "flow_definition",
                "contracts",
                "sessions",
            ),
        )
        if raw["schema"] != SCHEMA or (raw["symbol"], raw["currency"], raw["calendar"]) != (
            "SPY",
            "USD",
            "NYSE_RTH",
        ):
            raise ValueError("Expected velo.spy-session/1 for SPY, USD and NYSE_RTH.")
        self.source = label(raw["source"], 200)
        self.flow_definition = label(raw["flow_definition"], 500)
        self.data_class = raw["data_class"]
        if self.data_class not in ("SAMPLE", "HISTORICAL"):
            raise ValueError("Declare SAMPLE or authorized HISTORICAL provenance.")
        self.cut = stamp(raw["holdout_start"])
        self.contracts = read_contracts(raw["contracts"])
        sessions = raw["sessions"]
        if not isinstance(sessions, list) or not 1 <= len(sessions) <= 62:
            raise ValueError("Import 1–62 completed SPY sessions per experiment.")
        if any(not isinstance(s, dict) for s in sessions):
            raise ValueError("Each session must be a JSON object.")
        for session in sessions:
            if not {"date", "spots", "quotes"} <= session.keys():
                raise ValueError("Each session requires its date, spots and quotes.")
            if any(not isinstance(v, list) for k, v in session.items() if k != "date"):
                raise ValueError("Session observations must be arrays.")
        if (
            sum(
                len(s.get(k, []))
                for s in sessions
                for k in ("quotes", "spots", "prints", "flow", "flow_coverage", "analytics")
            )
            > ROW_LIMIT
        ):
            raise ValueError("Replay input exceeds 75,000 events.")
        self.sessions = sorted((Session(s, self.contracts) for s in sessions), key=lambda s: s.day)
        if len({s.day for s in self.sessions}) != len(self.sessions):
            raise ValueError("Duplicate session date.")
        if not self.sessions[0].open < self.cut < self.sessions[-1].close:
            raise ValueError("Holdout boundary must split the supplied session history.")
        if self.data_class == "HISTORICAL":
            # Reject accidental relabeling, including a renamed source, a reordered
            # fixture, or the bundled session mixed into a real archive. Other
            # imports are operator attested, not independently authenticated.
            sample = read_file(Path(__file__).resolve().parent / "fixtures/spy_session_sample.json")
            reference = sample["sessions"][0]

            def same_tape(s, key):
                return sorted(json.dumps(r, sort_keys=True) for r in s[key]) == sorted(
                    json.dumps(r, sort_keys=True) for r in reference[key]
                )

            if (
                self.source == sample["source"]
                or self.flow_definition == sample["flow_definition"]
                or any(
                    s["date"] == reference["date"] and (same_tape(s, "quotes") or same_tape(s, "spots"))
                    for s in sessions
                )
            ):
                raise ValueError(
                    "Bundled synthetic data must remain SAMPLE. Use authorized observations for HISTORICAL."
                )

    def coverage(self):
        return [
            dict(session=s.day.isoformat(), session_open=utc(s.open), session_close=utc(s.close), **s.counts)
            for s in self.sessions
        ]


def read_file(path):
    p = Path(path)
    if not p.is_file() or p.suffix.lower() != ".json" or p.stat().st_size > FILE_LIMIT:
        raise ValueError("Select a SPY replay JSON file of at most 16 MiB.")
    with p.open("rb") as f:
        payload = f.read(FILE_LIMIT + 1)
    if len(payload) > FILE_LIMIT:
        raise ValueError("Replay file exceeded the size limit.")

    def unique(pairs):
        values = dict(pairs)
        if len(values) != len(pairs):
            raise ValueError("Duplicate keys in replay JSON.")
        return values

    def reject_constant(_):
        raise ValueError("Non-finite input.")

    try:
        return json.loads(payload, object_pairs_hook=unique, parse_constant=reject_constant)
    except (UnicodeDecodeError, RecursionError) as exc:
        raise ValueError("Invalid replay JSON encoding or structure.") from exc
