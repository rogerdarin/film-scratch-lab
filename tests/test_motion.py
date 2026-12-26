"""Run the small, fully synthetic scratch experiment and the continuity tests."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT.parent / "engine"))
from continuity import smooth_decisions


def decisions(reasons, cuts=(), x=220):
    """Return the first track's final codes for a fixed column and local vetoes.

    Use one synthetic plan row per reason. Each entry in cuts marks the
    first frame of a new shot. The second slot stays empty.
    """
    proposals = [(x, -1, 80, int(i in cuts), -1) for i in range(len(reasons))]
    initial = [(reason, 0, 0, 0) for reason in reasons]
    return [r[0] for r in smooth_decisions(proposals, initial)]


class ShotTests(unittest.TestCase):
    """Check shot continuity and transfer-specific vetoes without decoding video."""

    def test_supported_gap_reopens(self):
        """Eight accepted frames on each side can rescue a short weak interval."""
        self.assertEqual(decisions([0] * 8 + [2] * 3 + [0] * 8), [0] * 19)

    def test_cut_stops_the_repair(self):
        """A new shot must not supply the right-hand evidence for an earlier gap."""
        result = decisions([0] * 8 + [2] * 3 + [0] * 8, cuts=[11])
        self.assertEqual(result[8:11], [2] * 3)

    def test_motion_and_scroll_vetoes_stand(self):
        """Coherent motion and credit rolls must survive the continuity pass."""
        for code in (1, 5):
            self.assertEqual(decisions([0] * 8 + [code] + [0] * 8)[8], code)

    def test_too_much_motion_blocks_a_bridge(self):
        """Reject equality at the strict three-to-one motion test."""
        # At equality, three times the six motion votes equals 18 accepts.
        codes = [0] * 9 + [1] * 3 + [2] + [1] * 3 + [0] * 9
        self.assertEqual(decisions(codes)[12], 2)

    def test_isolated_edit_is_dropped(self):
        """Ten neighbouring rejections can veto one isolated acceptance."""
        self.assertEqual(decisions([1] * 5 + [0] + [1] * 5)[5], 7)

    def test_gap_limit(self):
        """Two anchors 42 frames apart enclose 41 missing pictures. Test both sides."""
        for n, expected in ((41, 0), (42, 2)):
            result = decisions([0] * 26 + [2] * n + [0] * 26)
            self.assertEqual(result[26 : 26 + n], [expected] * n)

    def test_transfer_specific_column_limit(self):
        """Compare a calibrated secondary line with one outside the allowed band."""
        self.assertEqual(decisions([0] * 20, x=583), [0] * 20)
        self.assertEqual(decisions([0] * 20, x=700), [8] * 20)


def run():
    """Build and run the C++ motion experiment before starting the Python tests."""
    compiler = shutil.which("c++")
    if not compiler:
        sys.exit("The experiment needs a C++17 compiler named c++ on PATH.")
    with tempfile.TemporaryDirectory(prefix="scratch-experiment-") as work:
        exe = Path(work) / "experiment"
        subprocess.run(
            [compiler, "-std=c++17", "-O2", str(ROOT / "experiment.cpp"), "-o", str(exe)],
            check=True,
        )
        subprocess.run([str(exe)], check=True)
    unittest.main(verbosity=2)


if __name__ == "__main__":
    run()
