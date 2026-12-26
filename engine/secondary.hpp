// Detect low contrast, thin white ridges. A limited contribution from each
// of 18 horizontal bands discourages response to isolated bright objects.
using Profile = array<uint8_t, Xn>;

/// Fill a left-strip profile from rows of stride SW. Cap each 60-row band's contribution so
/// a small bright object cannot dominate a column.
void ridges(Profile &out, const Byte *in) {
    constexpr int bandHeight = 60;
    int totals[SW]{};
    for (int y0 = 0; y0 < H; y0 += bandHeight) {
        int bandResponse[SW]{};
        for (int y = y0 + 2; y < y0 + bandHeight; y += 4) {
            const Byte *p = in + y * SW;
            for (int x = leftX - 19; x < rightX + 19; x++) {
                int a = p[x] - max(p[x - 12], p[x + 12]), b = p[x] - max(p[x - 7], p[x + 7]);
                bandResponse[x] += 2 * clamp(a - 4, 0, 14) + clamp(b - 4, 0, 14);
            }
        }
        for (int x = leftX - 17; x < rightX + 17; x++)
            totals[x] += min(850, bandResponse[x - 1] + bandResponse[x] + bandResponse[x + 1]);
    }
    for (int x = leftX; x < rightX; x++) {
        int near = totals[x - 16] + totals[x - 13] + totals[x - 10] + totals[x + 10] +
                   totals[x + 13] + totals[x + 16];
        out[x - leftX] = clamp((totals[x] * 15 - near * 2 + 354) / 709, 0, 255);
    }
}
// A narrow spike between two flat, similar areas receives the highest
// support. This also catches marks only one or two pixels wide.
/// Score spikes with similar, quiet flanks in the SW-wide input strip. Write one byte per
/// candidate offset. Give dark spikes a smaller vote.
void smooth(Profile &out, const Byte *in) {
    int total[SW]{};
    for (int y = 4; y < H - 4; y += 4) {
        const auto *p = in + y * SW;
        for (int x = leftX - 12; x < rightX + 12; x++) {
            auto q = p + x;
            int a = q[-8], b = q[8], v = q[0] - max(a, b), dark = min(a, b) - q[0];
            if (max(v, dark) < 6)
                continue;
            int amplitude = clamp(max(v, dark / 2) - 4, 0, 74);
            int texturePenalty = abs(a - b) + abs(a - q[-11]) + abs(b - q[11]) +
                                 abs(q[-8 - 3 * SW] - q[-8 + 3 * SW]) +
                                 abs(q[8 - 3 * SW] - q[8 + 3 * SW]);
            int weight = clamp(40 + amplitude / 3 - texturePenalty, 0, 32);
            total[x] += amplitude * weight;
        }
    }
    for (int x = leftX; x < rightX; x++) {
        int localPeak = total[x] + total[x - 1] + total[x + 1];
        int background = total[x - 6] + total[x + 6] + total[x - 10] + total[x + 10];
        out[x - leftX] = clamp((4 * localPeak - 3 * background + 530) / 1060, 0, 255);
    }
}
struct Extra {
    Profile soft{}, narrow{};

