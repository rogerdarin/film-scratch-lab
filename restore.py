#!/usr/bin/env python3
"""Run the reference scratch pipeline on one matching Matroska clip."""

import argparse
import csv
import os
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "engine"))
import media
from continuity import smooth_decisions
from rules import rules


def compile_engine(tmp):
    """Build the single C++17 translation unit in tmp and return its executable path.

    The caller owns the directory. Keep FP contraction disabled so a multiply
    and an addition round separately on platforms that support fused operations.
    """
    exe = tmp / "scratch"
    subprocess.run(
        [
            "c++",
            "-std=c++17",
            "-O3",
            "-ffp-contract=off",
            "-pthread",
            ROOT / "engine/core.cpp",
            "-lz",
            "-o",
            exe,
        ],
        check=True,
    )
    return exe


def read_rows(path, n, width):
    """Read exactly n rows of width integer fields from an ASCII sidecar.

    Return tuples in presentation order. Fail on a missing field, extra row
    or invalid integer rather than shifting decisions onto other frames.
    """
    with path.open(encoding="ascii") as f:
        data = [tuple(map(int, line.split())) for line in f]
    media.require(
        len(data) == n and all(len(row) == width for row in data),
        f"Incomplete or malformed {path.name}",
    )
    return data


def write_rows(path, rows):
    """Create an ASCII sidecar with one space-separated record per input row.

    The parent must exist. Exclusive creation rejects stale plans. The caller
    supplies the correct field order for the consuming C++ stage.
    """
    with path.open("x", encoding="ascii") as f:
        for row in rows:
            print(*row, file=f)


def analyse(src, tmp, count, engine):
    """Scan one source twice and return proposals, local votes and final votes.

    count is the number of displayed video frames. Both decodes supply the
    original luma plane in presentation order. The scan and decision files
    in tmp must stay together for render. Rules are applied only downstream.
    """
    luma = media.decode(src) + [
        "-vf",
        "extractplanes=y",
        "-pix_fmt",
        "gray",
        "-f",
        "rawvideo",
        "pipe:1",
    ]
    plan = tmp / "plan.txt"
    print("Scanning the source", flush=True)
    with plan.open("xb") as f:
        media.launch([luma, [engine, "scan", count, tmp / "hints"]], output=f)
    proposals = read_rows(plan, count, 5)
    print("Checking motion and shot boundaries", flush=True)
    with (tmp / "motion").open("xb") as f:
        media.launch([luma, [engine, "decide", plan]], output=f)
    local = read_rows(tmp / "motion", count, 4)
    final = smooth_decisions(proposals, local)
    write_rows(tmp / "plan.txt.decisions", final)
    return proposals, local, final


def report(path, tmp, proposals, local, final, base, finish, rendered):
    """Write one CSV row per proposal and print selection and change counts.

    All input sequences share the same zero-based timeline. When rendered,
    read the action log and check exclusions and forced positions. Otherwise
    leave changed empty. An automatic acceptance alone does not imply an edit.
    """
    count = len(proposals)
    hints = read_rows(tmp / "hints", count, 2)
    # Render writes eleven integers per frame. Only its final field reports
    # whether luma changed after all user overrides and finishing steps.
    actions = read_rows(tmp / "checks.bin.actions", count, 11) if rendered else None
    changed, accepted = 0, 0
    with path.open("x", newline="", encoding="utf-8") as f:
        table = csv.writer(f)
        table.writerow(
            (
                "frame",
                "time",
                "cut",
                "x1",
                "x2",
                "local1",
                "local2",
                "decision1",
                "decision2",
                "flicker1",
                "flicker2",
                "review_x",
                "review_strength",
                "override",
                "finish",
                "changed",
            )
        )
        for i, (proposal, motion, decision, hint, base_action, finishing_op) in enumerate(
            zip(proposals, local, final, hints, base, finish)
        ):
            if (proposal[0] >= 0 and not decision[0]) or (proposal[4] >= 0 and not decision[1]):
                accepted += 1
            # Report the automatic decision and any override separately so a reviewer
            # can distinguish a veto from an explicit instruction to keep the source.
            name = (
                "auto"
                if base_action == -2
                else "skip"
                if base_action == -1
                else f"repair {base_action}"
            )
            extra = (
                f"thin {finishing_op[0]}"
                if finishing_op[0] >= 0
                else f"fold {finishing_op[1]}"
                if finishing_op[1] >= 0
                else ""
            )
            flag = actions[i][-1] if actions else ""
            if actions:
                changed += flag
                if base_action == -1 and not extra:
                    media.require(flag == 0, "An excluded picture changed.")
                if base_action >= 0:
                    media.require(actions[i][0] == base_action, "Wrong manual position.")
            table.writerow(
                (
                    i,
                    media.span(i),
                    proposal[3],
                    proposal[0],
                    proposal[4],
                    *motion[:2],
                    *decision,
                    *hint,
                    name,
                    extra,
                    flag,
                )
            )
    print(f"Automatic candidates after review: {accepted} of {count} frames.")
    if rendered:
        print(f"Verified {count} frames. Changed {changed}. Unchanged {count - changed}.")


