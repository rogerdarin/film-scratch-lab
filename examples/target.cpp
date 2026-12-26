// ./target input writes the scratched test signal to stdout as raw yuv420p.
// ./target score compares a decoded result on stdin with the pristine pattern.
#include "pattern.hpp"
using namespace pan;
using namespace std;

/// Write clean, damaged or faint raw YUV frames, or read a decoded repair in score mode.
/// Score against the original landscape and reject spill, extra frames or failure to
/// improve.
int main(int argc, char **argv) {
    const string mode = argc == 2 ? argv[1] : "";
    if (mode != "input" && mode != "clean" && mode != "faint" && mode != "score")
        return 2;
    Plane clean(bytes, 128), input(bytes, 128), result(bytes);
    const auto chart = target();
    long long before = 0, after = 0, spill = 0, changed = 0;
    for (int t = 0; t < N; ++t) {
        for (int y = 0; y < H; ++y) {
            memcpy(clean.data() + W * y, chart.data() + stride * y + 2 * t, W);
        }
        input = clean;
        if (mode != "clean") {
            for (int y = 0; y < H; ++y)
                add_mark(input.data() + W * y, t, y, mode == "faint" ? .35 : 1.);
        }
        if (mode != "score") {
            if (fwrite(input.data(), 1, bytes, stdout) != bytes)
                return 3;
            continue;
        }
        if (fread(result.data(), 1, bytes, stdin) != bytes)
            return 4;
        changed += result != input;
        for (int y = 0; y < H; ++y) {
            const Byte *p = clean.data() + y * W, *r = result.data() + y * W;
            if (memcmp(p, r, X - 28) || memcmp(p + X + 28, r + X + 28, W - X - 28))
                ++spill;
            for (int x = X - 28; x < X + 28; ++x) {
                const int a = input[y * W + x] - p[x], b = r[x] - p[x];
                before += a * a;
                after += b * b;
            }
        }
        if (memcmp(clean.data() + pixels, result.data() + pixels, bytes - pixels))
            ++spill;
    }
    if (mode == "score") {
        if (fgetc(stdin) != EOF || !feof(stdin))
            return 5;
        constexpr double n = 56. * H * N;
        cout << "Changed " << changed << "/" << N << " frames. Strip MSE " << before / n << " -> "
             << after / n << ". Off-strip or chroma violations " << spill << ".\n";
        if (spill || !changed || after >= before)
            return 6;
    }
    return fflush(stdout) != 0;
}
