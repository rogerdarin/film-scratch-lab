"""Produce a self-contained before/after pair and test the decoded result."""

from pathlib import Path
import argparse
import os
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
from restore import run, media


def demo(folder):
    """Build a matched pair of 84-frame clips and their per-frame report.

    The parent of folder must exist and support hard links. The generator
    keeps the clean pan out of the detector. Score the decoded output before
    creating the requested directory. Print the result and return None.
    """
    folder = folder.parent.resolve(strict=True) / folder.name
    if os.path.lexists(folder):
        raise ValueError("Choose a new output directory.")
    with TemporaryDirectory(prefix=".target-", dir=folder.parent) as temp:
        tmp = Path(temp)
        gen = tmp / "target"
        subprocess.run(
            ["c++", "-O2", "-std=c++17", ROOT / "examples/target.cpp", "-o", gen], check=True
        )
        source, output = tmp / "input.mkv", tmp / "repaired.mkv"
        encode = (
            media.FF
            + media.raw_input()
            + [
                "-c:v",
                "libx264",
                "-qp",
                "0",
                "-preset",
                "ultrafast",
                "-threads",
                "4",
                "-vf",
                "setsar=1",
                "-n",
                source,
            ]
        )
        media.launch([[gen, "input"], encode])
        run(source, output, announce=False)
        media.launch([media.raw(output), [gen, "score"]])
        folder.mkdir()
        for path in (source, output, output.with_suffix(".csv")):
            os.link(path, folder / path.name)
    print("Open the two clips in", folder)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, nargs="?", default=Path("demo-output"))
    try:
        demo(parser.parse_args().folder)
    except (ValueError, OSError, RuntimeError, subprocess.CalledProcessError) as exc:
        sys.exit(f"Demo stopped. {exc}")
