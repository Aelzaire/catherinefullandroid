#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace rumble {
using Clock = std::chrono::steady_clock;
inline std::atomic<bool> enabled{true};
struct Motors {
    uint16_t low = 0, high = 0;
    bool operator==(const Motors&) const = default;
    explicit operator bool() const { return low || high; }
};
inline uint16_t amplitude(float value) {
    if (!(value > 0)) return 0;
    return value >= 1 ? 65535 : uint16_t(value * 65535 + .5f);
}

// One left/right actuator pair per guest pad. Each actuator carries two bands.
// Keep the strongest contribution to each physical motor, including when only
// one side has been updated. Expire missing stop packets independently.
struct State {
    struct Side { Motors motors; Clock::time_point until; };
    Side pads[2][2]{};
    void submit(uint32_t handle, float low, float high, Clock::time_point now) {
        unsigned player = (handle >> 8) & 255, side = (handle >> 16) & 255;
        if (player == 0x20) player = 0; // handheld
        if (player >= 2 || side >= 2) return;
        pads[player][side] = {{amplitude(low), amplitude(high)}, now + std::chrono::milliseconds(500)};
    }
    Motors sample(unsigned player, Clock::time_point now) const {
        Motors out;
        for (const auto& side : pads[player]) if (now < side.until) {
            out.low = (std::max)(out.low, side.motors.low);
            out.high = (std::max)(out.high, side.motors.high);
        }
        return out;
    }
};
inline State state;
inline std::mutex guard;
inline bool trace() {
    static const bool on = std::getenv("CATHERINE_RUMBLE_TRACE") != nullptr;
    return on;
}
inline void sample(bool focused, Motors (&out)[2]) {
    std::lock_guard lock(guard);
    if (!focused || !enabled.load()) state = {};
    const auto now = Clock::now();
    for (unsigned i = 0; i < 2; ++i) out[i] = state.sample(i, now);
}
inline void receive(const uint32_t* handles, const float* values, unsigned count) {
    std::lock_guard lock(guard);
    if (!count || !enabled.load()) { state = {}; return; }
    const auto now = Clock::now();
    for (unsigned i = 0; i < count; ++i) {
        const float low = values[i*4], high = values[i*4+2];
        state.submit(handles[i], low, high, now);
        if (trace()) std::fprintf(stderr, "rumble: handle=%08x low=%.3f high=%.3f\n", handles[i], low, high);
    }
}
}
