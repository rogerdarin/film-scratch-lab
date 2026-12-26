// In a stationary shot the centre may be covered in every good match.
// Test the dimmer tail against local detail. Never darken an already
// dim estimate, pull it outside the flank range, or override a clear view.
/// Return extra darkening when the same point remains obscured. Use nearly stationary
/// matches and the existing correction to bound the amount. Call only if no trustworthy
/// clear sample exists.
float stationaryTrim(const Local *views,
                     int count,
                     int x,
                     int y,
                     int u,
                     float p,
                     float residual,
                     float left,
                     float right,
                     float texture) {
    if (abs(u) > 7 || p - max(left, right) < 6.f || residual < 2.f ||
        p - residual <= min(left, right) + 1.f)
        return 0;
    float aligned[64];
    int matchCount = 0;
    for (int k = 0; k < count; k++) {
        const auto &t = views[k];
        if (t.cost > 5.6f || t.motionJump > 1.8f || abs(t.x - x) > .8f || abs(t.y - y) > 1.1f)
            continue;
        aligned[matchCount++] = value(t.j, t.x + u, t.y) + t.adjust;
    }
    if (matchCount < 9)
        return 0;
    sort(aligned, aligned + matchCount);
    float low = aligned[matchCount / 5], high = aligned[4 * matchCount / 5];
    float confidence = ramp((high - low - 5.f) / 14.f) * ramp((p - low - 4.f) / 12.f) *
                       ramp((matchCount - 8.f) / 10.f) * ramp((8.f - abs(u)) / 3.f);
    if (confidence < .02f)
        return 0;
    // A damaged low tail may still be very bright. It cannot lift the
    // provisional repair. Guard against intermittent dark scratch rims.
    float target = max(low, min(left, right) - 1.f);
    float amount = max(0.f, p - residual - target);
    return min(amount, residual * 1.4f) * confidence * (.83f - .29f * ramp(texture / 18.f));
}
