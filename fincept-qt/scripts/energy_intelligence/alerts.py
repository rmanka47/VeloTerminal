"""Local evidence-based alert rules. Evaluation is explicit or foreground scheduled."""

import math
import statistics
from datetime import datetime, timedelta

import store


def evaluate(db, observations_by_series):
    new = []
    with db:
        db.execute("BEGIN IMMEDIATE")
        for rule in db.execute("SELECT * FROM rules WHERE enabled=1 ORDER BY id"):
            data = observations_by_series(rule["series_id"])
            if not data:
                continue
            latest = data[-1]
            value = latest["value"]
            metric = rule["metric"]
            values = [r["value"] for r in data[-53:-1]]
            if metric == "change":
                if not values:
                    continue
                value -= values[-1]
            if metric == "z":
                if len(values) < 8 or not statistics.stdev(values):
                    continue
                value = (value - statistics.mean(values)) / statistics.stdev(values)
            above = rule["op"] == "above"
            if (above and value <= rule["threshold"]) or (not above and value >= rule["threshold"]):
                continue
            at = store.now()
            previous = db.execute(
                "SELECT detected_at,period,available_at FROM alert_cursor WHERE rule_id=?", (rule["id"],)
            ).fetchone()
            if previous and (previous["period"], previous["available_at"]) == (
                latest["period"],
                latest["available_at"],
            ):
                continue
            if previous and datetime.fromisoformat(at.replace("Z", "+00:00")) < datetime.fromisoformat(
                previous[0].replace("Z", "+00:00")
            ) + timedelta(hours=rule["cooldown"]):
                continue
            text = f"{rule['series_id']} · {metric} {value:,.3f} {rule['op']} {rule['threshold']:g}; observation {latest['period']}, available {latest['available_at']}. {latest['provider']} {latest.get('evidence', '')}"
            result = db.execute(
                """INSERT OR IGNORE INTO alerts(rule_id,series_id,period,available_at,
                detected_at,source,evidence,notified) VALUES(?,?,?,?,?,?,?,?)""",
                (
                    rule["id"],
                    rule["series_id"],
                    latest["period"],
                    latest["available_at"],
                    at,
                    latest["provider"],
                    text,
                    rule["notify"],
                ),
            )
            if result.rowcount:
                db.execute(
                    "INSERT OR REPLACE INTO alert_cursor VALUES(?,?,?,?)",
                    (rule["id"], latest["period"], latest["available_at"], at),
                )
            if result.rowcount and rule["notify"]:
                new.append(text)
    return new


def add_rule(db, data, valid_series):
    key = data["series_id"]
    if key not in valid_series:
        raise ValueError("Select an available observation series.")
    metric, op = data["metric"], data["op"]
    limit, cooldown = float(data["threshold"]), int(data.get("cooldown", 24))
    if (
        metric not in ("level", "change", "z")
        or op not in ("above", "below")
        or not math.isfinite(limit)
        or not 0 <= cooldown <= 8760
    ):
        raise ValueError("Invalid threshold, comparison or cooldown.")
    with db:
        db.execute("BEGIN IMMEDIATE")
        if db.execute("SELECT count(*) FROM rules").fetchone()[0] >= 250:
            raise ValueError("This profile already has 250 alert rules.")
        db.execute(
            """INSERT INTO rules(id,series_id,metric,op,threshold,cooldown,notify)
               SELECT 1+coalesce(max(id),0),?,?,?,?,?,? FROM
               (SELECT id FROM rules UNION ALL SELECT rule_id FROM alerts UNION ALL SELECT rule_id FROM alert_cursor)""",
            (key, metric, op, limit, cooldown, int(bool(data.get("notify", True)))),
        )


def view(db):
    return {
        "rules": [dict(r) for r in db.execute("SELECT * FROM rules ORDER BY id")],
        "alerts": [dict(r) for r in db.execute("SELECT * FROM alerts ORDER BY id DESC LIMIT 200")],
    }
