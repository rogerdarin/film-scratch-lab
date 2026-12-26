using Broad = array<Byte, W / 2>;

/// Fill a zero-initialised half-width profile from a complete luma frame. Each bin combines
/// a pair of columns, so a bin index must be doubled for the output position.
void bright(Broad &profile, const Byte *image) {
    int total[W / 2] = {};
    for (int y0 = 0; y0 < H; y0 += 60) {
        int band[W / 2] = {};
        for (int y = y0 + 3; y < y0 + 60; y += 8) {
            auto p = image + y * W;
            for (int x = 20; x < W - 20; x += 2) {
                int b = p[x] + p[x + 1] - max(p[x - 14] + p[x - 13], p[x + 14] + p[x + 15]);
                band[x / 2] += clamp(b - 5, 0, 88);
            }
        }
        for (int u = 13; u < W / 2 - 13; u++) {
            int a = band[u] * 2 + band[u - 1] + band[u + 1];
            total[u] += min(1250, a);
        }
    }
    for (int u = 19; u < W / 2 - 19; u++) {
        int background = total[u - 7] + total[u - 5] + total[u + 5] + total[u + 7];
        int v = total[u] - background / 7;
        profile[u] = clamp((v + 38) / 76, 0, 255);
    }
}
// Additional very bright lines can flash up anywhere in a damaged section.
// Require a consistent position in several pictures, strong contrast relative
// to the surrounding scene, and a clean reference on either side of the burst.
/// Read aligned profiles, primary positions and cut flags. Return one additional
/// full-resolution column per frame or −1. This proposes short events before the independent
/// motion check.
template <class Records>
vector<int>
findBursts(const vector<Broad> &profiles, const vector<int> &primary, const Records &records) {
    const int n = primary.size();
    vector<int> provisionalX(n, -1), result(n, -1), primaryCount(n + 1);
    for (int i = 0; i < n; i++)
        primaryCount[i + 1] = primaryCount[i] + (primary[i] >= 0);
    auto maxAt = [&](int i, int x, int r) {
        return int(*max_element(profiles[i].begin() + x - r, profiles[i].begin() + x + r + 1));
    };
    for (int i = 7; i + 7 < n; i++) {
        if (primaryCount[min(n, i + 126)] - primaryCount[max(0, i - 125)] < 16)
            continue;
        bool cut = false;
        for (int k = i - 6; k <= i + 7; k++)
            cut |= records[k].cut;
        if (cut)
            continue;
        int best = 0;
        for (int j = 32; j < W / 2 - 32; j++) {
            int v = profiles[i][j];
            if (v < 130 || (primary[i] >= 0 && abs(2 * j - primary[i]) < 45))
                continue;
            int neighbourPeak = max(maxAt(i - 7, j, 17), maxAt(i + 7, j, 17));
            int evidence = 100 * v - 82 * neighbourPeak;
            if (evidence < 9100 || evidence <= best)
                continue;
            int hits = 0;
            for (int k = i - 3; k <= i + 3; k++)
                hits += maxAt(k, j, 6) >= 117;
            if (hits < 3)
                continue;
            best = evidence;
            provisionalX[i] = j * 2;
        }
    }
    for (int i = 7; i + 7 < n; i++)
        if (provisionalX[i] >= 0) {
            int hits = 0;
            for (int k = i - 3; k <= i + 3; k++)
                hits += abs(provisionalX[k] - provisionalX[i]) <= 14;
            if (hits >= 3)
                result[i] = provisionalX[i];
        }
    return result;
}
