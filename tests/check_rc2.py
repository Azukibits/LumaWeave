"""Check the published RC2 measurements using the Python standard library."""
import csv
from pathlib import Path
from statistics import mean

data = Path(__file__).resolve().parents[1] / "benchmarks" / "rc2"


def read(name, expected):
    with (data / name).open(encoding="utf-8-sig") as stream:
        rows = list(csv.DictReader(stream))
    if len(rows) != expected:
        raise ValueError(f"{name}: expected {expected} pairs")
    return rows


offscreen = read("offscreen.csv", 48)
if any(float(row["bytes"]) != 0 for row in offscreen):
    raise ValueError("The recorded image comparison has mismatched bytes")
window = read("window.csv", 6)
for column, expected in [("# rc", 0.236), ("tile", 0.157)]:
    value = mean(float(row[column]) for row in window)
    if round(value, 3) != expected:
        raise ValueError(f"Unexpected mean for {column}: {value}")
    print(column, round(value, 6), "ms")