    /// Blend the two byte profiles at a strip-relative index. The 13:7 split favours the ridge
    /// measurement. Adding 10 rounds the integer division.
    int val(int j) const {
        return (13 * int(soft[j]) + 7 * int(narrow[j]) + 10) / 20;
    }
};
// Only search close to a sustained first-pass detection. A second pass
// cannot start a new repair in a previously clean part of the film.
/// Update primary positions and scores in place using cut-bounded windows around prior
/// detections. All vectors share a timeline. The prior can span a cut, but each local vote
/// uses the current shot.
template <class Records>
void secondary(const Records &records,
               const vector<Extra> &profiles,
               vector<int> &positions,
               vector<int> &score) {
    const int n = positions.size();
    vector<int> shotStart(n), shotEnd(n);
    for (int a = 0, b; a < n; a = b) {
        for (b = a + 1; b < n && !records[b].cut; b++) {
        }
        fill(shotStart.begin() + a, shotStart.begin() + b, a);
        fill(shotEnd.begin() + a, shotEnd.begin() + b, b);
        // A strong detection that only spills a few frames across a cut
        // must be supported in the new shot as well.
        if (b - a >= 15) {
            int lo = a, hi = b;
            while (lo < b && lo < a + 12 && positions[lo] >= 0)
                lo++;
            while (hi > a && hi > b - 12 && positions[hi - 1] >= 0)
                hi--;
            if (lo - a < 10 && lo < b && lo > a)
                fill(positions.begin() + a, positions.begin() + lo, -1);
            if (b - hi < 10 && hi > a && hi < b)
                fill(positions.begin() + hi, positions.begin() + b, -1);
        }
    }
    vector<int> left(n, -1), right(n, -1), seed(n, -1), level(n);
    auto prior = [&](int start, int dir, vector<int> &out) {
        int k = -1;
        for (int i = start; i >= 0 && i < n; i += dir) {
            if (positions[i] >= 0) {
                int matches = 0;
                for (int j = max(0, i - 20); j <= min(n - 1, i + 20); j++)
                    matches += (positions[j] >= 0 && abs(positions[j] - positions[i]) < 18);
                if (matches >= 16)
                    k = i;
            }
            if (k >= 0 && abs(i - k) <= 425)
                out[i] = positions[k] - leftX;
        }
    };
    prior(0, 1, left);
    prior(n - 1, -1, right);
    auto localMaximum = [&](int i, int j) {
        int a = 0;
        for (int u = max(0, j - 4); u <= min(Xn - 1, j + 4); u++)
            a = max(a, profiles[i].val(u));
        return a;
    };
    for (int i = 0; i < n; i++) {
        if (positions[i] >= 0 || (left[i] < 0 && right[i] < 0))
            continue;
        int start = max(shotStart[i], i - 15), end = min(shotEnd[i], i + 16), len = end - start;
        int top = 0, best = -1, confidence = 0;
        if (len < 15)
            continue;
        for (int j = 0; j < Xn; j++) {
            int dist =
                min(left[i] >= 0 ? abs(j - left[i]) : 999, right[i] >= 0 ? abs(j - right[i]) : 999);
            if (dist > 25)
                continue;
            int sum = 0, variation = 0, previousResponse = -1, peaks = 0, raw = 0, bright = 0;
            for (int k = start; k < end; k++) {
                int v = localMaximum(k, j);
                sum += v;
                raw += profiles[k].val(j);
                if (previousResponse >= 0)
                    variation += min(70, abs(previousResponse - v));
                previousResponse = v;
                peaks += v >= 75;
                bright += v >= 112;
            }
            bool solid = (sum >= len * 66 && variation >= len * 12 && peaks >= len / 4) ||
                         (sum >= len * 99 && variation >= len * 8 && bright >= len / 4);
            bool sparse = !solid && left[i] >= 0 && right[i] >= 0 &&
                          abs(left[i] - right[i]) <= 30 && dist <= 15 && sum >= len * 41 &&
                          variation >= len * 14 && bright >= 2;
            if (!solid && !sparse)
                continue;
            int strength =
                sum + raw / 4 + min(variation, len * 20) / 2 - len * dist / 2 + (solid ? 3000 : 0);
            if (strength > top) {
                top = strength;
                best = j;
                confidence = solid ? 2 : 1;
            }
        }
        seed[i] = best;
        level[i] = confidence;
    }
    vector<int> keep = seed;
    for (int i = 0; i < n; i++)
        if (seed[i] >= 0) {
            int hits = 0;
            for (int t = max(shotStart[i], i - 16); t < min(shotEnd[i], i + 17); t++) {
                if (seed[t] >= 0 && abs(seed[t] - seed[i]) <= 10)
                    hits++;
                else if (positions[t] >= 0 && abs(positions[t] - leftX - seed[i]) <= 10)
                    hits++;
            }
            if (hits < 10)
                keep[i] = -1;
        }
    for (int i = 0; i < n; i++) {
        if (positions[i] >= 0 || (left[i] < 0 && right[i] < 0))
            continue;
        int pos = i;
        if (keep[pos] < 0) {
            for (int d = 1; d <= 17 && keep[pos] < 0; d++)
                for (int k : {i - d, i + d})
                    if (k >= shotStart[i] && k < shotEnd[i] && keep[k] >= 0) {
                        pos = k;
                        break;
                    }
        }
        if (keep[pos] < 0)
            continue;
        int best = keep[pos], peakOffset = best;
        float peak = 0;
        for (int j = max(0, best - 9); j <= min(Xn - 1, best + 9); j++) {
            float s = profiles[i].val(j) / (1 + .012f * (j - best) * (j - best));
            if (s > peak) {
                peak = s;
                peakOffset = j;
            }
        }
        bool thin = level[pos] == 1;
        if (peak < (thin ? 25 : (i == pos ? 11 : 24)))
            continue;
        if (abs(pos - i) > 8 && peak < 38)
            continue;
        float weightedOffset = 0, w = 0;
        for (int j = max(0, peakOffset - 4); j <= min(Xn - 1, peakOffset + 4); j++) {
            float v = profiles[i].val(j);
            weightedOffset += j * v * v;
            w += v * v;
        }
        positions[i] = leftX + lround(weightedOffset / max(1.f, w));
        score[i] = thin ? -2 : -1;
    }
}
