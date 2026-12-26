// Local trial for a thin, stationary bright mark on smooth backgrounds.
// Work entirely in the original luminance plane. No neighbouring pictures
// or other columns of a previous restoration are used as donors.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
namespace edge {
using B = unsigned char;
constexpr int H = 1080;

/// Report read-only evidence and the actual edits separately. lo and hi bound the edited
/// columns when changed is nonzero. energy sums the subtracted luma codes.
struct Result {
    int center = 0, votes = 0, changed = 0, start = 0, end = 0, before = 0, after = 0;
    int lo = 1488, hi = -1, peak = 0;
    long long energy = 0;
};

/// Limit a confidence or blend fraction to the closed unit interval.
float clamp(float x) {
    return std::clamp(x, 0.f, 1.f);
}

/// Return the mean of four consecutive luma bytes starting at p.
float avg(const B *p) {
    return (p[0] + p[1] + p[2] + p[3]) * .25f;
}

/// Return maximum minus minimum across four consecutive luma bytes at p.
int range(const B *p) {
    auto v = std::minmax_element(p, p + 4);
    return int(*v.second) - int(*v.first);
}

/// Return the highest luma within two columns of the supplied centre.
int top(const B *p) {
    return int(*std::max_element(p - 2, p + 3));
}

/// Return a binary bright-line vote from the local peak and two four-pixel flanks. The
/// caller provides nine pixels on each side.
int votes(const B *p) {
    const float l = avg(p - 9), r = avg(p + 6);
    return top(p) - std::max(l, r) >= 5 && std::abs(l - r) <= 26 &&
           std::max(range(p - 9), range(p + 6)) <= 10;
}
// Assess the same ±3 columns against two flanks on every row before and
// after the trial. The mask of counted rows never depends on the output.
/// Test a seven-pixel core against the same two flanks for both before and after
/// measurements. Keep the scoring position fixed.
int stands(const B *p) {
    return *std::max_element(p - 3, p + 4) - std::max(avg(p - 9), avg(p + 6)) >= 5;
}

/// Test a thin bright mark near x0 in H rows of the given stride. Preload the output strip
/// from source and allow 12 input pixels per side. Return vote, extent and edit statistics.
/// Only the ±8 strip can change.
Result trial(const B *source, B *output, int stride, int x0) {
    Result stats;
    int best = -1;
    for (int x = x0 - 3; x <= x0 + 3; x++) {
        int n = 0, v = 0;
        for (int y = 0; y < H; y++) {
            const B *p = source + y * stride + x;
            if (!votes(p))
                continue;
            n++;
            v += std::min(30, std::max(0, int(*p) - std::max(int(avg(p - 9)), int(avg(p + 6)))));
        }
        int rank = 7 * n + v - 70 * std::abs(x - x0);
        if (rank > best) {
            stats.center = x;
            stats.votes = n;
            best = rank;
        }
    }
    int centre = stats.center;
    // Require support over several bands to avoid hunting for any one shiny object.
    int bands = 0;
    for (int i = 0; i < 9; i++) {
        int n = 0;
        for (int y = i * 120; y < (i + 1) * 120; y++)
            n += votes(source + y * stride + centre);
        bands += n >= 22;
    }
    // Require support along the height as well as in aggregate. A bright object in just one
    // 120-row band must not authorise a full-height repair.
    bool allowed = stats.votes >= 155 && bands >= 3;
    for (int y = 0; y < H; y++) {
        const B *p = source + y * stride + centre;
        B *q = output + y * stride + centre;
        if (allowed) {
            float left = avg(p - 9), right = avg(p + 6);
            float span = std::abs(right - left);
            float contrast = top(p) - std::max(left, right);
            float weight = clamp((contrast - 1.f) / 5) * clamp((33 - span) / 16) *
                           clamp((18 - std::max(range(p - 9), range(p + 6))) / 10.f);
            // End slopes from clean flanks, blended towards their secant. This
            // protects broad curvature in the wall. Subtract only bright excess.
            float secant = (right - left) / 15.f;
            float u = (p[-6] + p[-7] - p[-8] - p[-9]) * .25f;
            float v = (p[9] + p[8] - p[7] - p[6]) * .25f;
            u = std::clamp(u - secant, -2.f, 2.f) * .66f;
            v = std::clamp(v - secant, -2.f, 2.f) * .66f;
            for (int dx = -5; dx <= 5; dx++) {
                float z = (dx + 7.5f) / 15.f;
                float base = left + z * (right - left) + 15 * z * (1 - z) * ((1 - z) * u - z * v);
                float envelope = clamp((6 - std::abs(dx)) / 2.8f);
                int delta = int(std::lround(std::min(68.f, std::max(0.f, p[dx] - base - 1.f)) *
                                            weight * envelope));
                // Undershoot on a near-black flank must never wrap to white.
                delta = std::min(delta, int(p[dx]));
                if (delta > 0) {
                    q[dx] = B(p[dx] - delta);
                    stats.lo = std::min(stats.lo, centre + dx);
                    stats.hi = std::max(stats.hi, centre + dx);
                    ++stats.changed;
                    stats.peak = std::max(stats.peak, delta);
                    stats.energy += delta;
                }
            }
        }
        stats.before += stands(source + y * stride + x0);
        stats.after += stands(output + y * stride + x0);
    }
    return stats;
}
}
