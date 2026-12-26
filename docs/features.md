# The 43 model inputs

[Overview](../README.md) · [Developer guide](developer-guide.md) · [Thresholds](thresholds.md) · [Training](training.md)

Both predictors answer the same question for one pixel. How much of its observed brightness should we subtract? The detector has already proposed a line. The trees receive measurements of the pixel, the surrounding picture and other frames that may show the same spot.

Read the numbers as **zero-based positions** in `features[]` inside `recover` in [repair.hpp](../engine/repair.hpp). Each row below uses the label beside the corresponding C++ expression. The fitted trees address inputs by number. Changing the order silently changes the meaning of the splits, even if the array still has 43 entries.

## One pixel, two reference points

The proposed centre on row `y` is column `x`. The current pixel lies at `x + u`, where `u` runs from −12 to +12. `line[k]` means the original 8-bit luma at column `x + k`. For instance, at `u = 4` the two immediate neighbours are `line[3]` and `line[5]`. The fixed flanks remain `line[-11]` and `line[11]` across the entire row. Positive signed errors mean that the observed pixel is brighter than its reference.

**Across the gap.** Set `t = (u + 12) / 24` in floating point. The straight estimate mixes the same-row endpoints at ±12 with weights `1 − t` and `t`. The edge-following estimate uses the same weights but moves the left endpoint to row `y − 2 × edgeRise × t` and the right to `y + 2 × edgeRise × (1 − t)`. The code interpolates the rise from estimates made four rows apart. At the centre, a rise of two puts the left sample two rows above and the right sample two rows below.

**Across time.** The engine aligns neighbouring views, adjusts brightness and tests whether the sampled spot falls outside the scratch masks. [The donor rules](thresholds.md) explain which views count. Admitted samples receive an exponential weight based on matching cost, with a 1.5 multiplier for clear views. The 22nd, 50th and 78th percentiles use the first ordered sample whose cumulative weight reaches each fraction. Without samples the mean and all three percentiles use the spatial estimate. The spread and total weight start at zero.

**Local units.** The scale is `3 + 0.54 × abs(spatialError) + 0.46 × abs(medianError)`. For example, if both errors are +12, the scale is 15 and both scaled errors are 0.8. This quantity also converts a tree prediction back to luma units.

The texture measurements use offsets 11, 13, …, 29 on each side of the centre. The vertical support measurements use 17 rows, from `y − 16` through `y + 16` in steps of two, at the same centre column. Row lookups clamp at the picture boundary.

## Position and brightness

| Slot | Name and C++ expression | Interpretation |
|---:|---|---|
| 00 | `distance_px`<br>`float(abs(u))` | Distance from the estimated centre in columns. The model sees magnitude here. Side-specific evidence is supplied separately. |
| 01 | `observed_y`<br>`pixel` | Original luma code at the pixel being considered, before any reconstruction. |

## Differences from candidate repairs

| Slot | Name and C++ expression | Interpretation |
|---:|---|---|
| 02 | `spatial_error`<br>`spatialError` | Observed luma minus the interpolation that follows the local edge. A positive difference suggests a bright mark. |
| 03 | `median_error`<br>`medianError` | Observed luma minus the weighted median from aligned views. Falls back to the spatial error without usable views. |
| 04 | `linear_error`<br>`pixel - linear` | Observed luma minus the straight interpolation between columns −12 and +12 on this row. |
| 05 | `mean_error`<br>`pixel - temporalMean` | Observed luma minus the weighted mean of all admitted temporal samples. The spatial estimate is the fallback. |
| 06 | `p22_error`<br>`pixel - percentile22` | Observed luma minus the lower weighted percentile. Estimates the excess relative to a darker plausible view. |
| 07 | `p78_error`<br>`pixel - percentile78` | Observed luma minus the upper weighted percentile. Tests whether the mark is bright even against brighter views. |
| 08 | `near_error`<br>`pixel - nearMean` | Observed luma minus the weighted mean of samples one to three frames away. Use the median if their weight is at most 0.10. |
| 09 | `clear_error`<br>`pixel - clearMean` | Observed luma minus the weighted mean of accepted clear views. Use the median if their weight is at most 0.14. |

## Quality of the neighbouring views

| Slot | Name and C++ expression | Interpretation |
|---:|---|---|
| 10 | `temporal_spread`<br>`temporalStdDev` | Weighted standard deviation of aligned, brightness-adjusted samples in luma codes. Zero when the sample set is empty. |
| 11 | `clear_fraction`<br>`clearWeight / (weightSum + .01f)` | Weight of clear samples divided by the sum of total weight and 0.01. A stabilised share, with zero for no support. |
| 12 | `effective_views`<br>`weightSum * weightSum / (weightSquares + .001f)` | Squared sum of weights divided by the sum of squared weights plus 0.001. Several similar contributions score higher than one dominant view. |
| 13 | `reference_cost`<br>`referenceCost` | Lowest cost among clear views when at least two qualify, otherwise lowest cost among active matches. The default is 80 when no match survives. Lower is better. |

## Edges and texture

