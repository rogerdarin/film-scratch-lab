// All estimates are obtained from the original decoded picture sequence.
/// Indices i and j address the current window relative to its first frame. A batch of 24 has
/// up to 42 real frames on each side, including room for the ±32 search and ±3 provisional
/// neighbours.
constexpr int context = 42, batch = 24, T = context * 2 + batch;

/// One plan row after unpacking. Negative columns are absent. score carries a primary
/// strength or mode code. persistentSecond distinguishes a long second track from a short
/// burst. Cut and veto fields are fixed before reconstruction.
struct Step {
    int x = -1, reserved = -1, score = 0, cut = 0, secondX = -1;
    int primaryVeto = 0, secondVeto = 0;
    bool primaryFlicker = false, secondFlicker = false, persistentSecond = false;
};
Step steps[T];
vector<Byte> video[T], corrected[T];
int countIn;

/// Each worker may temporarily select the second position for its own frame. The original
/// pixels and other workers’ view of the plan stay unchanged.
thread_local int focus = -1;

/// Return the row-dependent centre for a window-local frame. The active secondary track and
/// manual primary use fixed columns. −500 puts an absent primary outside any donor mask.
inline int center(int i, int y) {
    if (focus == i)
        return steps[i].secondX;
    if (steps[i].score == -90)
        return steps[i].x;
    return steps[i].x < 0 ? -500 : lroundf(steps[i].x + (y - 555) * .00265f);
}

/// Return v squared using single-precision arithmetic.
inline float square(float v) {
    return v * v;
}

/// Return a pointer into the immutable luma plane for window slot i. Clamp y to the nearest
/// available row. The caller must keep horizontal reads in range.
inline const Byte *row(int i, int y) {
    return video[i].data() + clamp(y, 0, H - 1) * W;
}

/// Bilinearly sample the original luma of slot i. Supply 0 ≤ x < W − 1 so the right
/// neighbour exists. Clamp y so the row below the sample stays in bounds.
inline float value(int i, float x, float y) {
    y = clamp(y, 0.f, H - 1.001f);
    int column = int(x), scanline = int(y);
    const Byte *p = row(i, scanline) + column;
    const float fracX = x - column, fracY = y - scanline;
    return (1 - fracY) * (p[0] + fracX * (p[1] - p[0])) +
           fracY * (p[W] + fracX * (p[W + 1] - p[W]));
}
#include "motion.hpp"
constexpr int spacing = 18, levels = H / spacing + 1;

/// One donor fit at a vertical grid point. Positive dx and dy point right and down from the
/// target into frameIndex. A negative cost marks a deferred fit.
struct Flow {
    int frameIndex;
    float dx, dy, cost;
};
using Paths = array<Flow, levels>;
array<Paths, 6> links[T];

