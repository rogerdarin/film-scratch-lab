// Check that the proposed light peak is concentrated along one narrow
// column and present at more than one height in the raw source.
struct LineInfo {
    int bands = 0, rows = 0, span = 0, strong = 0, clean = 0, tall = 0;

    /// Return a support score in votes. Bound the bonus from high contrast by the count of clean
    /// samples and reward vertical coverage.
    int weight() const {
        return clean + min(strong, clean / 2) + 2 * tall;
    }
};

/// Summarise one column over 18 bands of 60 rows. Supply a plane of H rows, width bytes per
/// row and at least 15 readable pixels on either side of x.
LineInfo assess(const Byte *frame, int width, int x) {
    LineInfo signature;
    int low = H, high = -1;
    for (int k = 0; k < 18; k++) {
        int count = 0, clean = 0;
        for (int y = k * 60 + 1; y < (k + 1) * 60; y += 3) {
            auto p = frame + y * width + x;
            int leftLevel = (p[-13] + p[-10] + 1) / 2, rightLevel = (p[10] + p[13] + 1) / 2;
            int corePeak = *max_element(p - 3, p + 4);
            int contrast = corePeak - max(leftLevel, rightLevel);
            int texture = abs(p[-10] - p[-15]) + abs(p[10] - p[15]);
            if (contrast >= max(5, 3 + texture / 3) &&
                contrast * 3 + 9 >= abs(leftLevel - rightLevel)) {
                count++;
                if (texture <= 19 && abs(leftLevel - rightLevel) <= 26)
                    clean++;
                signature.strong += (contrast >= 20);
            }
        }
        if (count >= 4) {
            signature.bands++;
            high = k;
            low = min(low, k);
        }
        signature.rows += count;
        signature.clean += clean;
        signature.tall += clean >= 3;
    }
    signature.span = max(0, high - low + 1);
    return signature;
}
