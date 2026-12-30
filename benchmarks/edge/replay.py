"""Re-run the offscreen comparison on Windows x64 using NumPy, MinGW and fxc.

Run from the repository root:
    python benchmarks/edge/replay.py --out build/edge-run

The destination must be new. A mismatch exits nonzero and preserves the partial CSVs.
Use --compile-only to check the toolchain without creating a D3D device.
"""

import argparse
import csv
import ctypes as ct
import hashlib
from pathlib import Path
import subprocess

import numpy as np
from stimuli import bgra, motion, still, still_cases

HERE = Path(__file__).resolve().parent
REFERENCE_HASHES = (
    "c26ba20923791ec4f65221f33023b426cb97c545bcb8727cbc9379f7d3d70f89",
    "2a20399ef0315a75f203e44847ee650abae8e4196e07fc0f4de5682e7115e9da",
)


def build(out):
    subprocess.run(["g++", "-std=c++20", "-O2", "-static", "-shared",
                    HERE / "paired.cpp", "-ld3d11", "-o", "paired.dll"],
                   cwd=out, check=True)
    binaries = []
    sources = (HERE / "baseline.hlsl", HERE.parents[1] / "shaders" / "packed.hlsl")
    with (out / "SHA256SUMS").open("x", encoding="ascii") as manifest:
        for source, expected in zip(sources, REFERENCE_HASHES):
            name = source.with_suffix(".cso").name
            subprocess.run(["fxc", "/nologo", "/T", "cs_5_0", "/E", "main",
                            "/Fo", name, source], cwd=out, check=True)
            code = (out / name).read_bytes()
            digest = hashlib.sha256(code).hexdigest()
            print(digest, name)
            print(digest, name, file=manifest)
            if digest != expected:
                print("Warning: compiler output differs from the measurement build.", flush=True)
            binaries.append(code)
    return binaries


def renderer(out, binaries):
    draw = ct.CDLL(str(out / "paired.dll")).render
    ptr, integer, blob = ct.c_void_p, ct.c_int, ct.c_char_p
    draw.restype = ct.c_int32
    draw.argtypes = [ptr, ptr, ptr, integer, integer, integer, blob, integer, blob, integer]
    a, b = binaries
    images = np.empty((2, 2160, 3840, 4), np.uint8)

    def compare(frame, first):
        x, y, pixels = bgra(frame)
        if pixels.shape != (1472, 2592, 4) or pixels.dtype != np.uint8 or not pixels.flags.c_contiguous:
            raise ValueError("Expected contiguous BGRA8 input")
        times = np.empty(16, np.float64)
        hr = draw(pixels.ctypes.data, images.ctypes.data, times.ctypes.data,
                  first, x, y, a, len(a), b, len(b))
        if hr:
            raise RuntimeError(f"D3D11 comparison failed: 0x{hr & 0xffffffff:08x}")
        if not np.isfinite(times).all() or times.min() <= 0 or images[..., 3].min() != 255:
            raise RuntimeError("Invalid timestamps or incomplete output")
        changed = np.count_nonzero(images[0] != images[1])
        return images, times, changed

    return compare


def run(out, compare):
    with (out / "offscreen.csv").open("x", newline="", encoding="ascii") as f:
        w = csv.writer(f)
        w.writerow(["seed", "family", "first", "max_diff", "changed"] +
                   [f"ms{i}" for i in range(16)])
        for i, (seed, family) in enumerate(still_cases()):
            first = (i//4 + i%4) % 2
            images, times, changed = compare(still(seed, family), first)
            maximum = np.max(np.abs(images[0].astype(np.int16) - images[1])) if changed else 0
            w.writerow([seed, family, first, maximum, changed, *times])
            if changed:
                raise ValueError(f"Output mismatch at seed {seed}")
            if (i+1) % 12 == 0:
                f.flush()
                print(f"Still images: {i+1}/144", flush=True)

    t = np.arange(16)
    with (out / "motion.csv").open("x", newline="", encoding="ascii") as f:
        w = csv.writer(f)
        w.writerow(["seed", "t", "old_ms", "new_ms", "pixel_diff", "motion_diff", "changing_bytes"])
        for seed in range(84036, 84044):
            previous = None
            for index in range(4):
                first = (seed+index) % 2
                images, times, changed = compare(motion(seed, index), first)
                arms = first ^ ((t ^ (t >> 1)) & 1)
                medians = [np.median(times[arms == k]) for k in (0, 1)]
                delta_diff = moving = 0
                if previous is not None:
                    # Use signed differences to avoid wrapping on downward transitions.
                    delta = np.subtract(images, previous, dtype=np.int16)
                    delta_diff = np.count_nonzero(delta[0] != delta[1])
                    moving = np.count_nonzero(delta[0])
                w.writerow([seed, index, *medians, changed, delta_diff, moving])
                if changed or delta_diff or (index and not moving):
                    raise ValueError(f"Motion regression at seed {seed}, frame {index}")
                previous = images.copy()
            f.flush()
            print(f"Motion sequence {seed} passed", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True, help="new directory for compiled files and results")
    parser.add_argument("--compile-only", action="store_true")
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    binaries = build(out)
    if not args.compile_only:
        run(out, renderer(out, binaries))
        print("Matched 144 still images, 32 motion frames and 24 signed temporal differences.")


if __name__ == "__main__":
    main()
