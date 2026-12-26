// Narrow-band scratch restoration for this 1488 x 1080 transfer of Durch die Wüste.
// C++17, macOS or Linux. Only decoded planar video passes through this program.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <array>
#include <fstream>
#include <iostream>
#include <algorithm>
#include <numeric>
#include <atomic>
#include <thread>
#include <memory>
#include <stdexcept>
#include <zlib.h>
using namespace std;
using Byte = uint8_t;

/// These constants describe one transfer. The full frames use planar 4:2:0. SW is the width
/// copied for the left detector. rightX is exclusive. See docs/thresholds.md before changing
/// the geometry.
constexpr int W = 1488, H = 1080, F = W * H * 3 / 2, SW = 368;
constexpr int leftX = 116, rightX = 321, Xn = rightX - leftX;

/// Throw runtime_error with the supplied diagnostic when a file, range or frame invariant
/// fails.
void check(bool ok, const char *why) {
    if (!ok)
        throw runtime_error(why);
}

/// Read the requested byte count into addr from stdin. Return false only at a clean frame
/// boundary. A partial frame is an error.
bool readFrame(Byte *addr, size_t bytes) {
    auto bytesRead = fread(addr, 1, bytes, stdin);
    if (bytesRead == 0 && feof(stdin))
        return false;
    check(bytesRead == bytes, "Truncated raw video frame.");
    return true;
}

/// Clamp a dimensionless input to [0, 1] and apply cubic smoothstep. Both ends have zero
/// slope.
float ramp(float z) {
    z = max(0.f, min(1.f, z));
    return z * z * (3 - 2 * z);
}
#include "secondary.hpp"
#include "burst.hpp"

/// One source frame. response is indexed relative to leftX. cut marks the first frame of an
/// inferred new shot.
struct Record {
    array<uint8_t, Xn> response{};
    bool cut = false;
};
// A thin, bright feature has to stand out on both sides and also have
// changing brightness along its length. Vertical walls and railings compete
// poorly under this score. A time window below rejects transient highlights.
/// Measure one contiguous SW × H left strip. Write its per-column response and, when a
/// previous strip is supplied, the cut flag into the initially empty record.
void measure(Record &record, const Byte *strip, const Byte *previousStrip) {
    if (previousStrip) {
        int sumDifference = 0, largeChanges = 0, sampleCount = 0;
        for (int y = 8; y < H; y += 16)
            for (int x = 6; x < SW; x += 13) {
                int d = abs(int(strip[y * SW + x]) - previousStrip[y * SW + x]);
                sumDifference += d;
                largeChanges += (d > 40);
                sampleCount++;
            }
        // Estimate a cut only when both average change and the fraction of large changes are high.
        // The initial scan uses a left-strip sample, so treat this as a heuristic.
        record.cut = sumDifference > sampleCount * 37 && largeChanges > sampleCount * .37;
    }
    array<int, SW> columnResponse{};
    for (int y = 4; y < H; y += 4) {
        auto p = strip + y * SW;
        for (int x = leftX - 19; x < rightX + 19; x++) {
            int brightnessExcess = clamp(p[x] - max(p[x - 16], p[x + 16]) - 16, 0, 56);
            int verticalChange = clamp(abs(p[x] - p[x - 4 * SW]) - 8, 0, 38);
            columnResponse[x] +=
                brightnessExcess * 8 + verticalChange * 12 + brightnessExcess * verticalChange;
        }
    }
    int prefixSum[SW + 1]{};
    for (int x = 1; x <= SW; x++)
        prefixSum[x] = prefixSum[x - 1] + columnResponse[x - 1];
    for (int x = leftX; x < rightX; x++) {
        float peak = (prefixSum[x + 4] - prefixSum[x - 3]) / 7.f;
        float mean = (prefixSum[x + 19] - prefixSum[x - 18]) / 37.f;
        float v = (peak - .70f * mean) / (269.f * 56 * 38);
        record.response[x - leftX] = uint8_t(clamp(int(lround(v * 1000.f)), 0, 255));
    }
}
#include "wide.hpp"

