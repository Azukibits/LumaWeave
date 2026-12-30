"""Run the interactive-desktop checks on a 3840 x 2160 SDR primary display."""
from pathlib import Path
import subprocess
import sys

CASES = (
    "ui slot stats hud cursor static light base edge-old edge edge-4k "
    "edge-pacing light-pacing light-4k fine fine-4k history borderless 2k 4k blt"
).split()
EXPECTED = {
    "light": (0, 0), "base": (1, 0), "edge-old": (2, 0), "edge": (2, 1),
    "static": (2, 1), "edge-4k": (-1, 0), "edge-pacing": (2, 1)
}


def main():
    binary = Path(sys.argv[1] if len(sys.argv) > 1 else "build/LumaLive.exe").resolve(strict=True)
    for tag in CASES:
        result = subprocess.run([binary, "--test-" + tag], cwd=binary.parent,
                                capture_output=True, timeout=35)
        if result.returncode:
            raise RuntimeError(f"{tag} exited with {result.returncode}: {result.stdout[-400:]!r}")
        if tag in EXPECTED:
            path, packed = EXPECTED[tag]
            if (f"actual {path}".encode() not in result.stdout or
                    f"packed_edge {packed}".encode() not in result.stdout):
                raise RuntimeError(f"{tag}: unexpected rendering path")
        if tag == "static" and b"green=75" not in result.stdout:
            raise RuntimeError("initial static frame missing")
        print("PASS", tag, flush=True)


if __name__ == "__main__":
    main()
