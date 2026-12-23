#pragma once

namespace proto {

enum Lane : int {
    kLanePiano = 0,
    kLaneMallet = 1,
    kLaneMembrane = 2,
    kLanePluck = 3,
    kLaneCount = 4,
};

// Per-lane mix controls. Defaults are neutral: every lane is audible at unity
// trim and full reverb send, so the default engine sum is unchanged. Presets
// use trimGain to make one lane lead and reverbSend for per-lane space.
struct LaneOptions {
    bool enabled = true;
    float trimGain = 1.0f;   // 0..2 linear gain on the lane's dry and send taps
    float reverbSend = 1.0f; // 0..2 linear send multiplier on the trimmed lane
};

} // namespace proto