/// At most 32 frames in each direction. The first eagerCount paths hold the initial fits.
/// Remaining paths are evaluated only where coverage is insufficient.
struct Donors {
    Paths paths[64];
    int count = 0, eagerCount = 0;
};
// Match using only visible flanks on the two frames. Crucially, a stationary
// shot can contribute when damage flickers even at the same position.
/// Match visible flanks at row y0 in i against another same-shot slot j. Return subpixel
/// displacement and cost. An optional nearby fit seeds the search. Its reference frame must
/// differ from i.
Flow fit(int i, int j, int y0, const Flow *hint = nullptr) {
    const int x0 = center(i, y0), maskOffset = center(j, y0) - x0, frameDistance = abs(i - j);
    int bestDx = 0, bestDy = 0;
    float cost = 1e8f;
    const Byte *p = row(i, y0) + x0;
    const Byte *q = row(j, y0) + x0;
    auto score = [&](int dx, int dy, int stride) {
        const int firstRow = max({-21, -y0, -y0 - dy}),
                  lastRow = min({21, H - 1 - y0, H - 1 - y0 - dy});
        if (lastRow - firstRow < 12 || x0 + dx < 49 || x0 + dx >= W - 49)
            return 1000.f;
        float s = 0;
        for (int dir : {-1, 1}) {
            int weightedError = 0, weightSum = 0;
            for (int u = 13; u <= 46; u += stride + 1) {
                int x = dir * u;
                if (abs(x + dx - maskOffset) <= 11)
                    continue;
                int w = u <= 24 ? 3 : 1;
                for (int r = firstRow; r <= lastRow; r += stride) {
                    int err = abs(p[x + r * W] - q[x + dx + (r + dy) * W]);
                    weightedError += w * min(err, 56);
                    weightSum += w;
                }
            }
            if (!weightSum)
                return 1000.f;
            s += float(weightedError) / weightSum;
        }
        return .5f * s + .026f * (abs(dx) + abs(dy));
    };
    auto test = [&](int x, int y, int step) {
        float c = score(x, y, step);
        if (c < cost) {
            cost = c;
            bestDx = x;
            bestDy = y;
        }
    };
    int radiusX = min(96, 8 + 8 * frameDistance), radiusY = min(60, 6 + 5 * frameDistance);
    test(0, 0, 5);
    // For an intermediate time also try a motion estimate interpolated
    // from a nearby matched time. Escalate poor fits to the full search.
    if (hint) {
        float a = float(j - i) / (hint->frameIndex - i);
        int u = lround(hint->dx * a), v = lround(hint->dy * a);
        for (int y = v - 4; y <= v + 4; y += 4)
            for (int x = u - 4; x <= u + 4; x += 4)
                if (abs(x) <= radiusX && abs(y) <= radiusY)
                    test(x, y, 5);
    }
    if (!hint || cost > 13.f)
        for (int y = -radiusY; y <= radiusY; y += 5)
            for (int x = -radiusX; x <= radiusX; x += 5)
                test(x, y, 5);
    int x = bestDx, y = bestDy;
    cost = 1e8f;
    for (int a = x - 3; a <= x + 3; a++)
        for (int b = y - 3; b <= y + 3; b++)
            test(a, b, 3);
    if (abs(bestDx) + abs(bestDy) > 4)
        for (int a = -2; a <= 2; a++)
            for (int b = -2; b <= 2; b++)
                test(a, b, 3);
    auto subpixelOffset = [&](float l, float r) {
        return clamp(.5f * (l - r) / max(.1f, l + r - 2 * cost), -.50f, .50f);
    };
    return {j, bestDx + subpixelOffset(score(bestDx - 1, bestDy, 3), score(bestDx + 1, bestDy, 3)),
            bestDy + subpixelOffset(score(bestDx, bestDy - 1, 3), score(bestDx, bestDy + 1, 3)),
            cost};
}
// In-shot frames up to 32 steps away are eligible. Do not count an intact flank as
// evidence that the pixel at the centre is visible.
/// Return the column to exclude in donor j at row y. The surrounding scene can match even if
/// the centre is still damaged.
int mask(int j, int y) {
    return center(j, y);
}

/// Return the donor's second column or the off-image sentinel −500 when that track is
/// absent.
int otherMask(int j) {
    return steps[j].secondX >= 0 ? steps[j].secondX : -500;
}

/// Fill a fresh donor list for window slot i. Fit the initial eight distances each way where
/// possible and defer the rest of the 32-frame search on each side. Do not cross a cut.
void gather(int i, Donors &donors) {
    // Near frames give better registrations. Sparse longer offsets can reveal content hidden
    // behind a fixed scratch when the scene moves.
    constexpr int initial[] = {1, 2, 3, 5, 8, 13, 21, 32};
    auto eligible = [&](int j) {
        if (j < 0 || j >= countIn)
            return false;
        for (int k = min(i, j) + 1; k <= max(i, j); k++)
            if (steps[k].cut)
                return false;
        return true;
    };
    for (int dir : {-1, 1})
        for (int t : initial) {
            int j = i + dir * t;
            if (!eligible(j))
                break;
            auto &path = donors.paths[donors.count++];
            for (int y = 0; y < levels; y++)
                path[y] = fit(i, j, min(y * spacing, H - 1));
        }
    donors.eagerCount = donors.count;
    // Defer every additional fit until the first row with too few clean views.
    for (int t = 1; t <= 32; t++)
        if (!binary_search(begin(initial), end(initial), t)) {
            for (int dir : {-1, 1}) {
                int j = i + dir * t;
                if (!eligible(j))
                    continue;
                auto &path = donors.paths[donors.count++];
                for (auto &h : path) {
                    h.frameIndex = j;
                    h.cost = -1;
                }
            }
        }
}

