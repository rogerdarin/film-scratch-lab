// Pin every motion decision to the original source before any use of
// nearby frames for reconstruction. The detector looks up to seven frames
// on either side. Only this small ring of pixels is held in memory.
/// Read the five-column plan and a matching luma stream on stdin. Write two local vetoes and
/// two variation bits per frame on stdout. A seven-frame halo keeps votes consistent at
/// batch boundaries.
int decide(const string &path) {
    ifstream input(path);
    vector<Step> plan;
    Step proposal;
    while (input >> proposal.x >> proposal.reserved >> proposal.score >> proposal.cut >>
           proposal.secondX) {
        auto ok = [](int x) { return x == -1 || (x >= 64 && x <= W - 64); };
        check(ok(proposal.x) && ok(proposal.secondX) && proposal.reserved == -1 &&
                  (proposal.cut == 0 || proposal.cut == 1),
              "Invalid automatic proposal.");
        // The scanner adds 512 to flag a persistent second track. Compare to 500 because the
        // primary score can be negative. Decode the same way in render and continuity.py.
        proposal.persistentSecond = proposal.score >= 500;
        if (proposal.persistentSecond)
            proposal.score -= 512;
        plan.push_back(proposal);
    }
    const int frameCount = int(plan.size());
    check(input.eof() && frameCount > 0, "Incomplete motion input.");
    constexpr int halo = 7, stride = 48;
    static_assert(stride + 2 * halo <= T, "Decision ring too small");
    const int lumaBytes = W * H;
    for (int k = 0; k < stride + 2 * halo; k++)
        video[k].resize(lumaBytes);
    int first = 0, loaded = 0;
    for (int batchStart = 0; batchStart < frameCount; batchStart += stride) {
        int batchEnd = min(frameCount, batchStart + stride), from = max(0, batchStart - halo),
            until = min(frameCount, batchEnd + halo);
        if (first != from) {
            for (int k = from; k < loaded; k++)
                swap(video[k - first], video[k - from]);
            first = from;
        }
        for (; loaded < until; loaded++)
            check(readFrame(video[loaded - from].data(), lumaBytes), "Short motion input.");
        countIn = until - from;
        for (int i = 0; i < countIn; i++)
            steps[i] = plan[i + from];
        parallelFor(batchStart - from, batchEnd - from, [](int i) {
            auto &current = steps[i];
            auto vote = [&](int x, bool burst, bool weak, bool &vary) {
                if (x < 0)
                    return 0;
                int v = motionCheck(i, x, burst, weak, vary);
                // A later gap fill must never overrule untested vertical motion.
                if ((v == 2 || v == 3 || v == 4) && scrolls(i, x))
                    v = 5;
                return v;
            };
            current.primaryVeto = vote(current.x, false, current.score < 0, current.primaryFlicker);
            current.secondVeto =
                vote(current.secondX, !current.persistentSecond, true, current.secondFlicker);
        });
        for (int i = batchStart - from; i < batchEnd - from; i++) {
            auto &current = steps[i];
            printf("%d %d %d %d\n", current.primaryVeto, current.secondVeto,
                   int(current.primaryFlicker), int(current.secondFlicker));
        }
        if (frameCount > 1000 && ((batchStart / stride) % 10 == 0 || batchEnd == frameCount))
            cerr << "  Motion " << 100LL * batchEnd / frameCount << "%   " << batchEnd << " / "
                 << frameCount << " frames  \r" << flush;
    }
    Byte trailing;
    check(fread(&trailing, 1, 1, stdin) == 0 && feof(stdin), "Unexpected additional motion frame.");
    check(fflush(stdout) == 0, "Cannot save motion decisions.");
    if (frameCount > 1000)
        cerr << "\n";
    return 0;
}

// A render without the final decisions is an error, even for short tests.
/// Read the four-field final decisions for the entire plan. Mask rejected positions in place
/// and keep variation flags. Reject mismatches before any motion donor is used.
void resolvePlan(const string &path, vector<Step> &plan) {
    ifstream flags(path + ".decisions");
    check(bool(flags), "Missing whole-shot decisions.");
    for (auto &item : plan) {
        int primaryFlicker = 0, secondFlicker = 0;
        check(bool(flags >> item.primaryVeto >> item.secondVeto >> primaryFlicker >> secondFlicker),
              "Truncated motion decisions.");
        auto legal = [](int x, int c, int b) {
            return c >= 0 && c <= 8 && (b == 0 || b == 1) && (x >= 0 || (c == 0 && b == 0));
        };
        check(legal(item.x, item.primaryVeto, primaryFlicker) &&
                  legal(item.secondX, item.secondVeto, secondFlicker),
              "Invalid motion decision.");
        if (item.primaryVeto)
            item.x = -1;
        if (item.secondVeto)
            item.secondX = -1;
        item.primaryFlicker = primaryFlicker != 0;
        item.secondFlicker = secondFlicker != 0;
    }
    flags >> ws;
    check(flags.eof(), "Excess motion decisions.");
}

/// Return true if any luma byte in the ±14 band differs. A missing column returns false.
/// This diagnostic does not isolate overlapping effects.
bool touched(const Byte *src, const Byte *dst, int c) {
    if (c < 0)
        return false;
    for (int y = 0; y < H; y++)
        if (memcmp(src + W * y + c - 14, dst + W * y + c - 14, 29))
            return true;
    return false;
}
