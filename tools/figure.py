"""Recreate the README's three-panel measurement from a demo directory."""

import argparse
import base64
from pathlib import Path
import subprocess as sp
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
FRAME = 42
FF = ["ffmpeg", "-v", "error", "-nostdin"]
REGION = "crop=384:540:28:110,scale=in_range=tv:out_range=pc,format=gray"
PNG = ["-frames:v", "1", "-threads", "1", "-c:v", "png", "-f", "image2pipe", "-"]


def render(folder, output):
    """Rebuild the three-panel PNG at output from a matching demo folder.

    Decode frame 42 of each clip, generate the clean counterpart separately,
    then apply the same crop and range mapping. Inkscape writes the result.
    """
    pictures = []
    for name in ("input.mkv", "repaired.mkv"):
        pictures.append(
            sp.check_output(
                FF + ["-i", folder / name, "-vf", f"select='eq(n,{FRAME})',{REGION}"] + PNG
            )
        )
    with TemporaryDirectory() as work:
        exe = Path(work) / "target"
        sp.run(
            ["c++", "-std=c++17", "-O2", ROOT / "examples/target.cpp", "-o", exe], check=True
        )
        with sp.Popen([exe, "clean"], stdout=sp.PIPE) as proc:
            for _ in range(FRAME + 1):
                raw = proc.stdout.read(1488 * 1080 * 3 // 2)
            while proc.stdout.read(1024 * 1024):
                pass
            if proc.wait():
                raise RuntimeError("Target generation failed")
        pictures.append(
            sp.check_output(
                FF
                + [
                    "-f",
                    "rawvideo",
                    "-pix_fmt",
                    "yuv420p",
                    "-s",
                    "1488x1080",
                    "-i",
                    "-",
                    "-vf",
                    REGION,
                ]
                + PNG,
                input=raw,
            )
        )
        doc = [
            '<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="1260" height="688">',
            '<rect width="1260" height="688" fill="#faf7ef"/>',
        ]
        for i, (name, picture) in enumerate(
            zip(("Scratched", "Automatic repair", "Clean reference"), pictures)
        ):
            x = 36 + 402 * i
            doc.append(
                f'<text x="{x}" y="54" font-family="DejaVu Serif" font-size="33" fill="#152729">{name}</text>'
            )
            doc.append(
                f'<image x="{x}" y="80" width="384" height="540" xlink:href="data:image/png;base64,{base64.b64encode(picture).decode()}"/>'
            )
            if not i:
                doc.append(f'<path d="M{x + 183} 62h18l-9 13z" fill="#a24c21"/>')
        doc += [
            '<text x="36" y="663" font-family="DejaVu Sans" font-size="22" fill="#784020">Synthetic pan   /   1.68 seconds</text>',
            '<text x="1224" y="663" text-anchor="end" font-family="DejaVu Sans" font-size="22" fill="#152729">Same crop from all three frames</text>',
            "</svg>",
        ]
        svg = Path(work) / "figure.svg"
        svg.write_text("\n".join(doc), encoding="utf-8")
        sp.run(["inkscape", svg, "--export-filename=" + str(output.resolve())], check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("demo", type=Path, nargs="?", default=Path("demo-output"))
    parser.add_argument("out", type=Path, nargs="?", default=ROOT / "docs/comparison.png")
    args = parser.parse_args()
    render(args.demo, args.out)
