# Why the engine accepts or rejects a line

[Overview](../README.md) · [Developer guide](developer-guide.md) · [Model inputs](features.md) · [Case study](case-study.md)

A line can survive the scan and still leave every pixel untouched. To investigate a missed repair, first find the frame in the [decision CSV](developer-guide.md). An absent column points to the scanner. A nonzero decision points to a veto. If the column survived, check the user instructions, the available neighbouring views and the size of the proposed correction.

The numbers below fall into three groups. **Transfer settings** describe this particular copy of *Durch die Wüste*. **Heuristics** trade missed damage against lost picture detail. Their exact values are working choices to retest on other scans. **Format and buffer limits** keep the readers, engine and fitted tables in agreement. The code records what each comparison does. The experiments do not establish that any of the heuristic values is optimal.

Columns and rows start at zero. One frame is 40 ms at 25 fps. A luma difference of 5 means five steps in an 8-bit plane. Detector responses, matching costs and counts have their own units. Treat a response of 60 as a score on that detector’s scale.

## Start with the transfer settings

| Where | Setting | Effect on a different scan |
|---|---|---|
| [Frame layout and main scan](../engine/core.cpp) | 1,488 × 1,080, planar 8-bit 4:2:0. The scanner copies the first 368 luma columns and tests centres 116 through 320. | Moving the crop can move a scratch out of the entire main search. Update the strip width, margins and the track classification together. |
| [Track classification](../engine/continuity.py) | Persistent lines outside the main range are eligible only at 570–620, inclusive. The second scratch crossed the sky near 583. | Other persistent positions receive veto 8 when the local decision was 0, 2, 3 or 4. A burst has a separate test. The slot alone cannot tell you the track type. |
| [Centre by row](../engine/repair.hpp) | For an automatic primary, round `x + (y − 555) × 0.00265`. The unrounded centre shifts about 2.86 pixels from top to bottom. | A different tilt can leave two thin edges. Measure the path at several heights. The active second slot and a manual primary use a fixed centre here. [Finishing](../engine/finish.hpp) also contains a tilt calculation, so changing `center` alone is insufficient. |
| [Reviewed intervals](../examples/film.txt) | Times and columns refer to one cut. The lower-robe refinement uses a separate tilt anchor at row 720. | Leave these instructions out when trying another film. Even one added title card can displace every later edit. |

## How the scanner collects evidence

In [core.cpp](../engine/core.cpp), a possible cut needs **both** a mean absolute change above 37 and more than 37% of sampled positions changing by over 40. The samples come from the left strip. A flash can split a shot and a cut elsewhere in the picture can go undetected. Some early scoring windows span a cut. The motion checks, gap repair and donor search respect the detected boundaries.

The main scan first looks ten frames each way. For each frame it counts the largest response within seven columns of the proposed centre. In a full 21-frame window at least 12 local peaks must reach 22 and at least 5 must reach 38. The weighted column score must also reach `115 × window length`. At a clip boundary the two counts use `max(6, length × 4 // 7)` and `max(3, length // 4)`, with integer division. Raising the count requirements makes brief lines harder to detect.

A later check looks 40 frames each way. It needs at least 24 positions within 18 columns, with at least `max(4, hits // 10)` reaching strength 60. Accumulated changes in strength must reach `4 × hits`, with each difference capped at 35. A bright, steady architectural edge can pass the strength test and still fail the variation test.

The [wide scan](../engine/wide.hpp) also checks the picture beyond the main strip. Its peak search requires at least three contributing bands and a strength above 58 after subtracting local background. Lowering that cut-off admits more narrow objects for the later motion checks. The [supplementary search](../engine/secondary.hpp) can fill in weak stretches of the left line. Check which search supplied the column before changing a threshold.

[Short bursts](../engine/burst.hpp) use bins two pixels wide. The search needs at least 16 primary proposals in the surrounding ±125 frames. For a candidate of strength `v ≥ 130`, let `p` be the larger nearby peak seven frames earlier or later. The score `100 × v − 82 × p` must reach 9,100. At least three of the seven central frames need a nearby peak of 117 or more. A second count checks that three provisional positions agree within 14 full-resolution pixels. A moving highlight can pass these comparisons, which is why the next step checks picture motion.

## Is the line travelling with the picture?

[Motion checks](../engine/motion.hpp) compare positions 1, 2, 3, 5 and 7 frames away in both directions. Columns at or beyond the margins `x ≤ 73` and `x ≥ W − 73` receive veto 6. The comparison needs undamaged space beside the proposed line.

- A sideways shift counts as motion when its magnitude is at least two pixels and the unshifted error exceeds `1.17 × fitted error + 0.48`. This requires a useful improvement even when both errors are small.
- If the line repeatedly follows the picture, a burst receives veto 1. The test for a persistent scratch also weighs agreement of the vertical pattern. A burst needs at least three comparison pairs, two supported pairs and evidence of flicker. Two variation votes normally suffice for the flicker flag. One can suffice if its strength exceeds both 2.8 and 21% of the reference level. Further safeguards apply to still pictures.
- [Independent support](../engine/support.hpp) gives persistent lines up to five frames on each side plus the current frame. Three isolation scores of at least 70 suffice. Outside a pan, five scores of at least 44 also suffice. The stricter pan rule protects passing texture.
- The scroll check requires three qualifying vertical speeds agreeing within 0.85 pixels per frame. This helps protect lettering that moves as a group.

## A worked example of the 8, 42 and 3 rule

