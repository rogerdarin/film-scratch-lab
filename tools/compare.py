#!/usr/bin/env python3
"""Compare Film Scratch Lab with DeScratch on the case-study transfer.

Needs NumPy, VapourSynth and the separately installed DeScratch plugin. It
also needs the same transfer of the film, which is not part of this project.
"""

import argparse
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

import numpy as np
import vapoursynth as vs

ROOT = Path(__file__).resolve().parents[1]
W, H, FPS = 1488, 1080, 25
YUV = W * H * 3 // 2
WINDOW = (116, 320)  # Main search columns of Film Scratch Lab. DeScratch gets the same.
STRIP = slice(177, 233)  # Columns scored around the artificial scratch at x = 205.

# Best settings found in a search on the excerpts below, which favours DeScratch.
# strong: best removal of the artificial scratch. careful: best removal among
# settings that changed at most 100 pixels per frame on samples of CLEAN.
SETTINGS = {
    "careful": dict(mindif=3, asym=30, maxgap=60, maxwidth=5, minlen=400, keep=50, border=1),
    "strong": dict(mindif=3, asym=80, maxgap=3, maxwidth=3, minlen=60, keep=50, border=2),
}
NAMES = (*SETTINGS, "lab")

KNOWN = {"0:12:00": 720, "0:40:00": 2400, "1:05:00": 3900, "1:12:00": 4320}
REAL = {"0:24:13": 1453, "0:58:54": 3534, "1:00:45": 3645}
CLEAN = {
    "0:12:00 plain": 720,
    "0:40:00 plain": 2400,
    "1:05:00 plain": 3900,
    "1:12:00 plain": 4320,
    "0:16:58 fence": 1018,
    "1:06:07 lattice": 3967,
    "0:19:27 lattice": 1167.4,
    "0:29:11 door studs": 1751.2,
    "0:30:46 door light": 1846,
    "1:09:19 palm": 4159.4,
}


def decode(path, count, start=None):
    """Return count consecutive YUV frames as a writable uint8 array."""
    seek = [] if start is None else ["-ss", f"{max(0, start - 0.5 / FPS):.3f}"]
    data = subprocess.run(
        ["ffmpeg", "-v", "error", "-nostdin", *seek, "-i", path, "-map", "0:v:0"]
        + ["-frames:v", str(count), "-fps_mode", "passthrough"]
        + ["-pix_fmt", "yuv420p", "-f", "rawvideo", "-"],
        stdout=subprocess.PIPE,
        check=True,
    ).stdout
    frames = np.frombuffer(data, np.uint8).reshape(-1, YUV).copy()
    if len(frames) != count:
        raise RuntimeError(f"Expected {count} frames, got {len(frames)}.")
    return frames


def luma(frames):
    """View the brightness plane of each YUV frame as (frame, row, column)."""
    return frames[:, : W * H].reshape(-1, H, W)


