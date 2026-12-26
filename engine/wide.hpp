// Find sparse whole-picture candidates. The original high resolution
// detector remains a separate vote, so its score cannot be diluted.
struct Pin {
    int x = -1, v = 0, bands = 0;
};
using Picks = array<Pin, 8>;
using Hint = array<Pin, 3>;

/// Rank up to eight peaks and three weaker hints in a full luma frame. Pass fresh output
/// arrays. The weaker list can add review notes only.
void narrowAcross(Picks &peaks, const Byte *frame, Hint &hint) {
    int faintResponse[W] = {};
    int bandScore[W]{}, bandCoverage[W]{};
    for (int y0 = 0; y0 < H; y0 += 60) {
        int total[W]{};
        for (int y = y0 + 3; y < y0 + 60; y += 8) {
            auto p = frame + y * W;
            for (int x = 59; x < W - 58; x++) {
                int h = p[x] - max(p[x - 11], p[x + 11]);
                if (h >= 3 && h <= 20 && abs(p[x - 11] - p[x + 11]) < 14 &&
                    abs(p[x - 11] - p[x - 15]) + abs(p[x + 11] - p[x + 15]) < 11)
                    faintResponse[x] += min(6, h - 1);
                if (h < 4)
                    continue;
                int roughness = abs(p[x - 11] - p[x - 15]) + abs(p[x + 11] - p[x + 15]) +
                                abs(p[x - 11] - p[x + 11]) / 2;
                int v = clamp(h - 2, 0, 32) * clamp(32 - roughness, 0, 24);
                total[x] += v;
            }
        }
        for (int x = 61; x < W - 60; x++) {
            int q = (total[x] * 2 + total[x - 1] + total[x + 1]) / 96;
            bandScore[x] += min(128, q);
            bandCoverage[x] += q >= 12;
        }
    }
    // The following low-amplitude trace can only add a note to the report.
    int hintRank[W]{};
    for (int x = 64; x <= W - 64; x++) {
        int gap = 2 * faintResponse[x] - faintResponse[x - 10] - faintResponse[x + 10];
        if (gap > 65)
            hintRank[x] = gap;
    }
    for (auto &h : hint) {
        int x = max_element(hintRank + 64, hintRank + W - 63) - hintRank;
        if (!hintRank[x])
            break;
        h = {x, hintRank[x], 0};
        fill(hintRank + x - 9, hintRank + x + 10, 0);
    }
    int strength[W]{};
    for (int x = 64; x <= W - 64; x++) {
        int bg = bandScore[x - 14] + bandScore[x + 14] + bandScore[x - 8] + bandScore[x + 8];
        int v = bandScore[x] - bg / 5;
        if (bandCoverage[x] >= 3 && v > 58)
            strength[x] = v;
    }
    for (auto &p : peaks) {
        int x = max_element(strength + 64, strength + W - 63) - strength;
        if (!strength[x])
            break;
        p = {x, strength[x], bandCoverage[x]};
        fill(strength + x - 8, strength + x + 9, 0);
    }
}