A line flickers over a robe. Some frames have weak evidence, but the same column is well supported on either side. [Continuity](../engine/continuity.py) can reinstate a proposal with veto 2, 3 or 4. It cannot create a missing proposal or reverse a motion, scrolling, margin or position veto.

The search stays in the shot, looks up to 60 frames each way and counts at most one matching track per frame, within eight columns. It reads a frozen copy of the local decisions.

```python
min(accepted_per_side) >= 8
sum(nearest_distance) <= 42
3 * motion_vetoes < sum(accepted_per_side)
```

All three conditions must hold. Suppose frames 100 and 142 are the closest accepted frames around frame 120. The distances are 20 and 22. Their sum is 42, so the **41 intervening frames** are within the gap limit. Moving the later anchor to 143 puts the gap outside the limit. At 25 fps the allowed anchor separation is 1.68 seconds.

Now assume nine acceptances on each side. Five motion or scrolling vetoes pass the last test because 15 is less than 18. Six fail because 18 equals 18. Seven acceptances on one side would fail the first test even with dozens on the other. These checks prevent a strong run on one side from filling a long or disputed interval.

The second pass reads another frozen copy and challenges isolated acceptances. It looks 25 frames each way within 20 columns. Veto 7 requires at least ten rejections and at least `3 × (accepted + 1)` rejections. Neither pass can propagate its own decisions through the shot. [Continuity tests](../tests/test_motion.py) exercise the gap boundary, cuts and vetoes.

## Which neighbouring views can contribute?

[Reconstruction](../engine/repair.hpp) searches up to 32 frames, or 1.28 seconds, each way. It first tries distances 1, 2, 3, 5, 8, 13, 21 and 32. Two different tests govern the search.

1. **Can we stop searching this row?** All 25 offsets from −12 to +12 need at least two initial views costing at most 2.2, with a motion jump below 2 and a distance greater than 10.5 pixels from both scratch centres. A single poorly covered offset keeps the remaining distances in play.
2. **Can this view supply this pixel?** A clear view must be outside both masks, have a motion jump below 3.5 and cost at most `min(12, bestCost + 2.25 + 0.45 × scene)`. Here `scene = 0.14 × min(12, horizontalTexture + verticalTexture)`. With two or more clear views, all other views drop out. With fewer, only the initial group can contribute a view that failed the clear test. A separate cost test still limits poor matches.

The jump is the sum of the absolute changes in horizontal and vertical displacement between the two neighbouring motion estimates. It helps distinguish a reliable alignment from a match that changes suddenly across a boundary. The [43 input definitions](features.md) describe what reaches the models when no suitable view exists.

## What limits the final edit?

| Step | Decision and reason |
|---|---|
| [Predict a correction](../engine/repair.hpp) | Begin with 69% of the absolute-error estimate and 31% of the squared-error estimate. In textured areas disagreement pulls the blend toward the smaller correction, or toward zero if signs differ. After clipping and tapering at the strip edges, a magnitude below 1.5 luma steps leaves the pixel alone in this pass. |
| [Check remaining flicker](../engine/residual.hpp) | Look up to three frames each way. Require at least two neighbours, eight rows with evidence of a drop and a weighted support sum of at least 10. This reduces the risk of darkening a steady bright edge. |
| [Check a persistent ridge](../engine/ridgefix.hpp) | The stronger pass requires at least 10 occupied bands, 75 clean rows, 140 qualifying rows, 80 strong rows and a span of 13 bands. The narrow pass uses its own minimums of 8 tall bands, 92 clean rows, 10 occupied bands and a span of 13. [The signature](../engine/signature.hpp) defines these counts. |
| [Reviewed thin line](../engine/edge.hpp) | Search within ±3 of the supplied column. A voting row has a peak at least 5 above both flank means, a difference of at most 26 between the means and a range of at most 10 on either flank. Require 155 votes overall and at least 22 votes in each of at least three 120-row bands. This rules out a lone highlight confined to a single band. The subtraction is capped at 68 per pixel. |
| [Reviewed robe fold](../engine/fold.hpp) | From row 435, sum `clamp(original − firstPass − 8, 0, 80)` over local columns 19–43. Below 2,600 there is too little evidence of prior darkening to locate a centre. The operation can only darken rows below 440 within the approved strip. This is a shot-specific exception. |

## Numbers that belong to the interface

- [Rules](../engine/rules.py) accept `repair` at columns 64–1,424, `thin` at 12–1,475 and `fold` at 30–1,454. The thin search moves up to three pixels and reads nine further pixels on either side. It can change at most the 17 columns centred on the request. The fold operation reads 64 columns from `x − 30` through `x + 33`. [The output check](../engine/finishing.hpp) enforces a smaller edit region from `x − 13` through `x + 15`.
- [Motion batches](../engine/decide.hpp) handle 48 central frames with seven on each side. [Render batches](../engine/render.hpp) handle 24 with up to 42 on each side. That second use of 42 describes buffer context. Changing it has no effect on the gap test in Python.
- The scanner adds 512 to the score for a persistent second track. Readers test for values at least 500 because the underlying primary code can be negative. They subtract 512 before using the primary value. The [supplementary detector](../engine/secondary.hpp) uses −1 and −2 for different proposal types. The [wide search](../engine/wide.hpp) can use −3 in the primary slot. The render report uses −90 for a supplied centre and −91 for a skipped base. These codes and the zero-based [model input order](features.md) must stay in sync across writers and readers.

When adapting the method, start with one measured line and one clean moving edge. Keep their coordinates and scoring regions fixed while comparing runs. Inspect the changed pixels and watch the clip at normal speed. A lower residual alone can reward erasing a real edge.