def run(src, dest, only_scan=False, rule_path=None, engine=None, announce=True):
    """Process src into a new destination and return None after validation.

    Use Path objects on a local volume. only_scan writes a CSV. A render
    writes an MKV and a sibling CSV. rule_path selects optional UTF-8
    instructions. engine may name an already compiled test executable.
    announce controls the final path messages. Existing outputs, malformed
    rules, pipeline failures or failed verification raise before publication.
    """
    src = src.resolve(strict=True)
    dest = dest.absolute()
    media.require(src.is_file(), "Input must be a regular file.")
    required = ".csv" if only_scan else ".mkv"
    media.require(dest.suffix.lower() == required, f"Use a {required} output name.")
    csv_path = dest if only_scan else dest.with_suffix(".csv")
    media.require(
        not any(os.path.lexists(p) for p in (dest, csv_path)),
        "Output or report already exists. Choose a new name.",
    )
    media.require(dest.parent.is_dir(), "Create the output directory first.")
    for tool in ("ffmpeg", "ffprobe", "c++"):
        media.require(shutil.which(tool), f"{tool} is missing from PATH.")
    source_id = media.signature(src)
    meta = media.probe(src)
    media.color_tags(media.validate(meta))
    pts = media.timestamps(src)
    count = len(pts)
    text = rule_path.read_text(encoding="utf-8-sig") if rule_path else ""
    base, finish = rules(text, count)
    if not only_scan:
        media.require(
            b"libx264 " in media.read(["ffmpeg", "-v", "error", "-encoders"]),
            "FFmpeg must include libx264.",
        )
    with TemporaryDirectory(prefix=".scratch-", dir=dest.parent) as work:
        tmp = Path(work)
        engine = engine or compile_engine(tmp)
        proposals, local, final = analyse(src, tmp, count, engine)
        write_rows(tmp / "plan.txt.overrides", ((v,) for v in base))
        write_rows(tmp / "plan.txt.finish", finish)
        part = tmp / "picture.mkv"
        if not only_scan:
            print("Rendering and checking the lossless output", flush=True)
            media.render(engine, src, tmp, meta, pts, part)
            media.verify(src, part, engine, tmp, meta, pts)
        log = tmp / "frames.csv"
        report(log, tmp, proposals, local, final, base, finish, not only_scan)
        media.require(
            media.signature(src) == source_id, "The source changed during processing."
        )
        if rule_path:
            media.require(
                text == rule_path.read_text(encoding="utf-8-sig"), "The rules changed."
            )
        # Both files are complete before publishing. Hard links never overwrite.
        os.link(log, csv_path)
        if not only_scan:
            try:
                os.link(part, dest)
            except OSError:
                if log.samefile(csv_path):
                    csv_path.unlink()
                raise
            if announce:
                print(dest)
        if announce:
            print(csv_path)


def main():
    """Parse the CLI paths and flags, then run a single project.

    Argument errors exit via argparse. The module entry point converts
    expected processing exceptions to a nonzero exit and a short diagnosis.
    """
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("input", type=Path)
    p.add_argument("output", type=Path, help="new .mkv, or .csv for --scan")
    p.add_argument("--scan", action="store_true", help="write a CSV only")
    p.add_argument("--rules", type=Path, help="optional UTF-8 intervals")
    args = p.parse_args()
    run(args.input, args.output, args.scan, args.rules)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, RuntimeError, subprocess.CalledProcessError, OSError) as exc:
        sys.exit(f"Stopped. {exc}")
