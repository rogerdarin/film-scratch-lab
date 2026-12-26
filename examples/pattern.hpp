#pragma once
// A deterministic pan across curved edges, fine stripes and a luminance ramp.
// No stored picture data. Damage varies in opacity, width and tilt.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
namespace pan {
using namespace std;
using Byte = unsigned char;
constexpr int W = 1488, H = 1080, N = 84, X = 220, stride = W + 4 * N;
constexpr int pixels = W * H, bytes = pixels * 3 / 2;
using Plane = vector<Byte>;

/// Interpolate between two luma levels across a smooth edge, using signed pixel distance to
/// the boundary.
double blend(double a, double b, double distance) {
    const double t = clamp(0.5 + 0.48 * distance, 0., 1.);
    return a + t * t * (3 - 2 * t) * (b - a);
}

/// Generate an oversize clean landscape. Each frame reads a different window, moving the
/// crop by two pixels per frame.
Plane target() {
    Plane pattern(stride * H);
    for (int col = 0; col < stride; ++col) {
        const double x = col - 2 * (N / 2) - X;
        const double ridge = 360 - x * .32 - 52 * sin(.009 * x - .43);
        const double near = 515 + 52 * sin(.016 * x + .4) + x * .06;
        const double front = 603 - .32 * x - 54 * sin(.012 * x - .88);
        for (int y = 0; y < H; ++y) {
            double z = 72 + .24 * y + 6 * sin(.016 * x + .009 * y);
            z = blend(z, 228, 91 - hypot(x - 34, y - 278));
            z = blend(z, 125 - .08 * (y - ridge) + 8 * cos(.026 * x), y - ridge + 5);
            z = blend(z, 61 + .31 * (y - ridge), y - ridge);
            z = blend(z, 188 - .15 * (y - near), y - near + 3);
            z = blend(z, 133 - .23 * (y - near) + 13 * cos(.3 * (y - near)), y - near);
            z = blend(z, 45 + .24 * (y - front) + 6 * cos(.05 * x), y - front);
            z = blend(z, 110 + 30 * cos(.08 * x + .12 * y), y - 830 - .28 * x);
            pattern[y * stride + col] = Byte(lround(clamp(z, 16., 235.)));
        }
    }
    return pattern;
}

/// Modify a single full-width row in place. Frame t and row y determine tilt, width and
/// gaps. strength controls opacity and selects the weaker profile.
void add_mark(Byte *row, int t, int y, double strength) {
    const double z = 2.15 * t;
    const double f = sin(.084 * y + z + 1.4 * sin(.046 * y - 1.81 * t));
    const double gaps = clamp(.76 + .40 * sin(.031 * y - 1.31 * t) + .34 * f, .04, 1.);
    const double alpha = strength * (.61 + .24 * sin(z + .15 * y) + .12 * f) * gaps;
    const double centre = (y - 540) * .00265 + .52 * sin(.019 * y + z);
    const double width = (strength == 1. ? 3.8 : 2.45) + .4 * sin(.037 * y + z);
    for (int u = -10; u <= 10; ++u) {
        const double k = abs(u - centre) / width;
        const double peak = exp(-k * k * k);
        const double rim = exp(-12 * (k - 1.16) * (k - 1.16));
        double p = row[X + u];
        row[X + u] = Byte(lround(clamp(p + alpha * ((234 - p) * peak - 15 * rim), 0., 255.)));
    }
}
} // namespace pan