/// Test peak persistence and variation within each shot. Fill a free position in the primary
/// or second track and update its score encoding. Save doubtful cases for review.
template <class Records>
void extendFaint(const Records &records,
                 const vector<Picks> &peaks,
                 vector<int> &primaryX,
                 vector<int> &score,
                 vector<int> &secondX,
                 vector<int> &review) {
    const int n = records.size();
    for (int lo = 0, hi; lo < n; lo = hi) {
        for (hi = lo + 1; hi < n && !records[hi].cut; hi++) {
        }
        for (int i = lo; i < hi; i++) {
            if (primaryX[i] >= 0 && secondX[i] >= 0)
                continue;
            int top = 0, chosen = -1, reviewRank = 0;
            for (auto p : peaks[i]) {
                if (p.x < 0)
                    break;
                if ((secondX[i] >= 0 && abs(secondX[i] - p.x) < 45) ||
                    (primaryX[i] >= 0 && abs(primaryX[i] - p.x) < 45))
                    continue;
                int a = max(lo, i - 14), b = min(hi, i + 15), hits = 0, tall = 0, changes = 0,
                    pairs = 0, minStrength = 1 << 25, maxStrength = 0, prev = -1;
                int offsets = 0, level = 0;
                for (int j = a; j < b; j++) {
                    Pin best;
                    for (auto q : peaks[j]) {
                        if (q.x < 0)
                            break;
                        if (abs(q.x - p.x) <= 6 && q.v > best.v)
                            best = q;
                    }
                    if (best.x < 0) {
                        prev = -1;
                        continue;
                    }
                    hits++;
                    tall += best.bands >= 9;
                    offsets += abs(best.x - p.x);
                    level += best.v;
                    if (prev >= 0) {
                        pairs++;
                        changes += abs(prev - best.v) >= max(32, (prev + best.v) / 16);
                    }
                    minStrength = min(best.v, minStrength);
                    maxStrength = max(best.v, maxStrength);
                    prev = best.v;
                }
                bool left = p.x >= leftX && p.x < rightX;
                int rank = level + 150 * tall + 120 * changes - 80 * offsets + (left ? 1000 : 0);
                bool distinct = changes >= max(3, pairs / 4) &&
                                maxStrength - minStrength >= max(80, maxStrength / 5);
                bool plausible = hits >= 7 && tall >= 3 && level >= hits * 192;
                bool enough = hits >= max(10, (b - a) * (left ? 4 : 5) / 7) &&
                              tall * 3 >= hits * (left ? 1 : 2) && offsets <= 3 * hits &&
                              level >= hits * (left ? 215 : 335);
                bool approved =
                    plausible && enough && distinct && p.bands >= 6 && p.v >= (left ? 156 : 235);
                if (approved && rank > top) {
                    top = rank;
                    chosen = p.x;
                } else if (rank > reviewRank &&
                           ((plausible &&
                             (distinct || (tall >= 6 && maxStrength - minStrength >= 70))) ||
                            (hits >= 10 && offsets <= hits * 3 && changes >= 4 &&
                             maxStrength >= 102 && maxStrength - minStrength >= 48))) {
                    reviewRank = rank;
                    review[i] = p.x;
                }
            }
            if (chosen >= 0) {
                // The special primary score −3 selects the fine-line branch. If the primary slot is
                // occupied, pack the persistent second marker into its score.
                if (primaryX[i] < 0) {
                    primaryX[i] = chosen;
                    score[i] = -3;
                } else {
                    secondX[i] = chosen;
                    score[i] += 512;
                }
                review[i] = -1;
            }
        }
    }
}

/// Add stable but flickering low-amplitude hints to empty review slots. The candidate
/// vectors remain read-only so reporting cannot authorise a repair.
template <class Records>
void reviewWeak(const Records &records,
                const vector<Hint> &hints,
                vector<int> &report,
                const vector<int> &primaryX,
                const vector<int> &secondX) {
    int n = hints.size();
    for (int i = 0; i < n; i++) {
        if (report[i] >= 0)
            continue;
        for (auto p : hints[i]) {
            if (p.x < 0)
                break;
            if (abs(primaryX[i] - p.x) < 32 || abs(secondX[i] - p.x) < 32)
                continue;
            int hits = 1, spread = 0, changes = 0, low = p.v, high = p.v;
            for (int dir : {-1, 1}) {
                int last = p.v;
                for (int t = 1; t <= 15; t++) {
                    int j = i + dir * t;
                    if (j < 0 || j >= n || records[dir > 0 ? j : j + 1].cut)
                        break;
                    int v = 0;
                    for (auto q : hints[j])
                        if (q.x >= 0 && abs(q.x - p.x) <= 6) {
                            v = q.v;
                            hits++;
                            spread += abs(p.x - q.x);
                            high = max(v, high);
                            low = min(v, low);
                            break;
                        }
                    if (v && last && abs(v - last) >= 24)
                        changes++;
                    last = v;
                }
            }
            if (hits >= 10 && spread <= 3 * hits && changes >= 3 && high - low >= 55) {
                report[i] = p.x;
                break;
            }
        }
    }
}

