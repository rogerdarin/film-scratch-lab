// Suppress only a strongly supported narrow ridge. Interpolate between
// undamaged flanks on smooth regions, keeping the baseline estimate at
// textured transitions. A negative overshoot can also be part of the ridge.
/// Inspect the original frame and residual in dest at byte stride S. Use a straight or
/// tilted centre according to upright. Return the edit count, including zero for
/// insufficient evidence.
template <int S> int strongPass(const Byte *frame, Byte *dest, int x0, bool upright) {
    const auto signature = assess(frame, S, x0);
    if (signature.bands < 10 || signature.clean < 75 || signature.rows < 140 ||
        signature.strong < 80 || signature.span < 13)
        return 0;
    const float globalSupport = ramp((signature.rows - 130) / 70.f) *
                                ramp((signature.strong - 70) / 65.f) *
                                ramp((signature.clean - 65) / 55.f);
    int changed = 0;
    int residual = 0;
    float vertical = 0;
    for (int y = 0; y < H; y++) {
        int x = x0 + (upright ? 0 : int(lroundf((y - 555) * .00265f)));
        auto q = dest + S * y + x;
        int l = (q[-13] + q[-10]) / 2, r = (q[13] + q[10]) / 2;
        if (y >= 4)
            for (int c : {-16, -12, 12, 16})
                vertical += min(36, abs(q[c] - q[c - 4 * S]));
        residual += (*max_element(q - 4, q + 5) >= max(l, r) + 10);
    }
    float evidence =
        ramp((float(residual) / H - .32f) / .12f) * ramp((6.5f - vertical / (4 * H)) / 2.4f);
    if (evidence <= 0)
        return 0;
    struct Row {
        float l, r, tex, vert, diff, peak;
    };
    Row rowStats[H];
    float prefixSupport[H + 1] = {};
    auto locate = [=](int y) { return upright ? x0 : x0 + int(lroundf((y - 555) * .00265f)); };
    for (int y = 0; y < H; y++) {
        const auto p = frame + S * y + locate(y);
        float l = (p[-12] + 2 * p[-11] + p[-10]) * .25f, r = (p[10] + 2 * p[11] + p[12]) * .25f;
        float tex = 0, vert = 0;
        for (int sign : {-1, 1})
            for (int c : {10, 12, 14, 16}) {
                const auto q = p + sign * c;
                tex += abs(*q - q[2 * sign]);
                vert += abs(q[(y > 1 ? -2 : 0) * S] - q[(y < H - 2 ? 2 : 0) * S]);
            }
        float peak = *max_element(p - 5, p + 6) - max(l, r);
        rowStats[y] = {l, r, tex / 8, vert / 8, abs(l - r), peak};
        prefixSupport[y + 1] = prefixSupport[y] + ramp((peak - 2) / 12.f);
    }
    for (int y = 0; y < H; y++) {
        const auto p = frame + S * y + locate(y);
        auto v = dest + S * y + locate(y);
        auto [l, r, tex, vert, diff, peak] = rowStats[y];
        int lo = max(0, y - 12), hi = min(H, y + 13);
        float continuous = (prefixSupport[hi] - prefixSupport[lo]) / (hi - lo);
        float trust = evidence * globalSupport * ramp((continuous - .045f) / .3f);
        float smoothRegion =
            ramp((16.f - tex) / 9.f) * ramp((25.f - vert) / 19.f) * ramp((74.f - diff) / 44.f);

        if (trust < .01f)
            continue;
        for (int u = -9; u <= 9; u++) {
            float linearEstimate = l + (r - l) * ((u + 11) / 22.f);
            float delta = p[u] - linearEstimate;
            float above = ramp((p[u] - max(l, r) - 3.f) / 8.f);
            float bright = ramp((v[u] - max(l, r) - .5f) / 1.5f);
            float support = max(above, bright);
            float level = max(smoothRegion * support, above * ramp((35.f - tex - vert) / 22.f) *
                                                          ramp((84.f - diff) / 45.f));
            float amount = trust * level * ramp((10.f - abs(u)) / 3.f);
            float base = v[u];
            float cap = max(l, r) + .15f * tex + .05f * vert + .3f;
            if (base > cap && p[u] >= base && peak > 4) {
                float confidence = ramp((60.f - tex - vert) / 40.f) * ramp((112.f - diff) / 50.f);
                base += (cap - base) * trust * confidence * ramp((10.f - abs(u)) / 3.f);
            }
            // A pitted spot often has a dark rim. Taper at the edges.
            float rim = trust * ramp((11.f - tex) / 7.f) * ramp((10.f - vert) / 6.f) *
                        ramp((39.f - diff) / 24.f) * ramp((9.f - abs(u)) / 3.f);
            amount = max(amount, rim);
            if (delta < 0 && diff > 15 && base < linearEstimate)
                amount *= ramp((47.f - diff) / 27.f);
            int z = lroundf(base + (linearEstimate - base) * amount);
            changed += z != v[u];
            v[u] = clamp(z, 0, 255);
        }
    }
    return changed;
}

