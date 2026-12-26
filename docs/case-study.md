# Restoring a narrow white scratch

[Film Scratch Lab](../README.md) · [Developer guide](developer-guide.md) · [Training notes](training.md)

## The source

The starting point was a digital copy of *Durch die Wüste* (1936), running 1 hour, 24 minutes and 23.84 seconds. That is 126,596 pictures at 25 per second. The picture measured 1,488 × 1,080 pixels. Intermittent damage appeared as a thin white streak, sometimes solid, sometimes broken into bright flecks. Its appearance alone cannot tell us which physical film element was damaged.

The mark tended to sit in the left part of the frame. Over a plain wall it stood out. Over white cloth the same line could almost disappear. In a market scene a long row of highlights could look suspiciously similar. A small change in a single image might look fine paused and shimmer badly in motion.

We used three practical tests. Would the mark still be distracting at normal speed? Had a real object lost detail? Could we show exactly where the program had changed the picture?

## Five decisions from the film

| Time | What mattered | Decision |
|---|---|---|
| 03:24.16 and 48:00.28 | Two confirmed marks fell far from the usual search area. | Supply columns 1,137 and 1,064 for just 73 and 19 frames. A supplied position still needs pixel evidence. |
| 19:26.76 | Repeating lattice detail attracted the detector. | Return to the original for the reviewed interval. The earlier pass had altered 67 frames there. |
| 26:42.40 | A thin mark was visible underwater. The last underwater frame shifted sideways. | Follow column 51, switch to 56 for one frame, then stop exactly at the cut. |
| 29:10.92 | Studs on a door and a fine scratch occupied different columns of the same picture. | Restore the door and allow the fine repair near column 58. |
| 1:00:31.00 | A visible residual crossed a fold in a robe. Increasing the strength globally risked flattening the fabric. | Follow the local slope in the lower picture for six seconds. Ease the correction in and out. |

The full [decision file](../examples/film.txt) also protects the closing credits from 1:23:24.64 to 1:24:05.20. The original restoration verified all 1,014 of those frames against the source. Titles, fences, carved decoration and bright clothing make particularly good tests of false alarms.

The [overview](../README.md) shows this shot in motion.

![The door shot with the thin-line instruction, protected interval and the six separate runs of edits that were reversed.](door.svg)

Each orange run marks consecutive frames in which an initial repair was undone. The six lengths are 1, 23, 17, 13, 19 and 2 frames. This is why the protected interval spans 101 frames while only 75 needed their detail put back. At the same time, the thin mark could be treated wherever the image supported it.

## How the automatic pass works

1. **Find candidates.** Compare narrow bright features with the picture on both sides. Combine evidence from many rows and nearby frames. Store the estimated position, possible shot changes and weaker hints separately.
2. **Ask what moves.** Match the picture beside a suspected scratch, then compare the movement of the line with that match. A moving edge can cross several pixels between frames. Looking only at the previous column would make it appear to blink. A steady line in a static shot calls for caution.
3. **Consider the whole shot.** Allow a short gap in convincing evidence. Reject isolated proposals surrounded by rejections. Freeze each set of decisions before the next pass so one recovered frame cannot keep a chain of recoveries going.
4. **Look for another view.** The camera or actor may have moved the hidden detail into view. Search up to 32 frames on each side, stopping at detected cuts. When at least two well-matched, clear samples exist for a pixel, exclude covered samples from its temporal estimate.
5. **Estimate the brightness.** Compare nearby views with an interpolation that follows the local edge. Two small fitted tree ensembles estimate how much brightness to subtract. Disagreement over textured surfaces reduces the correction. Further checks look for a flickering remnant and protect fine detail.
6. **Review, render and check.** Apply interval decisions to the output pictures. The original frames remain the basis for matching. Decode the lossless render and compare its frame checksums and timestamps with the plan. Play difficult shots in motion.

## What the numbers mean

There was no clean second print to compare with the entire film. We ran separate tests of finding a scratch and reconstructing a known missing picture.

**Finding the line.** During development, we added artificial damage to 15 excerpts of 84 frames each. We counted a hit when either proposed column lay within six pixels of the known line, before the motion checks. The scanner located 1,092 of 1,260 strong marks (86.7%) and 328 of 1,260 faint ones (26.0%). These are frame counts from a single transfer. Faint damage remains an obvious weakness.

