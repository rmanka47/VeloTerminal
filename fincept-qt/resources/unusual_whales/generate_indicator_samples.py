"""Regenerate the offline chart fixture from invented OHLCV (NumPy and TA-Lib 0.8.3.post1).

The terminal loads only the generated C++ data. All configurable periods are 14
bars and all configurable input series are the close. VWAP is computed in C++
from each session's fictional high, low, close and volume.
"""

from pathlib import Path

import numpy as np
from talib import abstract


OUTPUT = Path(__file__).resolve().parents[2] / "src/services/unusual_whales/ChartIndicatorSamples.inc"
FUNCTIONS = """
SMA EMA WMA DEMA TEMA TRIMA KAMA MAMA T3 MACD MACDEXT STOCH STOCHF RSI STOCHRSI
WILLR ADX ADXR APO PPO MOM BOP CCI CMO ROC ROCR AROON AROONOSC MFI TRIX ULTOSC
DX MINUS_DI PLUS_DI MINUS_DM PLUS_DM BBANDS MIDPOINT MIDPRICE SAR TRANGE ATR NATR
AD ADOSC OBV HT_TRENDLINE HT_SINE HT_TRENDMODE HT_DCPERIOD HT_DCPHASE HT_PHASOR
""".split()
LABELS = {
    "MACD": ["MACD", "MACD_Signal", "MACD_Hist"],
    "MACDEXT": ["MACD", "MACD_Signal", "MACD_Hist"],
    "MAMA": ["MAMA", "FAMA"],
    "STOCH": ["SlowK", "SlowD"],
    "STOCHF": ["FastK", "FastD"],
    "STOCHRSI": ["FastK", "FastD"],
    "BBANDS": ["Real Upper Band", "Real Middle Band", "Real Lower Band"],
    "AROON": ["Aroon Down", "Aroon Up"],
    "HT_SINE": ["SINE", "LEAD SINE"],
    "HT_PHASOR": ["PHASE", "QUADRATURE"],
}


def emit(lines, function, label, values):
    values = values[-78:]
    assert np.isfinite(values).all(), function
    lines.append('{"' + function + '", "' + label + '", {')
    for start in range(0, len(values), 10):
        chunk = values[start : start + 10]
        lines.append("    " + ", ".join(f"{float(value):.8g}" for value in chunk) + ",")
    lines.append("}},")


def main():
    index = np.arange(258, dtype=float)
    close = 597 + 0.023 * (index - 180) + 1.05 * np.sin(index * 0.121) + 0.37 * np.cos(index * 0.47)
    opening = close - 0.18 * np.sin(index * 0.29)
    prices = {
        "open": opening,
        "close": close,
        "high": np.maximum(opening, close) + 0.12 + 0.03 * np.sin(index * 0.16),
        "low": np.minimum(opening, close) - 0.16 - 0.04 * np.cos(index * 0.31),
        "volume": 10000 + 2900 * np.cos(index * 0.15),
    }
    lines = [
        "// Generated from fictional OHLCV with generate_indicator_samples.py.",
        "// Each row holds 78 visible bars, after 180 warm-up bars.",
    ]
    for name in ["close", "high", "low", "volume"]:
        emit(lines, "_price", name, prices[name])
    for name in FUNCTIONS:
        study = abstract.Function(name)
        params = {"timeperiod": 14} if "timeperiod" in study.parameters else {}
        result = study(prices, **params)
        outputs = result if isinstance(result, list) else [result]
        labels = LABELS.get(name, [name])
        for label, values in zip(labels, outputs, strict=True):
            emit(lines, name, label, values)
    OUTPUT.write_text("\n".join(lines) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
