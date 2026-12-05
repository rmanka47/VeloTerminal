"""U.S. National Weather Service Gulf marine alert bulletin, manual, hourly cache."""

import json
from urllib.request import Request, urlopen

import store

URL = "https://api.weather.gov/alerts/active/area/GM"
TERMS = "https://www.weather.gov/documentation/services-web-api"


def parse(payload):
    if payload.get("type") != "FeatureCollection" or not isinstance(payload.get("features"), list):
        raise ValueError("NWS did not return an alert collection.")
    rows = []
    for feature in payload["features"]:
        p = feature["properties"]
        if p.get("status") != "Actual":
            continue
        rows.append(
            {
                "event": p["event"],
                "severity": p.get("severity"),
                "issued": store.utc_stamp(p["sent"]),
                "expires": store.utc_stamp(p["expires"]),
                "area": p.get("areaDesc"),
                "source": feature.get("id"),
            }
        )
    return {
        "updated": store.utc_stamp(payload["updated"]),
        "rows": rows,
        "scope": "NWS Gulf marine zones (GM)",
        "source": URL,
        "status": "DELAYED",
    }


def refresh(db):
    if not store.claim(db, "NWS Gulf", 120):
        return
    try:
        req = Request(
            URL,
            headers={
                "User-Agent": "VeloTerminal/5.0 (+https://github.com/rmanka47/VeloTerminal)",
                "Accept": "application/geo+json",
            },
        )
        with urlopen(req, timeout=18) as response:
            raw = response.read(4 * 1024 * 1024 + 1)
        if len(raw) > 4 * 1024 * 1024:
            raise ValueError("NWS bulletin exceeds 4 MiB.")
        data = parse(json.loads(raw))
        store.set_setting(db, "weather", json.dumps(data, ensure_ascii=False))
        store.record_health(db, "NWS Gulf", 3600, len(data["rows"]))
    except Exception as exc:
        store.record_health(db, "NWS Gulf", 900, 0, str(exc))
        raise