**Repairing a known position.** On those tests we could also supply the true path and compare the output with the undamaged pixels. Mean squared luma error fell from 560.965 to 42.664 for the strong marks and from 45.124 to 7.229 for the faint ones. Supplying the position bypassed the hardest part of the faint test. These scores cannot predict automatic performance on unseen footage.

**Reviewing the result.** In the final review of the full film, 1,031 distinct pictures differed from the first complete restoration. The review put back source detail in 581 pictures, treated a thin line in 399 and refined the robe in 150. The groups overlap. These counts describe the extent of the editing. Visual judgement determined which changes to keep.

## How it compares with DeScratch

[DeScratch](https://github.com/vapoursynth/descratch) is an established filter for vertical scratches. It judges every frame on its own. We ran both programs on the same excerpts of this film and gave DeScratch the same search columns, 116 to 320. Lower numbers are better throughout.

| Test | DeScratch, careful | DeScratch, strong | Film Scratch Lab |
|---|---:|---:|---:|
| Artificial scratch, damage left over (mean of four excerpts) | 6.2% | 2.5% | 6.4% |
| Real scratch at 24:13, rows with a bright line in the original column (84% before) | 27% | 50% | 13% |
| The same within two columns (95% before) | 49% | 67% | 18% |
| Real scratch at 58:54, original column (58% before) | 23% | 37% | 8% |
| The same within two columns (73% before) | 40% | 52% | 16% |
| Real scratch at 1:00:45, original column (36% before) | 30% | 36% | 12% |
| The same within two columns (49% before) | 43% | 48% | 20% |
| Ten passages judged clean, frames with a change over four brightness levels, out of 500 | 42 | 261 | 88 |

On all three film excerpts, fewer rows kept a bright peak at the original line position after Film Scratch Lab. That measurement can miss a remnant a pixel or two away, so the table also shows a wider one. The wider one can count genuine edges as well. Neither can tell us whether the repair preserved the texture underneath.

On the artificial scratch Film Scratch Lab was no better than the careful setting and clearly behind the strong one. It also changed more clean frames than the careful setting. All 88 fell into three passages: the lattice at 19:27, the door studs at 29:11 and an opening door at 30:46. A person had to put that detail back. The counts are the same whether we look only at the searched columns or at the whole picture. The ten passages were selected by hand, so the counts are not an error rate for the film.

Read these figures with four reservations.

- The predictors in Film Scratch Lab were fitted on this film, which helps it.
- The two DeScratch settings were the best we found among 4,331 combinations, judged on these same excerpts. That helps DeScratch.
- Several scratch-free passages were chosen because they were known to be difficult for Film Scratch Lab.
- The artificial scratch is a simple soft line. Real damage is less regular.

The strong setting had the best removal of the artificial scratch. The careful one had the best removal among settings that changed no more than 100 pixels per frame on samples of the clean passages. The script reruns these two settings. The search itself is not part of this project.

The settings and the exact times are in [compare.py](../tools/compare.py). It runs an installed copy of DeScratch and contains none of its code. The figures come from DeScratch 4.0 and VapourSynth 82 on Linux. You need Python 3.12 or later and the same transfer of the film as an MKV with 126,596 frames at 1,488 × 1,080 and 25 fps. A different copy will give different results.

Create a separate environment first.

```sh
python3 -m venv .venv
```

Install the three packages in it.

```sh
.venv/bin/pip install numpy vapoursynth vapoursynth-descratch
```

Then run the comparison.

```sh
.venv/bin/python tools/compare.py "film.mkv"
```

## What can be repeated here

The repository contains a consolidated implementation of the method, both fitted predictors and the editing decisions. The historical workflow also recognised exact source frames from two earlier samples and reused saved pixel repairs on 2,141 pictures. Those patches and the film itself are outside this release, apart from the short clip of the door shot in the [overview](../README.md). The public program uses its automatic estimate wherever the original workflow had that extra information.

The [84-frame demo](../demo.py) is a separate, reproducible end-to-end test. Its clean reference is held back from the detector and renderer. The [motion experiment](../tests/experiment.cpp) isolates a different question by giving the program the candidate column and testing whether it should act. It deliberately pairs the short-event motion check with the local thin-line repair. In production the thin-line operation requires an explicit instruction.

The consolidated driver also processed a private 834-frame excerpt, changing 785 frames and leaving 49 untouched. That excerpt contributed to development. The test established that the new driver processed the clip and verified its output. It provides no independent evidence about a different film.

“Lossless” means the codec preserves the pixels the program sends it. Only an undamaged reference could tell us exactly what was hidden by a real scratch.
