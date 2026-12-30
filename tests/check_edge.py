"""Recompute paired estimates from the public, synthetic-only measurements."""
from pathlib import Path
import csv
import numpy as np

DATA = Path(__file__).resolve().parents[1] / "benchmarks" / "edge"


def load(file, n):
    with (DATA / (file + ".csv")).open(encoding="utf-8", newline="") as f:
        rows = list(csv.DictReader(f))
    if len(rows) != n:
        raise ValueError(file + ": wrong sample count")
    return rows


def values(rows, *keys):
    a = np.array([[float(r[key]) for key in keys] for r in rows])
    if not np.isfinite(a).all():
        raise ValueError("non-finite input")
    return a


def estimate(label, changes, rng, comparisons=1):
    x = np.asarray(changes)
    indices = rng.integers(len(x), size=(100_000, len(x)))
    med = np.median(x)
    low, high = np.quantile(np.median(x[indices], axis=1),
                            [.025 / comparisons, 1 - .025 / comparisons])
    print(f"{label:21s} {med:+.5f} [{low:+.5f}, {high:+.5f}]  lower {sum(x < 0)}/{len(x)}")
    return med


def require(condition, message):
    if not condition:
        raise ValueError(message)


def offscreen():
    rows = load("offscreen", 144)
    require(len({r["seed"] for r in rows}) == 144, "duplicate seed")
    require(not values(rows, "max_diff", "changed").any(), "different image bytes")
    t = np.arange(16)
    order = (t ^ (t >> 1)) & 1
    rng = np.random.default_rng(445)
    for family in range(12):
        group = [r for r in rows if int(r["family"]) == family]
        require(len(group) == 12 and sum(int(r["first"]) for r in group) == 6, "unbalanced order")
        times = values(group, *[f"ms{i}" for i in t])
        require(times.min() > 0, "nonpositive timestamp difference")
        arms = values(group, "first").astype(int) ^ order
        a, b = [np.median(times[arms == k].reshape(12, 8), axis=1) for k in (0, 1)]
        estimate(f"family {family} (%)", 100 * (b / a - 1), rng, 12)
    seq = load("motion", 32)
    require(not values(seq, "pixel_diff", "motion_diff").any(), "motion mismatch")
    means = []
    for s in sorted({r["seed"] for r in seq}):
        frames = [r for r in seq if r["seed"] == s]
        require([int(r["t"]) for r in frames] == list(range(4)), "frame order")
        require(values(frames[1:], "changing_bytes").min() > 0, "static frame pair")
        means.append(values(frames, "old_ms", "new_ms").mean(axis=0))
    a, b = np.array(means).T
    print("motion (%), median over sequences", np.median(100 * (b / a - 1)))


def energy():
    rows = load("energy", 24)
    changes = []
    for seed in sorted({r["seed"] for r in rows}):
        group = sorted([r for r in rows if r["seed"] == seed], key=lambda r: r["kernel"])
        require([r["kernel"] for r in group] == ["0", "1"], "energy pair")
        require(all(int(r["n"]) == 288 for r in group), "dispatch count")
        a, b = values(group, "wall_ms", "mj_frame", "avg_W", "gpu_p50_ms")
        require(abs(b[0] / a[0] - 1) <= .01, "wall clock mismatch")
        if group[0]["class"] != "2":
            changes.append(100 * (b[1:] / a[1:] - 1))
    require(len(changes) == 8, "regular scene count")
    for key, column in zip(("mJ/input", "board W", "draw ms"), np.array(changes).T):
        estimate(key + " (%)", column, np.random.default_rng(446))


def paired(file, n, group, arm, order, metrics):
    rows = load(file, n)
    deltas = []
    matches = 0
    for i in sorted({int(r[group]) for r in rows}):
        block = [r for r in rows if int(r[group]) == i]
        block.sort(key=lambda r: int(r[order]))
        seq = "".join(r[arm] for r in block)
        allowed = ("0110", "1001") if file == "present" else ("01", "10")
        require(seq in allowed, "pair order")
        require(len({(r["seed"], r["matched"]) for r in block}) == 1, "unmatched inputs")
        require(int(block[0]["matched"]) >= 40, "short sample")
        matches += int(block[0]["matched"])
        a, b = [values([r for r in block if r[arm] == k], *metrics).mean(axis=0) for k in "01"]
        deltas.append(b - a)
    coverage = values(rows, "coverage")
    print(file, "IDs", matches, "skipped IDs", int(values(rows, "skips_all").sum()),
          "display coverage", coverage.min(), coverage.max())
    return np.array(deltas)


def main():
    offscreen()
    energy()
    metrics = ["gpu_ms", "source_age_p95", "gap_p99", "arrival_p95", "submits_s"]
    effects = paired("present", 48, "block", "kernel", "index", metrics)
    rng = np.random.default_rng(449)
    for label, column in zip(metrics, effects.T):
        estimate(label, column, rng)
    baseline = values(load("rejected", 12), "gpu_ms").ravel()
    estimate("rejected GPU (ms)", baseline, np.random.default_rng(442))
    names = ["gpu_ms", "age_p95", "gap_p99", "rate", "notify_p95"]
    startup = paired("startup", 16, "pair", "arm", "order", names)
    print("first-frame fix, median deltas", dict(zip(names, np.median(startup, axis=0).tolist())))
    cold = load("first_use", 8)
    for rep in ["0", "1"]:
        timings = values([r for r in cold if r["rep"] == rep and r["variant"] != "current"], "close")
        print("close (ms), run", int(rep) + 1, timings.min(), timings.max())


if __name__ == "__main__":
    main()
