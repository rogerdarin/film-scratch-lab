"""Exercise reviewed edits, audio, subtitles, chapters and no-overwrite checks."""

import csv
from pathlib import Path
import subprocess as sp
import sys
from tempfile import TemporaryDirectory
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import restore
from restore import media, rules


class EditTests(unittest.TestCase):
    """Exercise the rule parser and the complete local transport on generated inputs."""

    def test_half_open_and_compatible(self):
        """Check that skip and thin overlap only on the shared frame."""
        b, f = rules("skip 00:00 00:00.08\nthin 00:00.04 00:00.12 51", 4)
        self.assertEqual(b, [-1, -1, -2, -2])
        self.assertEqual([item[0] for item in f], [-1, 51, 51, -1])

    def test_bad_rules_fail(self):
        """Reject invalid boundaries, margins, durations and overlapping edits."""
        for text in (
            "skip 00:00 00:00.07",
            "skip 00:00 00:01",
            "skip 00:00 00:00.08\nrepair 00:00 00:00.04 200",
            "thin 00:00 00:00.04 11",
            "repair 00:00 00:00.04 1488",
            "fold 00:00 00:00.08 230\nskip 00:00 00:00.08",
        ):
            with self.subTest(text=text), self.assertRaises(ValueError):
                rules(text, 3)

    def test_film_timeline(self):
        """Check the example intervals against the original transfer length."""
        base, finish = rules((ROOT / "examples/film.txt").read_text(encoding="utf-8"), 126596)
        self.assertEqual(base.count(1137), 73)
        self.assertEqual(base.count(1064), 19)
        self.assertEqual(sum(item[1] >= 0 for item in finish), 150)
        self.assertEqual(sum(item[0] >= 0 for item in finish), 472)
        self.assertEqual(base[125116:126130], [-1] * 1014)

    def test_transport(self):
        """Render generated pictures with silence, one subtitle and one chapter.

        Exercise every edit type, compare scan and render decisions, verify
        stream payloads and check that existing destinations are rejected.
        """
        with TemporaryDirectory() as work:
            root = Path(work)
            tool = root / "target"
            sp.run(
                ["c++", "-O2", "-std=c++17", ROOT / "examples/target.cpp", "-o", tool],
                check=True,
            )
            sub, chapters = root / "s.srt", root / "chapters"
            sub.write_text("1\n00:00:00,400 --> 00:00:01,120\nTest\n", encoding="utf-8")
            chapters.write_text(
                ";FFMETADATA1\n[CHAPTER]\nTIMEBASE=1/1000\nSTART=0\nEND=3000\ntitle=Pan\n",
                encoding="utf-8",
            )
            source = root / "Clip with spaces ü.mkv"
            media.launch(
                [
                    [tool, "input"],
                    media.FF
                    + media.raw_input()
                    + [
                        "-f",
                        "lavfi",
                        "-i",
                        "anullsrc=r=48000:cl=stereo",
                        "-i",
                        sub,
                        "-i",
                        chapters,
                        "-map",
                        "0:v:0",
                        "-map",
                        "1:a:0",
                        "-map",
                        "2:s:0",
                        "-map_chapters",
                        "3",
                        "-t",
                        "3.36",
                        "-vf",
                        "setsar=1",
                        "-c:v",
                        "libx264",
                        "-qp",
                        "0",
                        "-preset",
                        "ultrafast",
                        "-threads",
                        "4",
                        "-c:a",
                        "pcm_s16le",
                        "-c:s",
                        "srt",
                        "-metadata:s:a:0",
                        "language=deu",
                        "-n",
                        source,
                    ],
                ]
            )
            spec = root / "edits.txt"
            spec.write_text(
                (ROOT / "examples/demo.txt").read_text(encoding="utf-8")
                + "thin 00:00.80 00:01.20 220\nfold 00:01.20 00:02 220\n",
                encoding="utf-8",
            )
            scan, result = root / "plan.csv", root / "output.mkv"
            engine = restore.compile_engine(root)
            restore.run(source, scan, True, spec, engine, announce=False)
            restore.run(source, result, False, spec, engine, announce=False)
            with scan.open(encoding="utf-8") as f:
                before = list(csv.DictReader(f))
            with result.with_suffix(".csv").open(encoding="utf-8") as f:
                after = list(csv.DictReader(f))
            self.assertEqual(len(after), 84)
            self.assertEqual(before, [dict(r, changed="") for r in after])
            self.assertEqual([r["changed"] for r in after[:10]], ["0"] * 10)
            self.assertTrue(any(r["changed"] == "1" for r in after[10:20]))
            self.assertEqual(
                media.inventory(media.probe(source)), media.inventory(media.probe(result))
            )
            for stream, fmt in [("a:0", "s16le"), ("s:0", "srt")]:

                def payload(path):
                    """Extract this loop's selected audio or subtitle stream as bytes."""
                    return media.read(
                        media.FF
                        + ["-i", path, "-map", "0:" + stream, "-c", "copy", "-f", fmt, "-"]
                    )

                self.assertTrue(payload(source))
                self.assertEqual(payload(source), payload(result))
            with self.assertRaisesRegex(RuntimeError, "already exists"):
                restore.run(source, result)
            with self.assertRaisesRegex(RuntimeError, "already exists"):
                restore.run(source, source)


if __name__ == "__main__":
    unittest.main(verbosity=2)
