// A second, symmetric comparison uses first-pass estimates only. Require
// good *local* alignment and a dimmer view of the damaged centre. Never
// feed an already polished output into another frame.
/// Interpolate at a fractional point in a W-stride provisional plane. Supply a valid
/// two-by-two source footprint. This accessor has no border clamp.
inline float alignedPixel(const Byte *fr, float x, float y) {
    int a = int(x), b = int(y);
    float fx = x - a, fy = y - b;
    const auto p = fr + b * W + a;
    return (1 - fy) * (p[0] + fx * (p[1] - p[0])) + fy * (p[W] + fx * (p[W + 1] - p[W]));
}

/// Refine the centre of a primary repair in out using cached flows and aligned provisional
/// neighbours. Return the number of changed samples. No final output becomes another frame's
/// reference.
int confirmDetail(int i, Byte *out) {
    if (steps[i].x < 0 || !steps[i].primaryFlicker || steps[i].score == -3)
        return 0;
    int edited = 0;
    for (int y = 1; y < H - 1; y++) {
        int x = center(i, y), levelIndex = y / spacing;
        const auto p = row(i, y) + x;
        auto d = out + W * y + x;
        struct Nearby {
            int j;
            float X, Y, shift, weight;
        };
        Nearby views[6];
        int viewCount = 0;
        for (int k = 0; k < 6; k++) {
            int t = k < 3 ? -1 - k : k - 2;
            int j = i + t;
            if (j < 0 || j >= countIn || steps[j].x < 0 || abs(steps[j].x - steps[i].x) > 10)
                continue;
            bool cut = false;
            for (int q = min(i, j) + 1; q <= max(i, j); q++)
                cut |= steps[q].cut;
            if (cut)
                continue;
            const auto &a = links[i][k][levelIndex];
            const auto &b = links[i][k][levelIndex + 1];
            if (max(a.cost, b.cost) > 10 || abs(a.dx - b.dx) + abs(a.dy - b.dy) > 2.6f)
                continue;
            float h = (y % spacing) / float(spacing), alignedX = x + a.dx + h * (b.dx - a.dx),
                  alignedY = y + a.dy + h * (b.dy - a.dy);
            if (alignedY < 1 || alignedY >= H - 2 || alignedX < 24 || alignedX >= W - 25)
                continue;
            float shift = 0, flankError = 0;
            int samples = 0;
            for (int s : {-1, 1})
                for (int u : {11, 14, 18})
                    for (int r : {-1, 0, 1}) {
                        float px = alignedX + s * u;
                        if (abs(px - center(j, int(alignedY))) < 10 || abs(px - otherMask(j)) < 10)
                            continue;
                        float lumaDifference =
                            row(i, y + r)[x + s * u] - value(j, px, alignedY + r);
                        shift += clamp(lumaDifference, -6.f, 6.f);
                        flankError += abs(lumaDifference);
                        samples++;
                    }
            if (samples < 10 || flankError >= 8.f * samples)
                continue;
            float cost = .25f * (a.cost + b.cost) + .5f * flankError / samples;
            views[viewCount++] = {j, alignedX, alignedY, .65f * shift / samples,
                                  ramp((8.f - cost) / 6.f)};
        }
        if (viewCount < 2)
            continue;
        for (int u = -7; u <= 7; u++) {
            float removed = p[u] - d[u];
            if (removed < 3.f)
                continue;
            float estimates[6], weights[6];
            int count = 0;
            for (int k = 0; k < viewCount; k++) {
                auto v = views[k];
                float sampleX = v.X + u;
                if (abs(sampleX - otherMask(v.j)) < 11)
                    continue;
                float raw = value(v.j, sampleX, v.Y) + v.shift;
                if (raw >= p[u] - 2.f)
                    continue;
                float q = alignedPixel(provisional(v.j), sampleX, v.Y) + v.shift;
                float w = v.weight * ramp((p[u] - raw - 2.f) / 8.f);
                if (w < .06f)
                    continue;
                int pos = count++;
                while (pos > 0 && estimates[pos - 1] > q) {
                    estimates[pos] = estimates[pos - 1];
                    weights[pos] = weights[pos - 1];
                    pos--;
                }
                estimates[pos] = q;
                weights[pos] = w;
            }
            if (count < 2)
                continue;
            float mid = .5f * (estimates[(count - 1) / 2] + estimates[count / 2]);
            float sum = 0, weightSum = 0;
            for (int k = 0; k < count; k++) {
                float w = weights[k] * ramp((20.f - abs(estimates[k] - mid)) / 15.f);
                sum += w * estimates[k];
                weightSum += w;
            }
            if (weightSum < .65f)
                continue;
            float target = sum / weightSum, diff = target - d[u];
            // Avoid reintroducing a bright line above the undamaged sides.
            if (diff > 0)
                diff = min(diff, max(0.f, max(p[-11], p[11]) + 1.f - d[u]));
            float trust = .76f * ramp((weightSum - .5f) / 1.65f) * ramp((8.f - abs(u)) / 3.f) *
                          ramp((removed - 3.f) / 10.f) * ramp((47.f - abs(diff)) / 27.f);
            float changeLimit = min(22.f, removed * .60f);
            int v =
                clamp(int(lroundf(d[u] + clamp(diff, -changeLimit, changeLimit) * trust)), 0, 255);
            edited += d[u] != v;
            d[u] = v;
        }
    }
    return edited;
}