def lab(frames, tmp):
    """Run the unchanged public program on a lossless clip and return its luma."""
    clip, out = tmp / "clip.mkv", tmp / "lab.mkv"
    for old in tmp.glob("*"):
        old.unlink()
    subprocess.run(
        ["ffmpeg", "-v", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p"]
        + ["-s", f"{W}x{H}", "-r", str(FPS), "-i", "-", "-c:v", "libx264"]
        + ["-qp", "0", "-preset", "ultrafast", clip],
        input=frames.tobytes(),
        check=True,
    )
    run = subprocess.run(
        [sys.executable, "-I", ROOT / "restore.py", clip, out],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
    )
    if run.returncode:
        sys.exit(run.stdout.decode(errors="replace")[-600:])
    return luma(decode(out, len(frames)))


def descratch(pictures, settings):
    """Run the installed DeScratch plugin on bright marks in the shared window."""
    blank = vs.core.std.BlankClip(
        format=vs.YUV420P8, width=W, height=H, length=len(pictures), fpsnum=FPS, fpsden=1
    )

    def fill(n, f):
        frame = f.copy()
        np.asarray(frame[0])[:] = pictures[n]
        return frame

    clip = vs.core.std.ModifyFrame(blank, blank, fill)
    done = vs.core.descratch.DeScratch(
        clip, modey=2, maxangle=1.0, left=WINDOW[0], right=WINDOW[1], **settings
    )
    return np.stack([np.asarray(done.get_frame(n)[0]).copy() for n in range(len(pictures))])


def add_scratch(frames, rng):
    """Paint a wandering, uneven white line near x = 205 and return a new array."""
    damaged = frames.copy()
    rows, x = np.arange(H), 205.0
    for frame in damaged:
        x += rng.normal(0, 0.5)
        x += (205 - x) * 0.1
        pattern = np.interp(rows, np.linspace(0, H, 28), rng.random(28))
        alpha = np.clip(rng.uniform(0.25, 0.95) * (pattern * 1.5 - 0.15), 0, 0.95)
        centre = x + (rows - 555) * 0.00265
        shape = np.exp(-(((np.arange(W)[None] - centre[:, None]) / 2.0) ** 2))
        y = frame[: W * H].reshape(H, W).astype(np.float32)
        y += alpha[:, None] * shape * (238 - y).clip(0)
        frame[: W * H] = np.rint(y).astype(np.uint8).ravel()
    return damaged


def left_over(result, clean, damaged):
    """Return the share of the added squared error that remains, in per cent."""
    error = lambda p: ((p[:, :, STRIP].astype(int) - clean[:, :, STRIP]) ** 2).mean()
    return 100 * error(result) / error(damaged)


def line_rows(source, result, reach=0):
    """Return the share of rows that still stand out at the source line.

    With reach, a row counts if any column up to that distance passes. This
    finds a remnant beside the line, but can also count genuine edges.
    """
    share = []
    for a, b in zip(source[:, 60:1020].astype(int), result[:, 60:1020].astype(int)):
        ridge = lambda p, x: np.minimum(p[:, x] - p[:, x - 6], p[:, x] - p[:, x + 6])
        x = max(range(166, 245), key=lambda q: ridge(a, q).mean())
        bright = [ridge(b, x + d) > 5 for d in range(-reach, reach + 1)]
        share.append(np.any(bright, axis=0).mean())
    return 100 * float(np.mean(share))


def changed(source, result):
    """Count frames with a change over four levels, in the window and anywhere."""
    moved = [abs(b.astype(int) - a) > 4 for a, b in zip(source, result)]
    window = slice(WINDOW[0], WINDOW[1] + 1)
    return sum(bool(m[:, window].any()) for m in moved), sum(bool(m.any()) for m in moved)


def known(film, tmp):
    """Score repairs of an artificial scratch against the untouched pictures."""
    print("\nArtificial scratch: damage left over, per cent")
    rng, total = np.random.default_rng(1936), []
    for name, start in KNOWN.items():
        clean = decode(film, 84, start)
        damaged = add_scratch(clean, rng)
        y, truth = luma(damaged), luma(clean)
        results = [descratch(y, s) for s in SETTINGS.values()] + [lab(damaged, tmp)]
        total.append([left_over(r, truth, y) for r in results])
        row(name, total[-1], "{:.1f}")
    row("Mean", np.mean(total, axis=0), "{:.1f}")


def real(film, tmp):
    """Measure how much of three genuine scratches remains visible."""
    print("\nReal scratch: rows in which the line stands out, per cent")
    for name, start in REAL.items():
        frames = decode(film, 250, start - 4)
        y, repaired = luma(frames)[100:150], lab(frames, tmp)[100:150]
        results = [descratch(y, s) for s in SETTINGS.values()] + [repaired]
        for reach, label in ((0, name), (2, "  within two columns")):
            before = line_rows(y, y, reach)
            values = [line_rows(y, r, reach) for r in results]
            row(f"{label} ({before:.0f} before)", values, "{:.0f}")


def clean(film, tmp, names=None):
    """Count changed frames in passages judged free of scratches in the window."""
    print("\nNo scratch in the window: frames changed there / anywhere, of 50")
    total = []
    for name, start in CLEAN.items():
        if names and name not in names:
            continue
        # Four seconds of context let the lab see the shot around the scored frames.
        frames = decode(film, 250, start - 4)
        y, repaired = luma(frames)[100:150], lab(frames, tmp)[100:150]
        results = [descratch(y, s) for s in SETTINGS.values()] + [repaired]
        total.append([changed(y, r) for r in results])
        row(name, [f"{a}/{b}" for a, b in total[-1]], "{}")
    row(f"Sum, of {50 * len(total)}", [f"{a}/{b}" for a, b in np.sum(total, axis=0)], "{}")


def row(name, values, style):
    """Print one aligned result line."""
    print(f"  {name:<34}" + "".join(f"{style.format(v):>10}" for v in values), flush=True)


TESTS = {"known": known, "real": real, "clean": clean}


def main():
    """Run the selected tests on one film and print the three tables."""
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("film", type=Path, help="the 126,596-frame transfer as .mkv")
    p.add_argument("--test", choices=TESTS, help="run one test only")
    args = p.parse_args()
    if not hasattr(vs.core, "descratch"):
        sys.exit("DeScratch is missing. Install it with: pip install vapoursynth-descratch")
    print(f"  {'':<34}" + "".join(f"{n:>10}" for n in NAMES))
    with TemporaryDirectory(prefix="compare-") as work:
        for name, test in TESTS.items():
            if args.test in (None, name):
                test(args.film, Path(work))


if __name__ == "__main__":
    main()
