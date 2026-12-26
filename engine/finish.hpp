// On uniform areas the same line may be present in almost every reference.
// When both flanks are smooth and agree, trust the local brightness gradient.
// Avoid extrapolating across boundaries, even when the scratch is strong.
/// Read source rows and adjust the provisional output through row accessors. Fit a local
/// gradient to smooth, agreeing sides near col. The tilt here is specific to this transfer.
template <class Source, class Dest> void finish(Source input, Dest result, int col) {
    struct Stripe {
        float clean, abnormal, peak, edge;
    };
    Stripe rowEvidence[H];
    auto base = [=](int y) { return col + int(lroundf((y - 555) * .00265f)); };
    for (int y = 0; y < H; y++) {
        int x = base(y);
        const Byte *p = input(y) + x;
        float side = 0;
        for (int s : {-1, 1})
            for (int c = 11; c <= 17; c += 2) {
                side += abs(p[s * c] - p[s * (c + 2)]);
                side += .45f *
                        abs(input(min(H - 1, y + 2))[x + s * c] - input(max(0, y - 2))[x + s * c]);
            }
        side *= .125f;
        int peak = *max_element(p - 5, p + 6) - max(p[-11], p[11]);
        int border = abs(p[-11] - p[11]);
        float flat = ramp((9.0f - side) / 7.0f) * ramp((34.f - border) / 26.f);
        rowEvidence[y] = {flat, ramp((peak - 4) / 10.f), ramp((peak - 8) / 32.f), float(border)};
    }
    for (int y = 0; y < H; y++) {
        int x = base(y);
        auto p = input(y) + x;
        auto v = result(y) + x;
        float support = 0, strong = 0, flat = 0;
        for (int k = max(0, y - 13); k <= min(H - 1, y + 13); k++) {
            support += rowEvidence[k].abnormal;
            strong += rowEvidence[k].peak;
            flat += rowEvidence[k].clean;
        }
        float match = rowEvidence[y].clean * ramp(flat / 14.f);
        float confidence = max(ramp(support / 11.f), ramp(strong / 4.f));
        float full = match * confidence;
        int leftLevel = (p[-12] + 2 * p[-11] + p[-10] + 2) / 4,
            rightLevel = (p[10] + 2 * p[11] + p[12] + 2) / 4;
        for (int u = -10; u <= 10; u++) {
            float prediction = v[u], observed = p[u];
            float gradient = leftLevel + (rightLevel - leftLevel) * ((u + 11) / 22.f);
            float boost = ramp((observed - max(leftLevel, rightLevel) - 7) / 34.f) *
                          ramp((observed - prediction - 5) / 22.f);
            float fall = ramp((11.f - abs(u)) / 3.6f);
            float agreement =
                ((observed - prediction) * (observed - gradient) > 0.f)
                    ? ramp(abs(observed - prediction) / (.28f * abs(observed - gradient) + 1.25f))
                    : 0.f;
            float flatEvidence = ramp((flat - 21.f) / 6.f) *
                                 ramp((12.f - rowEvidence[y].edge) / 10.f) *
                                 ramp((observed - max(leftLevel, rightLevel) - 3.f) / 9.f);
            float mix = max(full, match * boost) * max(agreement, flatEvidence);
            float q = prediction + (gradient - prediction) * mix * fall;
            if (q > max(leftLevel, rightLevel) + 3.f && observed > q && confidence > 0) {
                float safe = ramp((42.f - rowEvidence[y].edge) / 33.f);
                float fix = boost * fall * confidence * safe;
                q += (max(leftLevel, rightLevel) + 1.f - q) * fix * .85f;
            }
            v[u] = clamp(int(lroundf(q)), 0, 255);
        }
    }
}
