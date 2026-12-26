// A second pass on the *result*, never on the training labels. All neighbours
// expose their first-pass pixels, including across a batch boundary.
/// Return a borrowed luma pointer for slot i. Read the first reconstruction for selected
/// frames and the original for untouched ones. Later polishing must stay out of this buffer.
inline const Byte *provisional(int i) {
    const auto &s = steps[i];
    return (s.x >= 0 || s.secondX >= 0) ? corrected[i].data() : video[i].data();
}
struct Remaining {
    float signal, flat;
    int targetL, targetR;
};

/// Measure the positive residual at (x, y) in a full provisional plane. Return contrast,
/// flatness and two flank levels. The caller supplies at least 19 pixels of horizontal
/// margin.
Remaining remaining(const Byte *p, int x, int y) {
    p += x + W * y;
    int leftLevel = (p[-13] + 2 * p[-11] + p[-10] + 2) / 4;
    int rightLevel = (p[13] + 2 * p[11] + p[10] + 2) / 4;
    float texture = 0;
    for (int sign : {-1, 1})
        for (int u : {11, 13, 15, 17}) {
            auto v = p + sign * u;
            texture +=
                abs(*v - v[sign * 2]) + .5f * abs(v[y > 1 ? -2 * W : 0] - v[y < H - 2 ? 2 * W : 0]);
        }
    float flat =
        ramp((7.f - texture / 8) / 6.f) * ramp((22.f - abs(leftLevel - rightLevel)) / 17.f);
    float peak = *max_element(p - 5, p + 6) - max(leftLevel, rightLevel);
    return {min(70.f, max(0.f, peak - 1.f)), flat, leftLevel, rightLevel};
}

/// Compare a provisional line with up to six in-shot neighbours. Modify only the separate
/// output copy when the residual varies on smooth rows. Return the number of changed luma
/// samples.
int repeatIfFlicker(int i, int col, bool secondarySlot, Byte *out) {
    if (!(secondarySlot ? steps[i].secondFlicker : steps[i].primaryFlicker) &&
        steps[i].score != -90)
        return 0;
    int neighbourIndex[6], shift[6], neighbourCount = 0;
    for (int dir : {-1, 1})
        for (int t = 1; t <= 3; t++) {
            int j = i + dir * t;
            if (j < 0 || j >= countIn || steps[dir > 0 ? j : j + 1].cut)
                break;
            int c = secondarySlot ? steps[j].secondX : steps[j].x;
            neighbourIndex[neighbourCount] = j;
            shift[neighbourCount++] = abs(c - col) <= 6 ? c - col : 0;
        }
    if (neighbourCount < 2)
        return 0;
    float support[H + 1] = {}, vary[H + 1] = {};
    Remaining rows[H];
    int edits = 0;
    for (int y = 0; y < H; y++) {
        int x = secondarySlot ? col : center(i, y);
        auto a = rows[y] = remaining(provisional(i), x, y);
        int drops = 0, comparable = 0;
        if (a.flat > .22f && a.signal > 1.0f) {
            for (int k = 0; k < neighbourCount; k++) {
                auto b = remaining(provisional(neighbourIndex[k]), x + shift[k], y);
                if (b.flat < .15f || abs(a.targetL - b.targetL) + abs(a.targetR - b.targetR) > 26)
                    continue;
                comparable++;
                drops += a.signal - b.signal > max(1.9f, a.signal * .29f);
            }
        }
        float hasDrop = (drops >= 2 || (drops >= 1 && comparable <= 3)) ? 1.f : 0.f;
        vary[y + 1] = vary[y] + hasDrop;
        support[y + 1] = support[y] + a.flat * ramp(a.signal / 5.f);
    }
    if (vary[H] < 8 || support[H] < 10)
        return 0;
    for (int y = 0; y < H; y++) {
        int s = max(0, y - 10), t = min(H, y + 11);
        auto a = rows[y];
        float trust = a.flat * ramp((support[t] - support[s] - 2) / 7.f) *
                      ramp((vary[t] - vary[s] - 1) / 4.f);
        if (trust < .10f || a.signal < 1.0f)
            continue;
        int x = secondarySlot ? col : center(i, y);
        auto v = out + W * y + x;
        auto p = row(i, y) + x;
        for (int u = -8; u <= 8; u++) {
            float m = a.targetL + (a.targetR - a.targetL) * ((u + 11) / 22.f);
            if (v[u] - m < 1.6f || p[u] < v[u] || p[u] < max(a.targetL, a.targetR) + 3)
                continue;
            int q = int(lroundf(v[u] + (m - v[u]) * trust * ramp((9.f - abs(u)) / 3.f)));
            edits += q != v[u];
            v[u] = clamp(q, 0, 255);
        }
    }
    return edits;
}
