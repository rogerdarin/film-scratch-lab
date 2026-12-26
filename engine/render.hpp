#include "finishing.hpp"
#include "ridgefix.hpp"
#include "consensus.hpp"

/// Run work once for each index in [first, end) and join all workers. Callbacks must write
/// disjoint slots and avoid throwing across thread boundaries.
template <typename Fn> void parallelFor(int first, int end, Fn work) {
    int workerCount = min({8, max(1, int(thread::hardware_concurrency()) - 1), end - first});
    vector<thread> pool;
    atomic<int> next(first);
    for (int i = 0; i < workerCount; i++)
        pool.emplace_back([&] {
            while (true) {
                int k = next.fetch_add(1);
                if (k >= end)
                    break;
                work(k);
            }
        });
    for (auto &t : pool)
        t.join();
}
#include "decide.hpp"

/// Read the frozen plan and display-ordered YUV frames. Stream repaired frames to stdout and
/// write per-frame CRCs and action rows. Verify original chroma before emission. Overrides
/// affect only the output copy.
int render(const string &path, const string &checks) {
    ofstream sums(checks, ios::binary);
    ofstream actions(checks + ".actions");
    check(bool(sums && actions), "Cannot open verification log.");
    ifstream input(path);
    vector<Step> plan;
    Step proposal;
    while (input >> proposal.x >> proposal.reserved >> proposal.score >> proposal.cut >>
           proposal.secondX) {
        check((proposal.secondX == -1 || (proposal.secondX >= 64 && proposal.secondX <= W - 64)) &&
                  (proposal.x == -1 || (proposal.x >= 64 && proposal.x <= W - 64)) &&
                  proposal.reserved == -1 && (proposal.cut == 0 || proposal.cut == 1),
              "Invalid repair plan.");
        proposal.persistentSecond = proposal.score >= 500;
        if (proposal.persistentSecond)
            proposal.score -= 512;
        plan.push_back(proposal);
    }
    int frameCount = plan.size();
    resolvePlan(path, plan);
    // An override changes a single output only. Keep the masks used by
    // neighbouring motion estimates exactly as in the unedited run.
    vector<int> manual(frameCount, -2);
    vector<Finish> polish = readFinish(path, frameCount);
    vector<Byte> forced;
    ifstream rules(path + ".overrides");
    if (rules) {
        for (auto &x : manual)
            check(bool(rules >> x) && (x == -2 || x == -1 || (x >= 64 && x <= W - 64)),
                  "Invalid override.");
        int extra;
        check(!(rules >> extra) && rules.eof(), "Extra override entries.");
    }

    check(frameCount > 0 && input.eof(), "Unreadable plan.");
    for (int i = 0; i < T; i++)
        video[i].resize(F);
    int firstPending = 0;
    vector<Byte> outputFrame(F);
    int loadedUntil = 0, windowStart = 0;
    for (int batchStart = 0; batchStart < frameCount; batchStart += batch) {
        int batchEnd = min(frameCount, batchStart + batch);
        int start = max(0, batchStart - context), end = min(frameCount, batchEnd + context);
        if (start > windowStart) {
            for (int q = start; q < loadedUntil; q++) {
                swap(links[q - windowStart], links[q - start]);
                swap(video[q - windowStart], video[q - start]);
                swap(corrected[q - windowStart], corrected[q - start]);
            }
            windowStart = start;
        }
        countIn = end - start;
        for (int i = 0; i < countIn; i++)
            steps[i] = plan[i + windowStart];
        for (; loadedUntil < end; loadedUntil++) {
            int i = loadedUntil - start;
            check(readFrame(video[i].data(), F), "Source ended earlier than expected.");
        }
        int begin = batchStart - windowStart, stop = batchEnd - windowStart;
        // The same final decisions drive all donor masks and output frames.
        // The detail pass can read three later provisional frames. Compute them once, then reuse
        // them when the batch window slides.
        int lookaheadEnd = min(frameCount, batchEnd + 3);
        parallelFor(firstPending - windowStart, lookaheadEnd - windowStart, [](int i) {
            if (steps[i].x < 0 && steps[i].secondX < 0)
                return;
            corrected[i] = video[i];
            if (steps[i].x >= 0)
                recover(i, false);
            if (steps[i].secondX >= 0)
                recover(i, true);
        });
        firstPending = lookaheadEnd;
        for (int i = begin; i < stop; i++) {
            auto outputPixels = video[i].data();

            int additionalEdits = 0;
            bool changed = false;
            if (steps[i].x >= 0 || steps[i].secondX >= 0) {
                outputFrame = corrected[i];
                outputPixels = outputFrame.data();
                if (steps[i].x >= 0)
                    additionalEdits += repeatIfFlicker(i, steps[i].x, false, outputPixels);
                if (steps[i].secondX >= 0)
                    additionalEdits += repeatIfFlicker(i, steps[i].secondX, true, outputPixels);
                if (steps[i].x >= 0 && steps[i].primaryFlicker)
                    additionalEdits +=
                        strongPass<W>(video[i].data(), outputPixels, steps[i].x, false);
                if (steps[i].secondX >= 0 && steps[i].persistentSecond && steps[i].secondFlicker)
                    additionalEdits +=
                        strongPass<W>(video[i].data(), outputPixels, steps[i].secondX, true);
                if (steps[i].x >= 0 && steps[i].score == -3 && steps[i].primaryFlicker)
                    additionalEdits += hairlinePass<W>(video[i].data(), outputPixels, steps[i].x);
                if (steps[i].secondX >= 0 && steps[i].persistentSecond && steps[i].secondFlicker)
                    additionalEdits +=
                        hairlinePass<W>(video[i].data(), outputPixels, steps[i].secondX);
                additionalEdits += confirmDetail(i, outputPixels);
                changed = memcmp(outputPixels, video[i].data(), W * H) != 0;
            }
            int chosen = manual[windowStart + i];
            bool custom = chosen != -2;
            Step report = steps[i];
            if (custom) {
                report = Step{};
                report.x = chosen;
                report.cut = steps[i].cut;
                // −91 records a skip. −90 requests a fixed centre in recover. Neither changes the frozen
                // donor plan for other frames.
                report.score = chosen < 0 ? -91 : -90;
                outputPixels = video[i].data();
                changed = false;
                additionalEdits = 0;
                if (chosen >= 0) {
                    auto saved = steps[i];
                    steps[i] = report;
                    forced.swap(corrected[i]);
                    corrected[i] = video[i];
                    recover(i, false);
                    forced.swap(corrected[i]);
                    steps[i] = saved;
                    outputPixels = forced.data();
                    changed = memcmp(outputPixels, video[i].data(), W * H) != 0;
                }
            }
            // Reviewed finishing operations only alter this output picture.
            // Neither operation changes the frames used for motion matching.
            auto final = polish[windowStart + i];
            if (final.thin >= 0 || final.fold >= 0) {
                if (outputPixels != outputFrame.data())
                    outputFrame.assign(outputPixels, outputPixels + F);
                outputPixels = outputFrame.data();
                applyFinish(final, video[i].data(), outputPixels);
                changed = memcmp(outputPixels, video[i].data(), W * H) != 0;
            }
            if (memcmp(outputPixels + W * H, video[i].data() + W * H, F - W * H))
                throw runtime_error("A repair modified chroma.");
            actions << report.x << " " << report.reserved << " " << report.score << " "
                    << report.cut << " " << report.secondX << " " << report.primaryVeto << " "
                    << report.secondVeto << " "
                    << int(touched(video[i].data(), outputPixels, report.x)) << " "
                    << int(touched(video[i].data(), outputPixels, report.secondX)) << " "
                    << additionalEdits << " " << int(changed) << "\n";
            uint32_t checkvalue = crc32(0, outputPixels, F);
            sums.write((const char *)&checkvalue, sizeof(checkvalue));
            check(fwrite(outputPixels, 1, F, stdout) == F, "Could not write video.");
        }
        if ((batchStart / 24) % 20 == 0 || batchEnd == frameCount)
            cerr << "  Rendering " << 100LL * batchEnd / frameCount << "%  ·  " << batchEnd << " / "
                 << frameCount << " frames\r" << flush;
    }
    Byte trailing;
    check(fread(&trailing, 1, 1, stdin) == 0 && feof(stdin),
          "Extra source frames. Run a fresh scan.");
    sums.close();
    actions.close();
    check(actions.good(), "Cannot record the repair decisions.");
    check(sums.good(), "Could not record frame checksums.");
    check(fflush(stdout) == 0, "Video write failed.");
    cerr << "\n";
    return 0;
}
