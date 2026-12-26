// Moving reeds and water can change the contrast at a fixed column without
// a scratch. Compare the support here to four nearby positions and require
// independent evidence in several frames of this shot. Read only immutable
// pixels and cut flags so parallel scheduling cannot change the result.
#include "signature.hpp"

/// Return the best local support near x after penalising four surrounding columns. Supply
/// the full luma plane with the margin enforced by motionCheck.
int isolated(const Byte *frame, int x) {
    int best = 0;
    for (int shift : {0, -2, 2, -4, 4}) {
        int probeX = x + shift;
        auto signature = assess(frame, W, probeX);
        if (signature.clean < 36 || signature.tall < 5)
            continue;
        int surround = 0;
        for (int j : {-30, -22, 22, 30})
            surround += assess(frame, W, probeX + j).weight();
        int support = signature.weight() - (7 * surround + 10) / 20;
        best = max(best, support);
    }
    return best;
}

/// Inspect up to five frames either side of i, including i. Stop support at cuts. A pan
/// requires strong isolation because moving texture can resemble flicker.
bool independentColumn(int i, int x, bool pan) {
    int isolatedFrames = 0, moderateFrames = 0;
    for (int delta = 0; delta <= 5; delta++) {
        for (int sign : {-1, 1}) {
            if (delta == 0 && sign > 0)
                continue;
            int j = i + sign * delta;
            if (j < 0 || j >= countIn)
                continue;
            bool cut = false;
            for (int k = min(i, j) + 1; k <= max(i, j); k++)
                cut |= steps[k].cut;
            if (cut)
                continue;
            int supportScore = isolated(video[j].data(), x);
            isolatedFrames += supportScore >= 70;
            moderateFrames += supportScore >= 44;
            if (isolatedFrames >= 3 || (!pan && moderateFrames >= 5))
                return true;
        }
    }
    return false;
}
