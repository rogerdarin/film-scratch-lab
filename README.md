# Film Scratch Lab

> This is a worked case study with reusable code, tuned to one transfer of one film. It accepts only MKV files with 1488 x 1080 video at 25 fps that meet the [full input requirements](docs/developer-guide.md#on-a-matching-clip), and it will not run on other footage without adaptation.

**When is a white line part of the picture?**

A bright line kept appearing down the left side of a digital copy of *Durch die Wüste* (1936). Sometimes it stayed for minutes. For most of the film it was gone. Blurring the whole strip would have put more than an hour of good pictures at risk.

This is the case study and working code behind the restoration. The most useful lesson came from a door.

## Two decisions in one shot

Around **29 minutes and 11 seconds**, a thin scratch ran near the left margin. Farther right, the software had also picked out the bright studs on a door. Turning the repair up or down for the whole shot would have sacrificed one of those details.

![The 134-frame shot. A thin repair remains active throughout, while the reviewer protects the door for 101 frames and restores its detail in 75.](docs/door.svg)

We kept the original door and treated only the narrow line near column 58. Here are the two overlapping instructions from the [edit list](examples/film.txt).

```text
thin   00:29:09.72 00:29:15.08 58
skip   00:29:10.92 00:29:14.96
```

This is the lower left part of the shot, before and after. The line runs down the wall. The studs are on the right.

![Door shot in motion, 5.4 seconds. Left the original with a thin bright line on the wall. Right the restored picture without the line and with the door studs intact.](docs/door-shot.webp)

*Crop from a video made to inspect the repair. It was encoded again for this page and is not a direct export of the finished film.*

`skip` protects the original picture from the automatic pass. The explicit `thin` instruction can still act inside a strip just 17 pixels wide. A restorer can change either decision without touching the detector.

## What the neighbouring frames tell us

![Three synthetic sequences with identical middle frames. A moving highlight travels with a wall, a stationary highlight stays steady and a scratch flickers as the wall moves.](docs/trace.svg)

All three middle frames are **pixel for pixel identical**. Watch how the bright line moves relative to the stripes. A reflection follows the wall. A scratch can stay in the same column while the picture moves underneath it.

There is a catch. A steady scratch on a still wall can look exactly like a painted stripe. The [motion experiment](tests/experiment.cpp) includes that case. The software leaves the stripe alone and misses the scratch. That is a decision a person should be able to revisit.

## Try a repair

You need Python 3.9+, a C++17 compiler named `c++`, zlib, and FFmpeg with libx264 and ffprobe.

On a Mac, Apple's command line tools provide Python, the compiler and zlib.

```sh
xcode-select --install
```

FFmpeg is available through [Homebrew](https://brew.sh).

```sh
brew install ffmpeg
```

Then run the demo from the project directory.

```sh
python3 -I demo.py
```

The demo draws a moving landscape, adds a scratch and gives the damaged video to the automatic pipeline. The clean picture stays separate until scoring. Everything runs locally. You need no footage or additional Python packages.

![Same synthetic crop at 1.68 seconds, showing a white scratch, the decoded automatic repair and the known clean reference.](docs/comparison.png)

Look closely at the curved stripes near the bottom. A little disturbance survives where the line crossed them. Across these 84 frames, mean squared brightness error in the 56-column test strip fell from **399.88 to 10.55**. Every pixel outside the strip stayed unchanged. These figures describe this generated test alone.

Open `demo-output/input.mkv` and `demo-output/repaired.mkv` to compare them in motion. `demo-output/repaired.csv` records what the program decided on each frame.

## Build on it

The reference implementation follows one **1,488 × 1,080, 25 fps** transfer. It includes the C++ repair engine, both fitted predictors, the Python driver and the review rules. Apart from the short clip above, the film and its saved pixel patches are not included, so the historical master cannot be recreated exactly from this repository.

- [Inside the restoration](docs/case-study.md) covers the difficult shots, the training data and the limits of the evidence.
- [How it compares with DeScratch](docs/case-study.md#how-it-compares-with-descratch) reports where this program does better and where it does worse.
- [Run and adapt the code](docs/developer-guide.md) maps the source, the report and the tests, with a starting point for a Mac app.
- [Follow a decision](docs/thresholds.md) explains why a 41-frame gap can be bridged and a 42-frame gap cannot, and which settings belong to this scan.
- [Look up the 43 model inputs](docs/features.md) connects every measurement to its C++ expression and position in a training record.
- [Fit a predictor](docs/training.md) shows how to make new training pairs and check an exported model.

If you build a Mac app around this, start with the door. Let someone play the shot, see exactly which pixels would change and protect one detail while repairing another.

## Related work

[DeScratch](https://github.com/vapoursynth/descratch) by Alexander Balakhnin (Fizick) is an established, more general filter for vertical scratches and a good first choice for most films. It works on one frame at a time. Film Scratch Lab explores a narrower question: can neighbouring frames show whether a bright line is damage or part of the scene?

## Credits

Roger Darin directed the project and made the final decisions. ChatGPT (OpenAI) wrote the code. Claude (Anthropic) reviewed and tested it and wrote the comparison with DeScratch.

## Licence

Film Scratch Lab is released under the [MIT License](LICENSE).

The film clip [docs/door-shot.webp](docs/door-shot.webp) is not covered by that licence. It is a short quotation from *Durch die Wüste* (1936), shown to explain the repair. The rights to the film remain with their holders.