// A pin may lose the rolling vote near an end or a short dip in a
// sustained whole-width track. Test its own contrast and extent first.
// Only the unextended, accepted scan proposals can be anchors. The
// later motion, isolation and flicker tests still run on every addition.
/// Extend a previously proposed thin track into short dips. Read the frozen anchor list,
/// write new positions and encoded scores, and clear redundant review hints. Later motion
/// checks can still reject them.
template <class Records>
void followHairline(const Records &records,
                    const vector<Picks> &pins,
                    vector<int> &primary,
                    vector<int> &score,
                    vector<int> &secondX,
                    vector<int> &review) {
    int n = records.size();
    vector<int> anchor(n, -1);
    for (int k = 0; k < n; k++) {
        int p = score[k] >= 500 ? secondX[k] : (score[k] == -3 ? primary[k] : -1);
        if (p > rightX + 16 && p < W - 73)
            anchor[k] = p;
    }
    vector<int> totals(n + 1);
    for (int i = 0; i < n; i++)
        totals[i + 1] = totals[i] + (anchor[i] >= 0);
    for (int i = 0; i < n; i++) {
        if (totals[min(n, i + 97)] - totals[max(0, i - 96)] < 4)
            continue;
        if (anchor[i] >= 0 || (primary[i] >= 0 && secondX[i] >= 0))
            continue;
        for (auto p : pins[i]) {
            if (p.x < 0)
                break;
            if (p.x <= rightX + 16 || p.x >= W - 73 || p.bands < 3 || p.v < 110)
                continue;
            if ((primary[i] >= 0 && abs(p.x - primary[i]) < 45) ||
                (secondX[i] >= 0 && abs(p.x - secondX[i]) < 45))
                continue;
            int nearest = 100, anchors = 0, tallMatches = 0, minStrength = p.v, maxStrength = p.v;
            for (int d : {-1, 1}) {
                for (int t = 1; t <= 24; t++) {
                    int j = i + d * t;
                    if (j < 0 || j >= n || records[d > 0 ? j : j + 1].cut)
                        break;
                    if (abs(anchor[j] - p.x) <= 5) {
                        anchors++;
                        nearest = min(nearest, t);
                    }
                    if (t > 10)
                        continue;
                    for (auto q : pins[j])
                        if (abs(q.x - p.x) <= 5 && q.bands >= 8) {
                            tallMatches++;
                            minStrength = min(minStrength, q.v);
                            maxStrength = max(maxStrength, q.v);
                            break;
                        }
                }
            }
            bool nextTo = anchors >= 10 && nearest <= 13 && tallMatches >= 6 &&
                          maxStrength - minStrength >= max(90, maxStrength / 7) && p.bands >= 7 &&
                          p.v >= 275;
            if (!nextTo) {
                // Bridge a longer dip only between two independent groups of
                // anchors in this shot, with a real pin on most intermediate frames.
                int anchorsPerSide[2] = {}, distance[2] = {}, traces = 0, span = 0, high = 0,
                    low = 3000;
                for (int d : {-1, 1}) {
                    int which = d > 0;
                    for (int t = 1; t <= 96; t++) {
                        int j = i + d * t;
                        if (j < 0 || j >= n || records[d > 0 ? j : j + 1].cut)
                            break;
                        span++;
                        for (auto q : pins[j])
                            if (abs(q.x - p.x) <= 5 && q.v >= 95) {
                                traces++;
                                high = max(high, q.v);
                                low = min(low, q.v);
                                break;
                            }
                        if (abs(anchor[j] - p.x) <= 5) {
                            if (!anchorsPerSide[which])
                                distance[which] = t;
                            if (++anchorsPerSide[which] >= 12)
                                break;
                        }
                    }
                }
                bool bridge = anchorsPerSide[0] >= 4 && anchorsPerSide[1] >= 4 &&
                              anchorsPerSide[0] + anchorsPerSide[1] >= 12 &&
                              distance[0] + distance[1] <= 96;
                bool tail = anchors >= 4 && nearest <= 10 && p.v >= 175 && p.bands >= 4;
                if ((!bridge && !tail) || traces * 5 < span * 3 || high - low < max(110, high / 4))
                    continue;
            }
            if (primary[i] < 0) {
                primary[i] = p.x;
                score[i] = -3;
            } else {
                secondX[i] = p.x;
                score[i] += 512;
            }
            if (abs(review[i] - p.x) < 32)
                review[i] = -1;
            break;
        }
    }
}