/// Materialise one deferred motion estimate at donor index k and vertical level z. Reuse a
/// computed cost or seed the fit from the nearest initial sample on that side of i.
void extend(Donors &donors, int i, int k, int z) {
    auto &pending = donors.paths[k][z];
    if (pending.cost >= 0)
        return;
    const Flow *closestHint = nullptr;
    for (int t = 0; t < donors.eagerCount; t++) {
        auto &v = donors.paths[t][z];
        if ((v.frameIndex - i) * (pending.frameIndex - i) > 0 &&
            (!closestHint || abs(v.frameIndex - pending.frameIndex) <
                                 abs(closestHint->frameIndex - pending.frameIndex)))
            closestHint = &v;
    }
    pending = fit(i, pending.frameIndex, min(z * spacing, H - 1), closestHint);
}

/// A row-specific match. Distances are signed offsets from the two donor masks. initialPass
/// means a scheduled distance, which can be as far as 32 frames away.
struct Local {
    int j;
    float x, y, motionJump, cost, adjust, primaryDistance, secondaryDistance;
    bool initialPass;
};

/// Brightness-adjusted luma and its nonnegative weight. Sorted by luma before estimating
/// weighted percentiles.
struct Sample {
    float luma, weight;
};
// Directional spatial interpolation provides an alternative to motion where
// all the matching views still contain the line or none can be trusted.
/// Return the preferred vertical rise in pixels per 12 horizontal pixels. Match opposite
/// flanks of the source near (x, y) and penalise large slopes.
float direction(int i, int y, int x) {
    float best = 1e9f, bestRise = 0;
    for (int k = -12; k <= 12; k++) {
        float matchCost = 0;
        for (int r = -8; r <= 8; r += 2)
            for (int d : {11, 14}) {
                int off = (int)roundf(k * d / 12.f);
                matchCost += min(65, abs(row(i, y + r - off)[x - d] - row(i, y + r + off)[x + d]));
            }
        matchCost += 8 * abs(k) + .16f * k * k;
        if (matchCost < best) {
            best = matchCost;
            bestRise = k;
        }
    }
    return bestRise;
}
#include "models/absolute.hpp"
namespace conservative {
#include "models/squared.hpp"
}

#include "stationary.hpp"
#include "finish.hpp"

