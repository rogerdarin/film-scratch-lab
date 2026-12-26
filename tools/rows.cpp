// Paired teaching data for fit.py. Sample a known path through a synthetic
// pan. Keep this separate from the blind, automatic, end-to-end demo.
#include <stdexcept>
#include "../examples/pattern.hpp"
#define SCRATCH_COLLECT
using namespace std;

const unsigned char *truth;

/// Subsample paired pixels on a fixed grid. Write the signed error, positive scale and 43
/// features as native float32 values. truth must point to the registered clean frame.
void collectPixel(int x, int y, float pixel, float scale, const float (&features)[43]) {
    // A regular subsample of the known answer keeps the example small.
    if ((x + 7 * y) % 11)
        return;
    const float d = pixel - truth[y * pan::W + x];
    const float prefix[2] = {d, scale};
    if (fwrite(prefix, sizeof(float), 2, stdout) != 2 ||
        fwrite(features, sizeof(float), 43, stdout) != 43)
        throw runtime_error("Cannot save training data.");
}

#include "../engine/core.cpp"

/// Build aligned synthetic source and reference pictures. Feed a known column to the engine
/// and emit sampled training rows for strong, faint and absent marks.
int main() {
    static_assert(sizeof(float) == 4);
    static_assert(W == pan::W && H == pan::H && T >= pan::N);
    const auto target = pan::target();
    countIn = pan::N;
    vector<Byte> pristine(W * H);
    for (double strength : {1., .35, 0.}) {
        for (int i = 0; i < countIn; ++i) {
            video[i].resize(W * H);
            steps[i].x = pan::X;
            steps[i].score = 80;
            for (int y = 0; y < H; ++y) {
                auto row = video[i].data() + y * W;
                memcpy(row, target.data() + y * pan::stride + 2 * i, W);
                pan::add_mark(row, i, y, strength);
            }
        }
        for (int i : {33, 39, 45, 50}) {
            for (int y = 0; y < H; ++y)
                memcpy(pristine.data() + y * W, target.data() + y * pan::stride + 2 * i, W);
            truth = pristine.data();
            corrected[i] = video[i];
            recover(i, false);
        }
    }
    return fflush(stdout) == 0 ? 0 : 1;
}
