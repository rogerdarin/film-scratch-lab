// Specialised lower-frame finishing filter. Receives two 64-pixel strips.
namespace fold {
constexpr int W = 64, H = 1080;
using B = unsigned char;
using Image = array<array<B, W>, H>;

/// Clamp a linear blend weight to [0, 1] without the cubic ramp used elsewhere.
float sat(float q) {
    return clamp(q, 0.f, 1.f);
}

/// Return the middle of three sample values to reject a lone high or low outlier.
float med3(float a, float b, float c) {
    return max(min(a, b), min(max(a, b), c));
}

/// Interpolate two horizontal neighbours in one 64-pixel patch row. The caller provides a
/// valid row and a readable right neighbour.
inline float sample(const Image &a, int y, float x) {
    int i = int(x);
    return a[y][i] + (a[y][i + 1] - a[y][i]) * (x - i);
}
// Estimate the local slope of a fold from both sides. Downweight central samples
// so a bright remnant has less influence on the tangent.
/// Estimate horizontal drift in pixels per row from a repaired patch near (x, y). Compare
/// displaced flanks, giving the damaged centre less weight.
float slope(const Image &a, int y, float x) {
    float best = 1e10f, bestSlope = 0;
    for (int u = -6; u <= 6; u++) {
        float candidateSlope = u * .032f;
        float cost = abs(u) * 1.5;
        for (int d : {-29, -20, -11, 11, 20, 29}) {
            if (y + d < 0 || y + d >= H)
                continue;
            for (int i : {-15, -11, -8, -6, 6, 8, 11, 15})
                cost += min(
                    36.f, abs(sample(a, y, x + i) - sample(a, y + d, x + i + d * candidateSlope)));
            for (int i : {-4, 0, 4})
                cost += .4f * min(28.f, abs(sample(a, y, x + i) -
                                            sample(a, y + d, x + i + d * candidateSlope)));
        }
        if (cost < best) {
            best = cost;
            bestSlope = candidateSlope;
        }
    }
    return bestSlope;
}

/// Copy the first repair into refined and selectively darken the lower fold. The original
/// and first pass must be co-registered 64 × 1080 patches centred near local column 30. Weak
/// prior correction leaves the copy alone.
void restore(const Image &original, const Image &firstPass, Image &refined) {
    refined = firstPass;
    double weightedCentre = 0, totalWeight = 0;
    // Estimate the centre from positive corrections already made in the first pass.
    for (int y = 435; y < H; y++)
        for (int i = 19; i <= 43; i++) {
            double w = clamp(original[y][i] - firstPass[y][i] - 8, 0, 80);
            weightedCentre += w * (i - (y - 720) * .00265);
            totalWeight += w;
        }
    // The anchor needs evidence of prior darkening. Without it there is no reliable centre for
    // this shot-specific refinement.
    if (totalWeight < 2600)
        return;
    float center = clamp(float(weightedCentre / totalWeight), 28.f, 34.f);
    for (int y = 440; y < H; y++) {
        float rowCentre = center + (y - 720) * .00265f;
        int centreColumn = lround(rowCentre);
        float foldSlope = slope(firstPass, y, rowCentre);
        // Give little influence to rows across a change in the flanking shapes.
        float distances[65];
        for (int d = -32; d <= 32; d++) {
            if (y + d < 0 || y + d >= H)
                continue;
            float cost = 0;
            for (int dx : {-13, -10, -8, 8, 10, 13})
                cost += min(68.f, abs(sample(firstPass, y, rowCentre + dx) -
                                      sample(firstPass, y + d, rowCentre + dx + foldSlope * d)));
            distances[d + 32] = cost;
        }
        for (int x = centreColumn - 9; x <= centreColumn + 9; x++) {
            int v = firstPass[y][x];
            float window = sat((9.f - abs(x - rowCentre)) / 3.5f) * sat((y - 440.f) / 78);
            if (window <= 0)
                continue;
            float alignedSamples[68];
            int sampleCount = 0;
            for (int d = -32; d <= 32; d++) {
                if (y + d < 0 || y + d >= H)
                    continue;
                if (distances[d + 32] < 98 || abs(d) <= 4)
                    alignedSamples[sampleCount++] = sample(firstPass, y + d, x + d * foldSlope);
            }
            int k = int(.34f * (sampleCount - 1));
            nth_element(alignedSamples, alignedSamples + k, alignedSamples + sampleCount);
            float lowQuantile = alignedSamples[k];
            // Support from columns to the left and right on the same scanline.
            // Avoid selecting the minimum of a single noisy pixel.
            auto low = [&](int sign) {
                float z = 255;
                for (int d = 1; d <= 11; d++) {
                    int i = x + d * sign;
                    z = min(z, med3(firstPass[y][i - 1], firstPass[y][i], firstPass[y][i + 1]));
                }
                return z;
            };
            float bound = max(low(-1), low(1));
            float peak = sat((v - bound - 3) / 18.f);
            float hi = max(med3(firstPass[y][centreColumn - 10], firstPass[y][centreColumn - 9],
                                firstPass[y][centreColumn - 8]),
                           med3(firstPass[y][centreColumn + 8], firstPass[y][centreColumn + 9],
                                firstPass[y][centreColumn + 10]));
            float possible = max(bound, hi - 6);
            float target = min(max(lowQuantile + 2, min(possible, v - 32.f)),
                               bound + 6 + .18f * max(0.f, lowQuantile - bound));
            float weight = max(peak, sat((v - lowQuantile - 4) / 20.f));
            float diff = max(0.f, v - target);
            // A light cloth boundary, even if narrow, is protected when an adjoining
            // column carries the same highlight and there is little sign of damage.
            float small = sat((v - bound - 6.f) / 21.f);
            float touched = sat((float(original[y][x]) - v - 2) / 18.f);
            weight *= .35f + .65f * max(small, touched);
            refined[y][x] = B(lround(v - diff * window * weight));
        }
        // Keep a broad highlight from splitting into two separate lines.
        // Only back off this pass. Never lift a sample above the first-pass value.
        auto line = refined[y];
        for (int x = centreColumn - 9; x <= centreColumn + 9; x++) {
            int v = firstPass[y][x];
            if (v == line[x])
                continue;
            float raised = line[x];
            for (int sign : {-1, 1}) {
                int edge = v;
                for (int d = 1; d <= 11; d++) {
                    int i = x + d * sign;
                    edge = min(edge, int(firstPass[y][i]));
                    if (edge < v - 30)
                        break;
                    float top = min(float(line[i]), float(edge));
                    int j = x - sign;
                    float t = 0;
                    for (; abs(j - x) <= 11; j -= sign) {
                        t = max(t, float(line[j]) - 1.6f * abs(j - x));
                    }
                    raised = max(raised, min(t, top - 1.6f * d));
                }
            }
            refined[y][x] = B(lround(min(float(v), raised)));
        }
    }
}
// No clean handles were supplied outside the reviewed interval. Ease the
// additional darkening in and out over six frame intervals to avoid a step.
/// Blend the refined patch back toward the first repair near interval boundaries. Use
/// zero-based frame age t and interval length in frames. Only attenuate the added darkening.
void ease(const Image &firstPass, Image &refined, int t, int length) {
    int distanceFromEnd = min(t + 1, length - t);
    if (distanceFromEnd >= 6)
        return;
    // Integer smoothstep at k/6. Only attenuate the extra correction.
    int blendWeight = distanceFromEnd * distanceFromEnd * (18 - 2 * distanceFromEnd);
    for (int y = 441; y < H; y++)
        for (int x = 17; x <= 45; x++)
            refined[y][x] =
                B(firstPass[y][x] - ((firstPass[y][x] - refined[y][x]) * blendWeight + 108) / 216);
}
}
