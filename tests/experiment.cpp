// A white mark can be damage or part of the scene. Deliberately give the
// sequences the same middle frame, then compare what happens over time.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <stdexcept>
#include <vector>

#include "../engine/edge.hpp"

// Small adapter for the original motion check. Only luminance is needed.
namespace motion {
using namespace std;
using Byte = unsigned char;
constexpr int W = 1488, H = 1080, countIn = 15;
struct Step {
    bool cut = false;
};
Step steps[countIn];
vector<Byte> video[countIn];

/// Provide the motion check with an original synthetic row, clamping y to the nearest valid
/// row.
const Byte *row(int i, int y) {
    return video[i].data() + clamp(y, 0, H - 1) * W;
}
#include "../engine/motion.hpp"
}

namespace {
using Plane = std::vector<unsigned char>;
using motion::W;
using motion::H;
constexpr int x0 = 220, middle = 7;
static_assert(H == edge::H);
enum class Case { moving_detail, static_detail, scratch, fixed_scratch };

/// Fail the experiment with a diagnostic if an expected property is false.
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}

// A panning wall, a narrow reflection, and one defect that stays on
// the same sensor column while its brightness changes from frame to frame.
/// Draw the wall at time t relative to the middle picture. scene controls the motion and
/// mark toggles the line, allowing the same code to generate the reference.
Plane picture(int t, Case scene, bool mark) {
    Plane image(W * H);
    const bool locked = scene == Case::static_detail || scene == Case::fixed_scratch;
    const int shift = locked ? 0 : 12 * t;
    const int line = x0 + (scene == Case::moving_detail ? shift : 0);
    const double strength =
        scene == Case::scratch && t != 0 ? (std::abs(t) % 2 ? 0.31 : 0.55) : 1.0;
    std::array<double, W> texture{};
    for (int x = 0; x < W; ++x) {
        texture[x] = 8 * std::sin(0.071 * (x - shift)) + 4 * std::cos(0.157 * (x - shift));
    }
    for (int y = 0; y < H; ++y) {
        double wall = 115 + 27 * std::sin(0.023 * y) + 9 * std::cos(0.097 * y);
        for (int x = 0; x < W; ++x)
            image[y * W + x] = static_cast<unsigned char>(std::lround(wall + texture[x]));
        if (!mark)
            continue;
        double peak = (43 + 12 * std::sin(0.059 * y)) * strength;
        for (int dx = -2; dx <= 2; ++dx)
            image[y * W + line + dx] +=
                static_cast<unsigned char>(std::lround(peak * (3 - std::abs(dx)) / 3));
    }
    return image;
}

/// Sum absolute luma differences across the eleven columns centred on the known mark. Both
/// images must be full-size planes.
long long error_in_strip(const Plane &image, const Plane &clean) {
    long long total = 0;
    for (int y = 0; y < H; ++y)
        for (int x = x0 - 5; x <= x0 + 5; ++x)
            total += std::abs(int(image[y * W + x]) - int(clean[y * W + x]));
    return total;
}

/// Build one 15-frame sequence, verify the shared middle picture and check the expected
/// veto. Compare the accepted pixels to the known clean answer.
void evaluate(Case scene, const char *label, int expected, const Plane &shared) {
    for (int i = 0; i < motion::countIn; ++i)
        motion::video[i] = picture(i - middle, scene, true);
    const auto &input = motion::video[middle];
    check(input == shared, "The central images must be identical.");
    // A genuine highlight belongs in the known answer.
    const bool genuine = scene == Case::moving_detail || scene == Case::static_detail;
    const auto truth = picture(0, scene, genuine);
    bool flicker = false;
    const int veto = motion::motionCheck(middle, x0, true, true, flicker);
    Plane proposed = input;
    const auto info = edge::trial(input.data(), proposed.data(), W, x0);
    // This experiment links two operations that were used separately on
    // the feature. It deliberately supplies the suspected location.
    const Plane &result = veto == 0 ? proposed : input;
    const auto before = error_in_strip(input, truth);
    const auto after = error_in_strip(result, truth);
    std::cout << label << "  veto " << veto << "  spatial proposal " << info.changed
              << " pixels  accepted " << (veto == 0 ? info.changed : 0) << "  |error| " << before
              << " -> " << after << '\n';
    check(info.changed > 0, "Control must challenge the spatial repair.");
    check(veto == expected, "Unexpected motion decision.");
    if (scene == Case::fixed_scratch) {
        check(before > 0 && result == input, "Ambiguous input must stay unchanged.");
        return;
    }
    if (genuine) {
        check(result == truth, "Real detail was lost.");
        return;
    }
    check(flicker && before > 0 && after * 2 < before, "Scratch error did not halve.");
    for (int i = 0; i < W * H; ++i) {
        if (result[i] == input[i])
            continue;
        check(std::abs(i % W - info.center) <= 5, "Edit outside the repair strip.");
        check(result[i] < input[i], "Unexpected brightening.");
    }
}
}

/// Emit the chart cross-sections with --slice or run the motion and reconstruction
/// assertions. Return nonzero on a failed assertion.
int main(int argc, char **argv) {
    // A horizontal cross-section for the illustration in the README.
    if (argc == 2 && std::string(argv[1]) == "--slice") {
        for (Case scene : {Case::moving_detail, Case::static_detail, Case::scratch}) {
            for (int t = -middle; t <= middle; ++t) {
                const auto image = picture(t, scene, true);
                for (int x = x0 - 99; x <= x0 + 99; ++x)
                    std::cout << int(image[540 * W + x]) << ' ';
                std::cout << '\n';
            }
        }
        return 0;
    }
    try {
        const Plane shared = picture(0, Case::moving_detail, true);
        evaluate(Case::moving_detail, "Moving highlight", 1, shared);
        evaluate(Case::static_detail, "Static highlight", 2, shared);
        evaluate(Case::scratch, "Flickering mark ", 0, shared);
        // The static clip would look exactly the same if the white mark
        // were an unwavering scratch. There is no extra evidence to resolve it.
        // This is a known miss with the conservative short-burst rule.
        evaluate(Case::fixed_scratch, "Fixed mark (miss)", 2, shared);
        const auto flat = picture(0, Case::scratch, false);
        auto result = flat;
        edge::trial(flat.data(), result.data(), W, x0);
        check(flat == result, "Unmarked background changed.");
        std::cout << "Unmarked wall     unchanged\n";
        return 0;
    } catch (const std::exception &ex) {
        std::cerr << "FAIL  " << ex.what() << '\n';
        return 1;
    }
}
