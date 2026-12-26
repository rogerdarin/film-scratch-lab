// Optional, reviewed output operations. The automatic detector never selects
// these treatments. An explicit thin-line instruction owns at most 17 columns.
#include "edge.hpp"
#include "fold.hpp"

/// At most one optional operation per frame. Disabled columns are −1. Only a fold uses
/// zero-based age and total interval length, both in frames.
struct Finish {
    int thin = -1, fold = -1, age = 0, length = 0;
};

/// Load and validate one thin or fold instruction per frame from the plan's .finish sidecar.
/// Reject a malformed length or an unsafe column before reading pictures.
vector<Finish> readFinish(const string &plan, int frameCount) {
    vector<Finish> result(frameCount);
    ifstream file(plan + ".finish");
    check(bool(file), "Missing finishing plan.");
    for (auto &f : result) {
        check(bool(file >> f.thin >> f.fold >> f.age >> f.length), "Truncated finishing plan.");
        const bool validThin = f.thin == -1 || (f.thin >= 12 && f.thin < W - 12);
        const bool validFold = f.fold == -1 || (f.thin == -1 && f.fold >= 30 && f.fold <= W - 34 &&
                                                f.age >= 0 && f.age < f.length && f.length > 0);
        check(validThin && validFold, "Invalid finishing range.");
    }
    file >> ws;
    check(file.eof(), "Unexpected finishing data.");
    return result;
}

/// Apply a reviewed operation in place to an independent output frame, consulting the
/// original luma plane. Only the specified thin strip or lower fold may change. Check the
/// permitted footprint.
void applyFinish(Finish instruction, const Byte *src, Byte *out) {
    if (instruction.thin >= 0) {
        // The original workflow restored any overlapping object detail first.
        // Leave all automatic repairs outside the reviewed strip in place.
        for (int y = 0; y < H; ++y) {
            const int k = y * W + instruction.thin - 8;
            memcpy(out + k, src + k, 17);
        }
        auto s = edge::trial(src, out, W, instruction.thin);
        check(!s.changed || (s.lo >= instruction.thin - 8 && s.hi <= instruction.thin + 8),
              "Thin-line edit outside reviewed strip.");
    }
    if (instruction.fold >= 0) {
        // Column 30 within the 64-pixel patch is the nominal scratch centre.
        const int start = instruction.fold - 30;
        fold::Image source, first, result;
        for (int y = 0; y < H; ++y) {
            memcpy(source[y].data(), src + y * W + start, fold::W);
            memcpy(first[y].data(), out + y * W + start, fold::W);
        }
        fold::restore(source, first, result);
        fold::ease(first, result, instruction.age, instruction.length);
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < fold::W; ++x) {
                if (result[y][x] == first[y][x])
                    continue;
                check(x >= 17 && x <= 45 && y > 440 && result[y][x] < first[y][x],
                      "Unexpected fold refinement.");
                out[y * W + start + x] = result[y][x];
            }
        }
    }
}
