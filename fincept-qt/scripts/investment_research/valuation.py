"""Five operating years of unlevered DCF, with explicit equity bridge and dilution."""

import math

NAMES = ("Bear", "Base", "Bull")
# Percent inputs. Users can change every case. These are illustrative assumptions.
DEFAULTS = [
    dict(
        growth=2,
        margin=11,
        capex=7,
        dilution=3,
        discount=12,
        terminal=2,
        delay=2,
        burn=25,
        raise_m=100,
        issue_price=50,
    ),
    dict(
        growth=6,
        margin=15,
        capex=6,
        dilution=1,
        discount=10,
        terminal=2,
        delay=0,
        burn=0,
        raise_m=0,
        issue_price=0,
    ),
    dict(
        growth=10,
        margin=18,
        capex=5,
        dilution=0,
        discount=9,
        terminal=3,
        delay=0,
        burn=0,
        raise_m=0,
        issue_price=0,
    ),
]
# USD millions for financial inputs except the per-share issue and reference prices.
SPECS = {
    "growth": ("Revenue growth %", -90, 200),
    "margin": ("Unlevered cash margin before capex %", -100, 100),
    "capex": ("Capex / revenue %", 0, 150),
    "dilution": ("Annual share dilution %", 0, 100),
    "discount": ("Discount rate %", 0.1, 100),
    "terminal": ("Terminal growth %", -20, 20),
    "delay": ("Delay (years)", 0, 10),
    "burn": ("Delay cash burn / yr ($m)", 0, 1000000),
    "raise_m": ("Upfront equity funding ($m)", 0, 1000000),
    "issue_price": ("New issue price ($)", 0, 100000),
}
ASSUMPTION_METHOD = (
    "Five operating years. Cash flow = revenue × (unlevered after-tax operating cash margin before capex "
    "− capex / revenue). The cash margin assumes working-capital needs and other operating cash adjustments. During delay "
    "years operating cash flows are replaced by assumed cash burn. Upfront equity funding increases cash and issues shares "
    "at the assumed price. Subsequent operating cash flows and terminal value are discounted for time and annual dilution. "
    "The equity bridge adds cash and subtracts debt at inception. Negative residual equity is displayed alongside a zero "
    "limited-liability floor. This model excludes preferred claims, minority interests and other unmodeled obligations. "
    "Use consistent economic share classes and review financing disclosures. All case inputs are illustrative until edited."
)


def bounded(value, label, lo, hi):
    if (
        isinstance(value, bool)
        or not isinstance(value, (float, int))
        or not math.isfinite(value)
        or not lo <= value <= hi
    ):
        raise ValueError(f"{label} must be between {lo:g} and {hi:g}.")
    return float(value)


def inputs(metrics, overrides):
    result = {}
    for k in ("revenue", "cash", "debt", "shares"):
        override = overrides.get(k)
        if override is not None:
            result[k] = bounded(override, k + " override (millions)", 0, 1e8) * 1e6
        elif k in metrics:
            result[k] = metrics[k]["value"]
        else:
            result[k] = None
    return result


def residual(x, a, growth):
    initial_shares = x["shares"] + (a["raise_m"] * 1e6 / a["issue_price"] if a["raise_m"] else 0)
    adjust = (1 + a["discount"] / 100) * (1 + a["dilution"] / 100)
    equity = (x["cash"] - x["debt"] + a["raise_m"] * 1e6) / initial_shares
    delay = int(a["delay"])
    for year in range(1, delay + 1):
        equity -= a["burn"] * 1e6 / (initial_shares * adjust**year)
    sales = x["revenue"]
    for year in range(1, 6):
        sales *= 1 + growth / 100
        cashflow = sales * (a["margin"] - a["capex"]) / 100
        equity += cashflow / (initial_shares * adjust ** (year + delay))
    # Terminal cash flows also bear ongoing annual dilution.
    terminal_multiple = (1 + a["terminal"] / 100) / (adjust - 1 - a["terminal"] / 100)
    return equity + cashflow * terminal_multiple / (initial_shares * adjust ** (5 + delay))


def evaluate(metrics, scenarios, overrides, reference):
    if not isinstance(scenarios, list) or len(scenarios) != 3:
        raise ValueError("Provide bear, base and bull assumptions.")
    x = inputs(metrics, overrides)
    missing = [k for k, v in x.items() if v is None]
    if reference is not None:
        reference = bounded(reference, "Reference price", 0.000001, 1e7)
    out = []
    for name, supplied in zip(NAMES, scenarios):
        if not isinstance(supplied, dict) or supplied.keys() != SPECS.keys():
            raise ValueError("Enter all assumptions in each case.")
        a = {k: bounded(supplied[k], label, lo, hi) for k, (label, lo, hi) in SPECS.items()}
        reason = "Missing valuation input: " + ", ".join(missing) if missing else ""
        if x["shares"] == 0:
            reason = "Provide a positive economic share count."
        if x["revenue"] == 0:
            reason = "A pre-revenue company requires an explicit launch-year revenue assumption."
        if a["delay"] != int(a["delay"]):
            reason = "Delay requires whole calendar years."
        if a["terminal"] >= a["discount"]:
            reason = "Terminal growth must be below the discount rate."
        if a["raise_m"] and not a["issue_price"]:
            reason = "Equity funding requires a positive issue price."
        if reason:
            out.append({"case": name, "reason": reason})
            continue
        raw = residual(x, a, a["growth"])
        value = max(0, raw)
        implied = None
        # Reverse DCF solves growth conditional on this case's other assumptions.
        if reference and a["margin"] > a["capex"] and x["revenue"] > 0:
            lo, hi = -90.0, 200.0
            if residual(x, a, lo) <= reference <= residual(x, a, hi):
                for _ in range(50):
                    mid = (lo + hi) / 2
                    if residual(x, a, mid) < reference:
                        lo = mid
                    else:
                        hi = mid
                implied = (lo + hi) / 2
        out.append(
            {
                "case": name,
                "value": value,
                "residual": raw,
                "upside": 100 * (value / reference - 1) if reference else None,
                "implied_growth": implied,
                "reason": "",
            }
        )
    return out