/// Rebuild one strip in corrected[i] from immutable source pixels. The caller starts with a
/// full copy of the source. flash selects the second slot. The primary pass also caches
/// nearby fits for detail recovery.
void recover(int i, bool flash) {
    focus = flash ? i : -1;
    Donors donors;
    gather(i, donors);
    if (!flash) {
        for (int k = 0; k < donors.eagerCount; k++) {
            int t = donors.paths[k][0].frameIndex - i;
            if (abs(t) <= 3)
                links[i][t < 0 ? -t - 1 : t + 2] = donors.paths[k];
        }
    }
    float rowSlopes[H / 4 + 1];
    for (int h = 0; h <= H / 4; h++)
        rowSlopes[h] = direction(i, min(H - 1, h * 4), center(i, h * 4));

    for (int y = 0; y < H; y++) {
        int x = center(i, y);
        const Byte *line = row(i, y) + x;
        int levelIndex = y / spacing;
        const float levelFraction = (y % spacing) / float(spacing);
        Local active[64];
        int activeCount = 0;
        float bestCost = 80;
        int coverage[25] = {};
        for (int k = 0; k < donors.count; k++) {
            // Early exit is row-wide. Every one of the 25 offsets needs two inexpensive, stable and
            // uncovered views before the deferred search can be skipped.
            if (k == donors.eagerCount && *min_element(coverage, coverage + 25) >= 2)
                break;
            if (k >= donors.eagerCount) {
                extend(donors, i, k, levelIndex);
                extend(donors, i, k, levelIndex + 1);
            }
            auto &upperFlow = donors.paths[k][levelIndex];
            auto &lowerFlow = donors.paths[k][levelIndex + 1];
            int j = upperFlow.frameIndex;
            float jump = abs(upperFlow.dx - lowerFlow.dx) + abs(upperFlow.dy - lowerFlow.dy);
            float blendY = jump > 9 ? float(levelFraction > .5) : levelFraction;
            float dx = upperFlow.dx + blendY * (lowerFlow.dx - upperFlow.dx),
                  dy = upperFlow.dy + blendY * (lowerFlow.dy - upperFlow.dy);
            if (y + dy < 0 || y + dy > H - 1)
                continue;
            float alignedX = x + dx, alignedY = y + dy,
                  primaryDistance = alignedX - mask(j, int(alignedY)),
                  secondaryDistance = alignedX - otherMask(j);
            if (alignedX < 26 || alignedX >= W - 26)
                continue;
            float flankError = 0, flankShift = 0, flankSamples = 0;
            for (int sign : {-1, 1}) {
                for (int r : {-3, 0, 3})
                    for (int c : {12, 15, 19, 24}) {
                        if (min(abs(primaryDistance + sign * c),
                                abs(secondaryDistance + sign * c)) < 10)
                            continue;
                        float d = row(i, y + r)[x + sign * c] -
                                  value(j, alignedX + sign * c, alignedY + r);
                        flankError += min(abs(d), 45.f);
                        flankShift += clamp(d, -8.f, 8.f);
                        flankSamples++;
                    }
            }
            if (flankSamples < 5)
                continue;
            float cost = .58f * ((1 - blendY) * upperFlow.cost + blendY * lowerFlow.cost) +
                         .42f * (flankError / flankSamples) + min(jump * .24f, 4.f) +
                         .093f * abs(i - j);
            if (cost > 34.f)
                continue;
            bestCost = min(bestCost, cost);
            if (k < donors.eagerCount && cost <= 2.2f && jump < 2.f) {
                for (int o = -12; o <= 12; o++)
                    coverage[o + 12] +=
                        min(abs(primaryDistance + o), abs(secondaryDistance + o)) > 10.5f;
            }
            active[activeCount++] = {j,
                                     alignedX,
                                     alignedY,
                                     jump,
                                     cost,
                                     .65f * flankShift / flankSamples,
                                     primaryDistance,
                                     secondaryDistance,
                                     k < donors.eagerCount};
        }
        float horizontalTexture = 0, flankVariation = 0, verticalTexture = 0;
        for (int sign : {-1, 1})
            for (int u = 11; u <= 30; u += 2) {
                horizontalTexture += abs(line[sign * u] - line[sign * (u + 2)]);
                verticalTexture += abs(row(i, y - 2)[x + sign * u] - row(i, y + 2)[x + sign * u]);
                flankVariation += abs(line[sign * u] - line[sign * 10]);
            }
        horizontalTexture /= 20;
        verticalTexture /= 20;
        flankVariation /= 20;
        const float scene = .14f * min(12.f, horizontalTexture + verticalTexture);
        float edgeRise =
            rowSlopes[y / 4] + .25f * (y % 4) * (rowSlopes[y / 4 + 1] - rowSlopes[y / 4]);
        float strongRows = 0, brightSum = 0, darkSum = 0;
        for (int v = -16; v <= 16; v += 2) {
            auto p = row(i, y + v) + x;
            int diff = *max_element(p - 5, p + 6) - max(p[-11], p[11]);
            int dark = min(p[-11], p[11]) - *min_element(p - 5, p + 6);
            brightSum += clamp(diff, 0, 90);
            darkSum += clamp(dark, 0, 90);
            strongRows += diff >= 12;
        }
        float leftFlank = line[-11], rightFlank = line[11];
        float peak = *max_element(line - 5, line + 6);
        float pit = *min_element(line - 5, line + 6);
        for (int u = -12; u <= 12; u++) {

            float pixel = line[u], stripFraction = (u + 12.f) / 24.f;
            float linear = line[-12] * (1 - stripFraction) + line[12] * stripFraction;
            float leftSample = value(i, x - 12, y - 2 * edgeRise * stripFraction),
                  rightSample = value(i, x + 12, y + 2 * edgeRise * (1 - stripFraction));
            float spatial = leftSample * (1 - stripFraction) + rightSample * stripFraction;
            Sample samples[64];
            float weightSum = 0, weightSquares = 0, temporalMean = 0, secondMoment = 0,
                  clearWeight = 0, clearMean = 0, nearMean = 0, nearWeight = 0;
            // A geometric gap is useful only if the neighbouring texture really matches.
            // Poor or unstable fits cannot displace a reliable local reconstruction.
            auto outsideMask = [u](const Local &t) {
                return min(abs(t.primaryDistance + u), abs(t.secondaryDistance + u)) > 10.5f;
            };
            // A displaced sample must clear both masks and agree with local texture. Compare the cost
            // with both the best match in this row and an absolute cap.
            auto clearAt = [&](const Local &t) {
                return outsideMask(t) && t.cost <= min(12.f, bestCost + 2.25f + .45f * scene) &&
                       t.motionJump < 3.5f;
            };
            int clearCount = 0;
            float bestClear = 80.f;
            for (int k = 0; k < activeCount; k++)
                if (clearAt(active[k])) {
                    clearCount++;
                    bestClear = min(bestClear, active[k].cost);
                }
            // With two usable clear views, NO covered observation contributes
            // to the cost, the mean, the quantiles, or the near-frame estimate.
            bool onlyClear = clearCount >= 2;
            float referenceCost = onlyClear ? bestClear : bestCost;
            float tempScale = 3.f + .18f * referenceCost + scene;
            int sampleCount = 0;
            for (int k = 0; k < activeCount; k++) {
                const auto &t = active[k];
                bool visible = clearAt(t);
                // Do not let a still-covered view bias a well-supported estimate. With fewer clear views,
                // only initial fits may contribute covered samples.
                if (onlyClear && !visible)
                    continue;
                if (!onlyClear && !visible && !t.initialPass)
                    continue;
                if (t.cost > referenceCost + tempScale * 3 && !(visible && clearCount == 1))
                    continue;
                float adjustedLuma = value(t.j, t.x + u, t.y) + t.adjust;
                float w = expf(-(t.cost - referenceCost) / tempScale) * (visible ? 1.5f : 1.f);
                weightSum += w;
                weightSquares += w * w;
                temporalMean += w * adjustedLuma;
                secondMoment += w * adjustedLuma * adjustedLuma;
                if (abs(t.j - i) <= 3) {
                    nearMean += w * adjustedLuma;
                    nearWeight += w;
                }
                if (visible) {
                    clearMean += w * adjustedLuma;
                    clearWeight += w;
                }
                int l = sampleCount++;
                while (l > 0 && samples[l - 1].luma > adjustedLuma) {
                    samples[l] = samples[l - 1];
                    l--;
                }
                samples[l] = {adjustedLuma, w};
            }
            float temporalMedian = spatial, percentile22 = spatial, percentile78 = spatial,
                  temporalStdDev = 0;
            if (sampleCount) {
                temporalMean /= weightSum;
                temporalStdDev =
                    sqrtf(max(0.f, secondMoment / weightSum - temporalMean * temporalMean));
                float c = 0;
                for (int l = 0; l < sampleCount; l++) {
                    // Read the cumulative weight BEFORE adding this sample. The outer quantiles are 22% and
                    // 78%.
                    if (c < weightSum * .22f)
                        percentile22 = samples[l].luma;
                    if (c < weightSum * .50f)
                        temporalMedian = samples[l].luma;
                    if (c < weightSum * .78f)
                        percentile78 = samples[l].luma;
                    c += samples[l].weight;
                }
            } else
                temporalMean = spatial;
            clearMean = clearWeight > .14f ? clearMean / clearWeight : temporalMedian;
            nearMean = nearWeight > .10f ? nearMean / nearWeight : temporalMedian;
            float spatialError = pixel - spatial, medianError = pixel - temporalMedian;
            float aboveBrighter = pixel - max(leftFlank, rightFlank),
                  aboveDarker = pixel - min(leftFlank, rightFlank);
            // Use the identical positive scale at fit and inference. Three luma levels keep
            // normalisation finite on flat patches.
            float scale = 3.f + .54f * abs(spatialError) + .46f * abs(medianError);
            float leftDiff2 = pixel - line[u - 2], rightDiff2 = pixel - line[u + 2],
                  leftDiff6 = pixel - line[u - 6], rightDiff6 = pixel - line[u + 6];
            float verticalDiff2 = pixel - .5f * (row(i, y - 2)[x + u] + row(i, y + 2)[x + u]);
            float verticalDiff6 = pixel - .5f * (row(i, y - 6)[x + u] + row(i, y + 6)[x + u]);

            // Model input order is a file format. Both fitted tables and the training writer use
            // exactly these zero-based slots. See docs/features.md for formulas, signs, fallback values
            // and units.
            float features[] = {
                float(abs(u)),                                   // [00] distance_px
                pixel,                                           // [01] observed_y
                spatialError,                                    // [02] spatial_error
                medianError,                                     // [03] median_error
                pixel - linear,                                  // [04] linear_error
                pixel - temporalMean,                            // [05] mean_error
                pixel - percentile22,                            // [06] p22_error
                pixel - percentile78,                            // [07] p78_error
                pixel - nearMean,                                // [08] near_error
                pixel - clearMean,                               // [09] clear_error
                temporalStdDev,                                  // [10] temporal_spread
                clearWeight / (weightSum + .01f),                // [11] clear_fraction
                weightSum * weightSum / (weightSquares + .001f), // [12] effective_views
                referenceCost,                                   // [13] reference_cost
                aboveBrighter,                                   // [14] over_bright_side
                aboveDarker,                                     // [15] over_dark_side
                peak - pixel,                                    // [16] below_core_peak
                pixel - pit,                                     // [17] above_core_pit
                abs(leftFlank - rightFlank),                     // [18] flank_gap
                abs(leftSample - rightSample),                   // [19] aligned_gap
                abs(edgeRise),                                   // [20] slope_magnitude
                horizontalTexture,                               // [21] horizontal_texture
                verticalTexture,                                 // [22] vertical_texture
                flankVariation,                                  // [23] flank_variation
                brightSum / 17,                                  // [24] bright_support
                darkSum / 17,                                    // [25] dark_support
                strongRows,                                      // [26] strong_row_count
                min(leftDiff2, rightDiff2),                      // [27] min_diff_2
                max(leftDiff2, rightDiff2),                      // [28] max_diff_2
                min(leftDiff6, rightDiff6),                      // [29] min_diff_6
                max(leftDiff6, rightDiff6),                      // [30] max_diff_6
                verticalDiff2,                                   // [31] vertical_2
                verticalDiff6,                                   // [32] vertical_6
                spatialError / scale,                            // [33] scaled_spatial_error
                medianError / scale,                             // [34] scaled_median_error
                (pixel - temporalMean) / scale,                  // [35] scaled_mean_error
                temporalStdDev / scale,                          // [36] scaled_spread
                (pixel - clearMean) / scale,                     // [37] scaled_clear_error
                (pixel - line[u < 0 ? -10 : 10]) / scale,        // [38] scaled_side_error
                abs(spatialError - medianError) / scale,         // [39] scaled_disagreement
                pixel - .5f * (line[u - 1] + line[u + 1]),       // [40] horizontal_1
                pixel - .5f * (line[u - 4] + line[u + 4]),       // [41] horizontal_4
                (float)min(120, max(0, steps[i].score))          // [42] scan_strength

            };
            static_assert(sizeof(features) / sizeof(float) == 43, "feature count");
#ifdef SCRATCH_COLLECT
            // Only the optional training program supplies a registered clean image.
            collectPixel(x + u, y, pixel, scale, features);
#endif
            float absoluteEstimate = predict(features) * scale;
            float squaredEstimate = conservative::predict(features) * scale;
            // The absolute-loss fit gets most of the initial weight. These two empirical coefficients
            // are independent of the training sample weights.
            float correction = .31f * squaredEstimate + .69f * absoluteEstimate;
            // On disagreement inside real texture, favour the smaller correction.
            float protection = ramp((horizontalTexture + verticalTexture - 3.f) / 8.f) *
                               ramp((abs(absoluteEstimate - squaredEstimate) - 2.f) / 10.f);
            float cautiousEstimate = absoluteEstimate * squaredEstimate < 0 ? 0.f
                                     : abs(absoluteEstimate) < abs(squaredEstimate)
                                         ? absoluteEstimate
                                         : squaredEstimate;
            correction += (cautiousEstimate - correction) * protection * .48f;
            if (flash && !steps[i].persistentSecond) {
                // Use early and late unmarked views of the same location. A lack of
                // agreement or high matching cost reduces the strength of replacement.
                float trust =
                    ramp((22.f - referenceCost) / 15.f) * ramp((45.f - temporalStdDev) / 30.f);
                float anchor =
                    nearWeight > .15f ? nearMean : .62f * temporalMedian + .38f * temporalMean;
                float proposal = .65f * anchor + .35f * temporalMedian;
                float smooth = ramp((6.f - horizontalTexture - verticalTexture) / 5.f) *
                               ramp((17.f - abs(leftFlank - rightFlank)) / 15.f);
                proposal += smooth * (linear - proposal);
                float support = max(ramp((brightSum / 17.f - 3.f) / 16.f),
                                    ramp((pixel - proposal - 3.f) / 20.f));
                float weight = support * max(trust, smooth);
                correction += (pixel - proposal - correction) * weight;
            }
            // The absolute-error fit is conservative on broken bright strokes.
            // Only for well supported cores, move toward the squared-error
            // estimate. Keep the conservative blend on texture at the boundary.
            if (!flash && steps[i].primaryFlicker && steps[i].score >= 0 &&
                squaredEstimate * absoluteEstimate > 0.f) {
                float porous =
                    ramp((brightSum / 17.f - 4.f) / 12.f) * ramp((strongRows - 1.f) / 5.f);
                float trust = porous * ramp((8.f - abs(u)) / 3.f);
                correction += (squaredEstimate - correction) * (.78f * trust);
            }
            if (clearCount == 0 && !flash && steps[i].primaryFlicker && brightSum >= 17 * 6.f)
                correction +=
                    stationaryTrim(active, activeCount, x, y, u, pixel, correction, leftFlank,
                                   rightFlank, horizontalTexture + verticalTexture);
            float limit = 1.f + 1.13f * max(abs(spatialError),
                                            max(abs(medianError), abs(pixel - temporalMean)));
            correction = clamp(correction, -limit, limit);
            float edgeTaper = ramp((12.5f - abs(u)) / 3.f);
            correction *= edgeTaper;
            // After tapering the edges, suppress tiny corrections before rounding to avoid needless
            // flicker.
            if (abs(correction) < 1.50f)
                continue;
            corrected[i][y * W + x + u] = clamp(int(lroundf(pixel - correction)), 0, 255);
        }
    }

    finish([&](int y) { return row(i, y); }, [&](int y) { return corrected[i].data() + W * y; },
           flash ? steps[i].secondX : steps[i].x);
    focus = -1;
}
#include "residual.hpp"
#include "render.hpp"
