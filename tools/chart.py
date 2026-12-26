"""Pipe the experiment's --slice output here to rebuild the SVG chart."""

import html
import itertools
import sys

data = [list(map(int, row.split())) for row in sys.stdin]
if len(data) != 45 or any(len(row) != 199 for row in data):
    sys.exit("Expected three sets of 15 rows with 199 samples each.")
if not data[7] == data[22] == data[37]:
    sys.exit("The centre rows must agree.")

ink = "#152729"
accent = "#a24c21"
paper = "#faf7ef"
print(
    '<svg xmlns="http://www.w3.org/2000/svg" width="1380" height="604" viewBox="0 0 1380 604">'
)
print("<title>Same frame, different evidence</title>")
print(
    "<desc>Fifteen time steps at row 540 in three artificial clips. The first line moves with the wall. The second is stationary. The third fluctuates as the wall moves behind it.</desc>"
)
print('<rect width="1380" height="604" fill="' + paper + '"/>')


def text(x, y, msg, size, fill=ink, heading=False):
    """Emit escaped SVG text at pixel coordinates (x, y) using the chart palette."""
    face = "Georgia,DejaVu Serif,serif" if heading else "Arial,DejaVu Sans,sans-serif"
    print(
        f'<text x="{x}" y="{y}" font-family="{face}" font-size="{size}" fill="{fill}">{html.escape(msg)}</text>'
    )


text(42, 60, "Would you erase this line?", 44, heading=True)
text(
    43,
    105,
    "Each row samples the same height in a new frame. Time runs down. The marked rows are identical.",
    23,
)
panels = [
    ("Moving highlight", "Keep", "The line follows the wall."),
    ("Static highlight", "Keep", "The line stays bright and still."),
    ("Flickering scratch", "Repair", "The line varies as the wall moves."),
]
for k, (title, action, caption) in enumerate(panels):
    x = 43 + 448 * k
    text(x, 174, title, 29, heading=True)
    # Fixed contrast scale for all three charts, including the unmarked wall.
    print('<g shape-rendering="crispEdges">')
    print(f'<rect x="{x}" y="200" width="398" height="270" fill="#303030"/>')
    for j, row in enumerate(data[15 * k : 15 * (k + 1)]):
        start = 0
        for level, run in itertools.groupby(row):
            count = len(list(run))
            shade = max(0, min(255, 4 * (level - 90)))
            print(
                f'<rect x="{x + start * 2}" y="{200 + j * 18}" width="{count * 2 + 0.15}" height="18.15" fill="#{shade:02x}{shade:02x}{shade:02x}"/>'
            )
            start += count
    print("</g>")
    for point, length in [(x - 3, -14), (x + 401, 14)]:
        print(f'<path d="M{point} 335 l{length} -8 v16 z" fill="{accent}"/>')
    text(x, 514, action.upper(), 22, accent)
    text(x, 551, caption, 21)
print("</svg>")
