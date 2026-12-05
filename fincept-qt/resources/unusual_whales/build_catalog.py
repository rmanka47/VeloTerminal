"""Refresh the bundled market-data catalog from a local Unusual Whales OpenAPI YAML file.

Obtain the public specification from https://api.unusualwhales.com/api/openapi.
Run python build_catalog.py openapi.yaml with PyYAML. The application itself uses Qt only.
"""

import json
import re
import sys
from pathlib import Path
import yaml

# A newly published group must be reviewed before it can send a request.
GROUPS = {
    "option-trade": "Option trades",
    "option-contract": "Option contracts",
    "Futures": "CME futures",
    "Gex/Greeks": "Greeks & exposure",
    "group_flow": "Greeks & exposure",
    "options-pulse": "Options pulse",
    "flex-options": "FLEX options",
    "volatility": "Volatility",
    "stock": "Stock & options",
    "stock-directory": "Stock & options",
    "market": "Market",
    "screener": "Screeners",
    "darkpool": "Dark pools",
    "lit-flow": "Lit trades",
    "etfs": "ETFs",
    "earnings": "Earnings",
    "news": "News",
    "seasonality": "Seasonality",
    "short": "Short activity",
    "insiders": "Insiders",
    "institution": "Institutions",
    "sec-filings": "SEC filings",
    "companies": "Companies",
    "intel": "Market intelligence",
    "commodities": "Commodities",
    "economy": "Economy",
    "forex": "FX",
    "digital_currencies": "Digital currencies",
    "crypto": "Crypto",
    "congress": "Congress",
    "unusual_trades": "Congress",
    "politician_portfolios": "Congress",
    "politics": "Public policy",
    "potus": "Public policy",
    "predictions": "Prediction markets",
    "private_markets": "Private markets",
    "alerts": "Alert tools",
    "portfolio": "My account",
    "watchlists": "My account",
}
PERSONAL_ALERTS = {"/api/alerts", "/api/alerts/configuration"}
DOC = "https://api.unusualwhales.com/api/openapi"
spec = yaml.safe_load(Path(sys.argv[1]).read_text())
schemas = spec["components"]["schemas"]


def resolved(node):
    return schemas.get(
        node.get("$ref", "").removeprefix("#/components/schemas/").replace("~1", "/").replace("~0", "~"),
        node,
    )


def short(text):
    return " ".join(str(text).split())[:128]


def fields(response):
    schema = resolved(response.get("schema", {}))
    example = schema.get("example")
    if isinstance(example, dict):
        example = example.get("data", example)
    if isinstance(example, list):
        example = next(iter(example), None)
    props = schema.get("properties", {})
    if "data" in props:
        data = resolved(props["data"])
        row = resolved(data.get("items", data))
        props = row.get("properties", {})
        if not props and row.get("type") in ["string", "number", "integer"]:
            return {"value": row["type"]}
    if props:
        return {name: resolved(node).get("type", "value") for name, node in props.items()}
    if isinstance(example, dict):
        return {
            name: {
                str: "string",
                int: "integer",
                float: "number",
                bool: "boolean",
                list: "array",
                dict: "object",
            }.get(type(v), "value")
            for name, v in example.items()
        }
    return {}


def hint(value):
    if isinstance(value, dict) or value is None:
        return ""
    if isinstance(value, list):
        value = ", ".join(str(x) for x in value[:4])
    return short(value)


def param(a):
    sc = resolved(a["schema"])
    name = a["name"]
    typ = sc.get("type") or "string"
    fmt = sc.get("format")
    e = a.get("example", sc.get("example"))
    if typ == "string" and (
        fmt == "date"
        or (
            re.fullmatch(r"\d{4}-\d{2}-\d{2}", str(e))
            and ("date" in name or "expiry" in name or name in {"from", "to", "expiration"})
        )
    ):
        typ = "date"
    if typ == "array":
        item = resolved(sc.get("items", {}))
    else:
        item = sc
    p = {"name": name, "type": typ}
    if a.get("in") == "path":
        p["path"] = True
    if a.get("required") or p.get("path"):
        p["required"] = True
    for orig, key in [("minimum", "min"), ("maximum", "max"), ("default", "default")]:
        if sc.get(orig) is not None:
            p[key] = sc[orig]
    if name == "page" and "default" not in p:
        own = a.get("description", "").lower()
        if "starting at 1" in own or "default 1" in own or "1-indexed" in own:
            p.update(default=1, min=1)
        elif sc.get("title") == "Page" or "starting at 0" in own or "page 0" in own:
            p.update(default=0, min=0)
    if item.get("enum"):
        p["choices"] = item["enum"]
    if typ == "array" and item.get("type"):
        p["items"] = item["type"]
    if typ == "array" and a.get("explode", True) == False:
        p["csv"] = True
    if not p.get("choices") and hint(e):
        p["example"] = hint(e)
    return p


def access_note(path, description):
    t = description.lower()
    if path.startswith("/api/futures/"):
        return "Advanced API tier or futures add-on."
    if "requires advanced+" in t:
        return "Advanced tier or higher."
    if "enterprise only endpoint" in t:
        return "Enterprise access required."
    if "premium endpoint" in t:
        return "Additional provider entitlement may be required."
    if "missing_periscope" in t:
        return "Some Cboe index prices require an index-data entitlement."
    return ""


registry = []
lookup = {}
datasets = []
for path, entry in sorted(spec["paths"].items()):
    op = entry.get("get")
    if not op or op.get("deprecated") or "(deprecated)" in op["summary"].lower():
        continue
    group = GROUPS.get(op["tags"][0])
    if group is None:
        continue
    if path in PERSONAL_ALERTS:
        group = "My account"
    params = []
    for item in op.get("parameters", []):
        p = param(item)
        key = json.dumps(p, sort_keys=True, separators=(",", ":"))
        if key not in lookup:
            lookup[key] = len(registry)
            registry.append(p)
        params.append(lookup[key])
    d = {
        "path": path,
        "group": group,
        "title": op["summary"],
        "doc": op["operationId"],
        "parameters": params,
    }
    if group == "My account":
        d["private"] = True
    content = op["responses"]["200"]["content"]
    if "application/json" in content:
        d["fields"] = fields(content["application/json"])
    else:
        if not (path == "/api/option-trades/full-tape/{date}" and "application/zip" in content):
            raise ValueError(f"Unknown response format for {path}")
        d["file"] = "ZIP"
    n = access_note(path, op.get("description", ""))
    if n:
        d["access"] = n
    datasets.append(d)
out = Path(__file__).with_name("catalog.json")
with out.open("w") as f:
    f.write('{\n  "source": ' + json.dumps(DOC) + ',\n  "parameters": [\n    ')
    compact = lambda obj: json.dumps(obj, ensure_ascii=False, separators=(",", ":"))
    f.write(",\n    ".join(map(compact, registry)))
    f.write('\n  ],\n  "datasets": [\n    ')
    f.write(",\n    ".join(map(compact, datasets)))
    f.write("\n  ]\n}\n")
print(len(datasets), "datasets,", len(registry), "distinct parameter descriptions")
