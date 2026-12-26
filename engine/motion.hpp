#include "support.hpp"
// Compare scene motion on the visible flanks with the path of the ridge itself.
/// Displacement from the current frame to the neighbour in pixels. Compare err with base,
/// the flank error at zero displacement.
struct Match {
    int dx, dy;
    float err, base;
};

/// Estimate translation from frame i to j using visible flanks at x. Return signed pixel
/// offsets and the best and unshifted matching costs. Both indices address the current
/// source window.
Match outside(int i, int j, int x) {
    int reach = min({40, 15 + 8 * abs(i - j), x - 45, W - 46 - x});
    auto cost = [&](int dx, int dy, int stride) {
        int sum = 0, sampleCount = 0;
        for (int y = 21; y < H - 21; y += stride) {
            auto a = row(i, y) + x;
            auto b = row(j, y + dy) + x + dx;
            for (int u : {-43, -33, -25, -18, 18, 25, 33, 43}) {
                // Suppress the central damage in either view on offset matches.
                if (abs(u + dx) < 11)
                    continue;
                sum += min(44, abs(a[u] - b[u]));
                sampleCount++;
            }
        }
        return float(sum) / max(sampleCount, 1) + .012f * (abs(dx) + abs(dy));
    };
    int bestDx = 0, bestDy = 0;
    float best = cost(0, 0, 41);
    auto trial = [&](int dx, int dy, int sample) {
        if (abs(dx) > reach)
            return;
        float v = cost(dx, dy, sample);
        if (v < best) {
            best = v;
            bestDx = dx;
            bestDy = dy;
        }
    };
    for (int dy = -12; dy <= 12; dy += 4)
        for (int dx = -(reach / 2) * 2; dx <= reach; dx += 2)
            trial(dx, dy, 41);
    int coarseDx = bestDx, coarseDy = bestDy;
    best = 1e6f;
    for (int dy = coarseDy - 2; dy <= coarseDy + 2; dy++)
        for (int dx = coarseDx - 2; dx <= coarseDx + 2; dx++)
            trial(dx, dy, 21);
    trial(0, 0, 21);
    return {bestDx, bestDy, best, cost(0, 0, 21)};
}
constexpr int bands = 60;

/// The vertical pattern has 60 contrast measurements in this transfer. level is their
/// arithmetic mean.
struct Trace {
    float v[bands];
    float level;
};

/// Sample 60 height bands at x in source frame i with vertical shift dy. Return capped
/// positive contrast against both flanks and its mean. The row accessor clamps at the image
/// edges.
Trace traceAt(int i, int x, int dy) {
    Trace trace{};
    int bandIndex = 0;
    for (int y = 9; y < H; y += 18) {
        const auto p = row(i, y + dy) + x;
        int leftMean = (p[-14] + p[-12] + p[-10] + 1) / 3,
            rightMean = (p[10] + p[12] + p[14] + 1) / 3;
        float contrast = max(0.f, float(*max_element(p - 2, p + 3) - max(leftMean, rightMean) - 1));
        trace.level += (trace.v[bandIndex++] = min(contrast, 130.f));
    }
    trace.level /= bands;
    return trace;
}

/// Return the mean absolute difference in luma contrast between corresponding height bands.
float traceDiff(const Trace &a, const Trace &b) {
    float v = 0;
    for (int k = 0; k < bands; k++)
        v += abs(a.v[k] - b.v[k]);
    return v / bands;
}
// Distinguish a vertical pan or scroll by registering the
// flanks first. Test the same shift on the core. Require repeated matches.
/// Test whether the core and flanks share a repeatable vertical velocity in pixels per
/// frame. Return true on three compatible matches inside the shot.
bool scrolls(int i, int x) {
    float speeds[14];
    int speedCount = 0;
    for (int d : {-1, 1})
        for (int t = 1; t <= 7; t++) {
            const int j = i + d * t;
            if (j < 0 || j >= countIn)
                break;
            bool cut = false;
            for (int k = min(i, j) + 1; k <= max(i, j); k++)
                cut |= steps[k].cut;
            if (cut)
                break;
            auto flank = [&](int shift) {
                int error = 0;
                for (int y = 51; y < H - 51; y += 7) {
                    auto p = row(i, y) + x, q = row(j, y + shift) + x;
                    for (int c : {-36, -24, -15, 15, 24, 36})
                        error += min(abs(p[c] - q[c]), 75);
                }
                return error;
            };
            int unshiftedFlanks = flank(0), bestFlankError = unshiftedFlanks, dy = 0;
            if (unshiftedFlanks < 3500)
                continue;
            for (int u = -min(48, 10 * t); u <= min(48, 10 * t); u++) {
                int score = flank(u) + 15 * abs(u);
                if (score < bestFlankError) {
                    bestFlankError = score;
                    dy = u;
                }
            }
            if (abs(dy) < 3 || bestFlankError > .32f * unshiftedFlanks)
                continue;
            int unshiftedCore = 0, shiftedCore = 0;
            for (int y = 51; y < H - 51; y += 3) {
                auto p = row(i, y) + x, r = row(j, y) + x, q = row(j, y + dy) + x;
                for (int u = -4; u <= 4; u += 2) {
                    unshiftedCore += min(85, abs(p[u] - r[u]));
                    shiftedCore += min(85, abs(p[u] - q[u]));
                }
            }
            if (unshiftedCore < 7500 || shiftedCore > .30f * unshiftedCore)
                continue;
            float v = float(dy) / (d * t);
            int votes = 1;
            for (int u = 0; u < speedCount; u++)
                votes += abs(speeds[u] - v) < .85f;
            // One matching pair can be a coincidence. Require a group of three similar vertical
            // velocities, including this one.
            if (votes >= 3)
                return true;
            speeds[speedCount++] = v;
        }
    return false;
}