// Hairline marks are often only two or three pixels wide. Look for the
// same narrow, one-sided peak on many nearby rows. Fit an even shorter
// bridge on smooth material, with lower weights at edges and in texture.
/// Refine a nearly upright line at x in dest using original rows of stride S. Require
/// distributed support before fitting a short bridge. Return the number of changed samples.
template <int S> int hairlinePass(const Byte *frame, Byte *dest, int x) {
    const auto signature = assess(frame, S, x);
    if (signature.tall < 8 || signature.clean < 92 || signature.bands < 10 || signature.span < 13)
        return 0;
    struct Samples {
        float l, r, flat, peak;
    };
    Samples rowStats[H];
    float prefixSupport[H + 1] = {};
    for (int y = 0; y < H; y++) {
        auto p = frame + S * y + x;
        float l = (p[-8] + p[-7] + p[-6]) / 3.f, r = (p[6] + p[7] + p[8]) / 3.f;
        int hi = 0;
        for (int k = -3; k <= 3; k++)
            hi = max(hi, int(p[k]));
        float peak = hi - max(l, r), side = 0;
        for (int s : {-1, 1})
            for (int j : {6, 8, 10}) {
                auto q = p + s * j;
                side += abs(q[0] - q[s * 2]) +
                        .45f * abs(q[(y >= 2 ? -2 : 0) * S] - q[(y < H - 2 ? 2 : 0) * S]);
            }
        float flat = ramp((7.f - side / 6) / 5.f) * ramp((22.f - abs(l - r)) / 14.f);
        rowStats[y] = {l, r, flat, peak};
        prefixSupport[y + 1] = prefixSupport[y] + flat * ramp((peak - 2.f) / 7.f);
    }
    int changed = 0;
    for (int y = 0; y < H; y++) {
        auto [l, r, flat, peak] = rowStats[y];
        int lo = max(0, y - 10), hi = min(H, y + 11);
        float confidence =
            flat * ramp(((prefixSupport[hi] - prefixSupport[lo]) / (hi - lo) - .12f) / .37f) *
            ramp((peak - 2.f) / 6.f);
        if (confidence <= .02f)
            continue;
        auto p = frame + y * S + x;
        auto v = dest + y * S + x;
        for (int j = -5; j <= 5; j++) {
            float target = l + (r - l) * ((j + 7) / 14.f);
            if (max(abs(p[j] - target), abs(v[j] - target)) < 1.5f)
                continue;
            float weight = confidence * ramp((6.f - abs(j)) / 2.75f);
            int val = clamp(int(lroundf(v[j] + (target - v[j]) * weight)), 0, 255);
            changed += v[j] != val;
            v[j] = val;
        }
    }
    return changed;
}
