"""Recompute paired effects from the two published timestamp tables."""
from pathlib import Path
import numpy as np

folder = Path(__file__).resolve().parents[1] / "benchmarks" / "rc3"
for name, start, n, width, reduce, draws in [
    ("paired", 81500, 48, 8, np.median, 30000),
    ("spaced", 81600, 40, 16, np.mean, 50000),
]:
    rows = np.loadtxt(folder / (name + ".csv"), delimiter=",")
    assert rows.shape == (n, 4 + width * 2)
    assert np.array_equal(rows[:, 0], np.arange(start, start + n))
    assert np.all(rows[:, 3] == 0)
    times = rows[:, 4:].reshape(n, 2, width)
    assert np.isfinite(times).all() and np.all(times > 0)
    pairs = reduce(times, axis=2)
    delta = pairs[:, 1] - pairs[:, 0]
    boot = np.random.default_rng(364).choice(delta, (draws, n))
    ci = np.quantile(reduce(boot, axis=1), [.025, .975])
    print(name, reduce(pairs, axis=0), reduce(delta), ci)
    assert ci[1] < 0