/// Return a local veto code for one proposed column in frame i. Initialise flicker to false
/// before calling because the margin veto exits early. burst and weak select stricter tests.
/// See the developer guide for codes.
int motionCheck(int i, int x, bool burst, bool weak, bool &flicker) {
    // Automatic proposals near the margins have incomplete matching
    // neighbourhoods. Leave them for review.
    if (x <= 73 || x >= W - 73)
        return 6;
    Trace referenceTrace = traceAt(i, x, 0);
    int closeLock = 0, locked = 0, travels = 0, still = 0, evidence = 0, clearerViews = 0,
        pairs = 0, supportedPairs = 0;
    int directionVotes = 0, translating = 0;
    float strongest = 0, excessVariation = 0;
    for (int dir : {-1, 1}) {
        for (int t : {1, 2, 3, 5, 7}) {
            int j = i + dir * t;
            if (j < 0 || j >= countIn)
                break;
            bool cut = false;
            for (int q = min(i, j) + 1; q <= max(i, j); q++)
                cut |= steps[q].cut;
            if (cut)
                break;
            auto sceneMotion = outside(i, j, x);
            auto sceneTrace = traceAt(j, x + sceneMotion.dx, sceneMotion.dy);
            auto fixedTrace = traceAt(j, x, 0);
            float best = -10000;
            Trace bestTrace{};
            int ridgeDx = 0;
            // A coherent moving edge can cross the entire old search window.
            const int searchRadius = min(38, 18 + 7 * t);
            for (int k = -searchRadius; k <= searchRadius; k++) {
                auto candidateTrace = traceAt(j, x + k, sceneMotion.dy);
                float val = min(candidateTrace.level, 1.4f * referenceTrace.level + 3.f) -
                            .57f * traceDiff(referenceTrace, candidateTrace) - .045f * abs(k);
                if (val > best) {
                    best = val;
                    bestTrace = candidateTrace;
                    ridgeDx = k;
                }
            }
            float sceneMismatch = traceDiff(referenceTrace, sceneTrace),
                  ridgeMismatch = traceDiff(referenceTrace, bestTrace);
            // The two-pixel minimum avoids classifying tiny registration jitter as a pan. Demand a
            // lower matching cost than at zero displacement as well.
            bool moving =
                abs(sceneMotion.dx) >= 2 && sceneMotion.base > sceneMotion.err * 1.17f + .48f;
            if (t <= 3 && moving && abs(sceneMotion.dx) >= 4)
                translating++;
            bool followsScene =
                abs(ridgeDx - sceneMotion.dx) <= 2 &&
                sceneTrace.level >= referenceTrace.level * .50f &&
                sceneMismatch < .49f * max(referenceTrace.level, sceneTrace.level) + 1.5f;
            if (moving && followsScene && referenceTrace.level > 1.4f) {
                locked++;
                closeLock +=
                    sceneMismatch < .23f * max(referenceTrace.level, sceneTrace.level) + .75f;
            }
            if (!moving && sceneMotion.err < 5)
                still++;
            if (t <= 3 && abs(ridgeDx) >= 5 &&
                bestTrace.level > max(2.f, .50f * referenceTrace.level) &&
                ridgeMismatch < .37f * max(referenceTrace.level, bestTrace.level) + 1.5f) {
                travels++;
                directionVotes += dir * (ridgeDx > 0 ? 1 : -1);
            }
            pairs++;
            bool supported =
                bestTrace.level > max(.85f, .23f * referenceTrace.level) && abs(ridgeDx) <= 12;
            if (supported) {
                supportedPairs++;
                float noise = 1.1f + .24f * min(23.f, sceneMotion.err);
                float aboveNoise = ridgeMismatch - noise;
                excessVariation += max(0.f, aboveNoise);
                strongest = max(strongest, aboveNoise);
                if (aboveNoise > max(.82f, .104f * max(referenceTrace.level, bestTrace.level)))
                    evidence++;
            }
            // A view has to be clean even after matching the ridge AND the scene.
            if (t >= 2 && max({bestTrace.level, sceneTrace.level, fixedTrace.level}) <
                              .55f * referenceTrace.level)
                clearerViews++;
        }
    }
    flicker =
        evidence >= 2 || (evidence >= 1 && strongest > max(2.8f, referenceTrace.level * .21f)) ||
        (!burst && clearerViews >= 2 && referenceTrace.level > 2.6f && excessVariation > 1.8f);
    bool coherentMotion =
        locked >= 2 || (travels >= 2 && abs(directionVotes) >= 2) || (locked >= 1 && travels >= 1);
    // Long scratches may sit over a moving textured background. Demand
    // repeatable agreement in the vertical pattern as well as its position.
    if (burst && coherentMotion)
        return 1;
    if (!burst && coherentMotion &&
        (closeLock >= max(2, (pairs + 2) / 3) || (!flicker && locked >= 2) ||
         (travels >= 3 && abs(directionVotes) >= 3 && evidence < 2)))
        return 1;
    if (burst) {
        if (pairs < 3 || supportedPairs < 2 || !flicker)
            return 2;
        if (still >= pairs / 2 && evidence < 2 && strongest < 4.f)
            return 2;
        if (!clearerViews && strongest < 3.f)
            return 3;
    } else if (weak && (pairs < 4 || supportedPairs < 2 || !flicker))
        return 2;
    else if (!flicker && still >= max(2, pairs / 2))
        return 2;
    else if (!flicker && referenceTrace.level < 3.f)
        return 3;
    if (!burst && !independentColumn(i, x, translating >= 2))
        return 4;
    if (scrolls(i, x))
        return 5;
    return 0;
}