/// Consume full-resolution luma on stdin and emit one five-integer plan row per frame on
/// stdout. Also write review hints to details when requested. A positive expected count must
/// match the decode.
int scan(int expected, const string &details) {
    vector<Picks> pins;
    vector<Hint> hints;
    if (expected > 0)
        pins.reserve(expected);
    vector<Record> records;
    vector<Extra> extra;
    vector<Broad> profiles;
    if (expected > 0) {
        records.reserve(expected);
        extra.reserve(expected);
        profiles.reserve(expected);
    }
    vector<Byte> currentStrip(SW * H), previousStrip(SW * H);
    vector<Byte> picture(W * H);
    while (readFrame(picture.data(), picture.size())) {
        pins.emplace_back();
        hints.emplace_back();
        narrowAcross(pins.back(), picture.data(), hints.back());
        profiles.emplace_back();
        bright(profiles.back(), picture.data());
        for (int y = 0; y < H; y++)
            memcpy(currentStrip.data() + y * SW, picture.data() + y * W, SW);
        Record rec;
        measure(rec, currentStrip.data(), records.empty() ? nullptr : previousStrip.data());
        records.push_back(rec);
        extra.emplace_back();
        ridges(extra.back().soft, currentStrip.data());
        smooth(extra.back().narrow, currentStrip.data());
        currentStrip.swap(previousStrip);
        if (expected > 0 && (records.size() % 500 == 0 || records.size() == size_t(expected)))
            cerr << "  Scan  " << min(100LL, 100LL * (long long)records.size() / expected) << "%   "
                 << records.size() << " / " << expected << " frames  \r" << flush;
    }
    int frameCount = records.size();
    check(frameCount > 0 && (!expected || frameCount == expected),
          "Unexpected decoded picture count.");
    vector<int> seedOffset(frameCount, -1), primaryX(frameCount, -1), intensity(frameCount);
    array<int, Xn> windowScores{};
    auto accumulateFrame = [&](int k, int sign) {
        if (k < 0 || k >= frameCount)
            return;
        for (int a = 0; a < Xn; a++)
            windowScores[a] += sign * clamp(int(records[k].response[a]) - 14, 0, 68);
    };
    for (int k = 0; k < 10; k++)
        accumulateFrame(k, 1);
    for (int i = 0; i < frameCount; i++) {
        accumulateFrame(i + 10, 1);
        accumulateFrame(i - 11, -1);

        int bestScore = 0, best = -1;
        for (int j = 0; j < Xn; j++) {
            int s = 3 * windowScores[j];
            for (int h = 1; h <= 7; h++)
                s += (j >= h ? windowScores[j - h] : 0) + (j + h < Xn ? windowScores[j + h] : 0);
            if (s > bestScore) {
                best = j;
                bestScore = s;
            }
        }
        if (best < 0)
            continue;
        int votes = 0, strong = 0;
        for (int k = max(0, i - 10); k < min(frameCount, i + 11); k++) {
            auto &s = records[k].response;
            int p = *max_element(s.begin() + max(0, best - 7), s.begin() + min(Xn, best + 8));
            votes += (p >= 22);
            strong += (p >= 38);
        }
        int windowLength = min(frameCount, i + 11) - max(0, i - 10);
        // The 21-frame vote combines persistence, a smaller group of strong peaks and total energy.
        // These stage-specific units are defined in docs/thresholds.md.
        if (votes < max(6, windowLength * 4 / 7) || strong < max(3, windowLength / 4) ||
            bestScore < 115 * windowLength)
            continue;
        seedOffset[i] = best;
    }
    for (int i = 0; i < frameCount; i++) {
        int best = seedOffset[i];

        if (best < 0) {
            for (int k = 1; k <= 9 && best < 0; k++)
                for (int j : {i - k, i + k})
                    if (j >= 0 && j < frameCount && seedOffset[j] >= 0) {
                        best = seedOffset[j];
                        break;
                    }
        }
        if (best < 0)
            continue;
        float peak = 0;
        int peakOffset = best;
        for (int j = max(0, best - 10); j <= min(Xn - 1, best + 10); j++) {
            float v = records[i].response[j] / (1.f + .010f * (best - j) * (best - j));
            if (v > peak) {
                peak = v;
                peakOffset = j;
            }
        }
        if (peak < (seedOffset[i] >= 0 ? 9 : 17))
            continue;
        float totalWeight = 0, weightedOffset = 0;
        for (int j = max(0, peakOffset - 4); j <= min(Xn - 1, peakOffset + 4); j++) {
            float v = records[i].response[j];
            v = v * v;
            totalWeight += v;
            weightedOffset += j * v;
        }
        primaryX[i] = leftX + lround(weightedOffset / max(1.f, totalWeight));
        intensity[i] = records[i].response[peakOffset];
    }
    // Require sustained evidence. Do not extend a repair into blank gaps.
    for (int i = 0; i < frameCount;) {
        if (primaryX[i] < 0) {
            i++;
            continue;
        }
        int count = 1, j = i + 1, last = i;
        for (; j < frameCount && j - last <= 5; j++) {
            if (primaryX[j] < 0)
                continue;
            if (abs(primaryX[j] - primaryX[last]) > 16)
                break;
            count++;
            last = j;
        }
        if (count < 8)
            fill(primaryX.begin() + i, primaryX.begin() + last + 1, -1);
        i = last + 1;
    }
    // Bridge momentary fades only between aligned detections in the same shot.
    int previousFrame = -1;
    for (int i = 0; i < frameCount; i++) {
        if (records[i].cut)
            previousFrame = -1;
        if (primaryX[i] < 0)
            continue;
        if (previousFrame >= 0 && i - previousFrame > 1 && i - previousFrame <= 10 &&
            abs(primaryX[i] - primaryX[previousFrame]) <= 10) {
            for (int j = previousFrame + 1; j < i; j++) {
                int v = lroundf(primaryX[previousFrame] + (primaryX[i] - primaryX[previousFrame]) *
                                                              (j - previousFrame) /
                                                              float(i - previousFrame));
                int peak = 0, peakOffset = v;
                for (int q = max(leftX, v - 4); q <= min(rightX - 1, v + 4); q++)
                    if (records[j].response[q - leftX] > peak) {
                        peak = records[j].response[q - leftX];
                        peakOffset = q;
                    }
                primaryX[j] = (peak >= 5 ? (2 * v + peakOffset + 1) / 3 : v);
                intensity[j] = peak;
            }
        }
        previousFrame = i;
    }
    // Require repeated strong peaks and variation within a local time window.
    // A stationary high-contrast object should not be enough to trigger a repair.
    auto rawPositions = primaryX;
    for (int i = 0; i < frameCount; i++) {
        if (rawPositions[i] < 0)
            continue;
        int hits = 0, strong = 0, variation = 0;
        vector<int> near;
        for (int k = max(0, i - 40); k < min(i + 41, frameCount); k++) {
            if (rawPositions[k] < 0 || abs(rawPositions[k] - rawPositions[i]) > 18)
                continue;
            hits++;
            strong += (intensity[k] >= 60);
            if (k > 0 && rawPositions[k - 1] >= 0)
                variation += min(35, abs(intensity[k] - intensity[k - 1]));
            if (abs(k - i) <= 4)
                near.push_back(rawPositions[k]);
        }
        // A static edge may be intense. Also require at least four clipped strength units of
        // variation per supporting hit in the wider window.
        if (hits < 24 || strong < max(4, hits / 10) || variation < hits * 4) {
            primaryX[i] = -1;
            continue;
        }
        if (near.size() >= 4) {
            sort(near.begin(), near.end());
            int median = near[near.size() / 2];
            if (abs(rawPositions[i] - median) >= 8 && intensity[i] < 85)
                primaryX[i] = median;
        }
    }
    // The primary search, local continuation and separate full-width proposals
    // contribute to one timeline. A weak hint alone can only enter the log.
    vector<int> review(frameCount, -1);
    secondary(records, extra, primaryX, intensity);
    auto secondX = findBursts(profiles, primaryX, records);
    extendFaint(records, pins, primaryX, intensity, secondX, review);
    followHairline(records, pins, primaryX, intensity, secondX, review);
    reviewWeak(records, hints, review, primaryX, secondX);
    if (!details.empty()) {
        ofstream audit(details);
        for (int i = 0; i < frameCount; i++) {
            // For reporting only. Pin contrast is capped by vertical extent
            // during collection. Low-contrast hints get half their raw weight.
            int power = 0;
            if (review[i] >= 0) {
                for (auto p : pins[i])
                    if (p.x == review[i])
                        power = max(power, p.v);
                for (auto h : hints[i])
                    if (h.x == review[i])
                        power = max(power, h.v / 2);
            }
            audit << review[i] << ' ' << power << '\n';
        }
        audit.close();
        check(audit.good(), "Cannot store diagnostic scan.");
    }
    // Slot 2 is reserved to retain the original five-column plan format.
    for (int i = 0; i < frameCount; i++)
        printf("%d -1 %d %d %d\n", primaryX[i], intensity[i], int(records[i].cut), secondX[i]);
    check(fflush(stdout) == 0, "Could not write the scan file.");
    return 0;
}
#include "repair.hpp"
// Read back the encoded master with the software decoder. Verify the exact
// contents of the Y, U and V planes of every frame, in presentation order.
/// Compare decoded YUV frames on stdin with the ordered native uint32 CRCs in path. Reject
/// missing, extra and changed frames. This checks transport fidelity only.
int verify(const string &path) {
    ifstream f(path, ios::binary | ios::ate);
    check(bool(f), "Missing verification file.");
    check(f.good() && f.tellg() > 0 && f.tellg() % 4 == 0, "Invalid verification log.");
    int frameCount = int(f.tellg() / 4);
    f.seekg(0);
    vector<Byte> frame(F);
    for (int i = 0; i < frameCount; i++) {
        uint32_t expectedCrc = 0;
        check(bool(f.read((char *)&expectedCrc, sizeof(expectedCrc))), "Missing frame checksum.");
        check(readFrame(frame.data(), F), "Output ended early.");
        check(crc32(0, frame.data(), F) == expectedCrc, "Lossless video verification failed.");
        if ((i + 1) % 500 == 0 || i + 1 == frameCount)
            cerr << "  Check  " << 100LL * (i + 1) / frameCount << "%   " << i + 1 << " / "
                 << frameCount << " frames  \r" << flush;
    }
    Byte trailing;
    check(frameCount > 0 && fread(&trailing, 1, 1, stdin) == 0 && feof(stdin),
          "Output frame count is wrong.");
    cerr << "\n";
    return 0;
}
#ifndef SCRATCH_COLLECT

/// Dispatch scan, decide, render or verify. Stdout carries only the stage payload.
/// Diagnostics use stderr. Return nonzero on invalid arguments or failed checks.
int main(int argc, char **argv) {
    try {
        if (argc == 3 && string(argv[1]) == "verify")
            return verify(argv[2]);
        if (argc < 3)
            throw runtime_error("Missing command arguments.");
        const string mode = argv[1];
        if (mode == "decide" && argc == 3)
            return decide(argv[2]);
        if (mode == "scan" && argc == 4)
            return scan(stoi(argv[2]), argv[3]);
        if (mode == "render" && argc == 4)
            return render(argv[2], argv[3]);
        throw runtime_error("Unrecognised action.");
    } catch (exception &e) {
        cerr << e.what() << endl;
        return 1;
    }
}
#endif