| Slot | Name and C++ expression | Interpretation |
|---:|---|---|
| 14 | `over_bright_side`<br>`aboveBrighter` | Observed luma minus the brighter of the fixed source flanks at offsets ±11. Positive means brighter than both sides. |
| 15 | `over_dark_side`<br>`aboveDarker` | Observed luma minus the darker fixed flank at ±11. Negative means darker than both sides. |
| 16 | `below_core_peak`<br>`peak - pixel` | Maximum source luma across the central eleven columns minus the observed pixel. Can be negative outside that core. |
| 17 | `above_core_pit`<br>`pixel - pit` | Observed luma minus the minimum across the same central eleven columns. Can be negative outside that core. |
| 18 | `flank_gap`<br>`abs(leftFlank - rightFlank)` | Absolute luma difference between the two fixed flanks at ±11. Large values suggest a boundary. |
| 19 | `aligned_gap`<br>`abs(leftSample - rightSample)` | Absolute difference between the two slope-adjusted endpoint samples at ±12. Tests how well both sides agree after accounting for edge direction. |
| 20 | `slope_magnitude`<br>`abs(edgeRise)` | Magnitude of the interpolated slope between two neighbouring estimates, measured in rows per 12 columns. |
| 21 | `horizontal_texture`<br>`horizontalTexture` | Mean absolute horizontal two-pixel difference across 20 flank samples. Captures fine detail on either side of the line. |
| 22 | `vertical_texture`<br>`verticalTexture` | Mean absolute difference between rows two above and two below at the same 20 flank positions. |
| 23 | `flank_variation`<br>`flankVariation` | Mean absolute deviation of those 20 samples from their own side's source value at distance 10. Sensitive to changing brightness along a flank. |

## Support along the line

| Slot | Name and C++ expression | Interpretation |
|---:|---|---|
| 24 | `bright_support`<br>`brightSum / 17` | Average bright excess over 17 nearby rows. Compare the central maximum with the brighter flank and clip each result to 0–90. |
| 25 | `dark_support`<br>`darkSum / 17` | Average dark deficit over the same 17 rows. Compare the darker flank with the central minimum and clip each result to 0–90. |
| 26 | `strong_row_count`<br>`strongRows` | Number of those 17 rows with bright excess of at least 12 luma codes. This field is an integer count represented as a float. |

## Local shape

| Slot | Name and C++ expression | Interpretation |
|---:|---|---|
| 27 | `min_diff_2`<br>`min(leftDiff2, rightDiff2)` | Smaller signed difference between the observed pixel and its two neighbours two columns away. Positive only when both are darker. |
| 28 | `max_diff_2`<br>`max(leftDiff2, rightDiff2)` | Larger signed difference to the same pair. A positive value needs only one darker neighbour. |
| 29 | `min_diff_6`<br>`min(leftDiff6, rightDiff6)` | Smaller signed difference to the two neighbours six columns away. Checks for a broader bright ridge. |
| 30 | `max_diff_6`<br>`max(leftDiff6, rightDiff6)` | Larger signed difference to that wider pair. Together with the minimum it distinguishes a step from a peak. |
| 31 | `vertical_2`<br>`verticalDiff2` | Observed pixel minus the mean of pixels two rows above and below in its own column. Measures short vertical variation. |
| 32 | `vertical_6`<br>`verticalDiff6` | Same vertical comparison six rows away. A longer baseline exposes slower breaks in the mark. |

## Differences relative to the scale

| Slot | Name and C++ expression | Interpretation |
|---:|---|---|
| 33 | `scaled_spatial_error`<br>`spatialError / scale` | Feature 02 divided by the local scale. Expresses spatial disagreement relative to the size of the suspected correction. |
| 34 | `scaled_median_error`<br>`medianError / scale` | Feature 03 divided by the same scale. Captures relative disagreement with the temporal median. |
| 35 | `scaled_mean_error`<br>`(pixel - temporalMean) / scale` | Feature 05 divided by the same scale. Gives the mean residual in comparable local units. |
| 36 | `scaled_spread`<br>`temporalStdDev / scale` | Feature 10 divided by the same scale. Measures how uncertain the temporal samples are relative to the inferred damage. |
| 37 | `scaled_clear_error`<br>`(pixel - clearMean) / scale` | Feature 09 divided by the same scale. Retains the same median fallback when clear views are scarce. |
| 38 | `scaled_side_error`<br>`(pixel - line[u < 0 ? -10 : 10]) / scale` | Difference to the source at −10 for negative offsets and +10 otherwise, divided by scale. Exactly at the centre the right flank is used. |
| 39 | `scaled_disagreement`<br>`abs(spatialError - medianError) / scale` | Absolute difference between features 02 and 03 divided by scale. Large values signal conflict between spatial and temporal evidence. |

## Horizontal peaks and detector strength

| Slot | Name and C++ expression | Interpretation |
|---:|---|---|
| 40 | `horizontal_1`<br>`pixel - .5f * (line[u - 1] + line[u + 1])` | Observed pixel minus the average of its immediate left and right neighbours. A narrow spike gives a positive value. |
| 41 | `horizontal_4`<br>`pixel - .5f * (line[u - 4] + line[u + 4])` | Observed pixel minus the average four columns either side. A wider peak can remain positive here even if feature 40 is small. |
| 42 | `scan_strength`<br>`(float)min(120, max(0, steps[i].score))` | Primary score after removing the secondary marker, clipped to 0–120. Negative mode codes become zero. This is the frame's primary score even on the secondary pass. |

## Trace an input through training

[rows.cpp](../tools/rows.cpp) writes a record of 45 native-endian 32-bit floats per sampled pixel. Float 0 is observed luma minus clean luma. Float 1 is the scale. Feature `i` is float `i + 2` at byte offset `4 × (i + 2)` in the 180-byte record. Only the 43 features enter the trees at inference.

For example, slot 11 (`clear_fraction`) is stored at byte 52. In [fit.py](../tools/fit.py) it becomes column 11 after dropping the two training fields. A split referring to feature 11 in either [fitted table](../engine/models/) reads that same quantity. The scale in the record is used separately to build the training target and weights.

For a port, first compare exported rows for identical demo frames, including rows with no clear matches. Check signs, float precision, percentile ties and the two small denominators in slots 11 and 12 before comparing rendered pictures. A different definition or ordering requires matching training data and a new pair of fitted tables.
