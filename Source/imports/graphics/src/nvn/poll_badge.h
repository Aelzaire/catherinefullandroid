#pragma once
#include <atomic>

namespace poll_badge {
// Only the game thread publishes a result at the authored reveal point.
// The renderer reads it when routing the Offline quad in the Q&A atlas.
inline std::atomic<int> low_sample_language{-1};
inline constexpr int low_sample = -2;
inline constexpr int width = 1320, height = 472;
inline constexpr const char* files[] = {
    "en.rgba","fr.rgba","de.rgba","it.rgba","es.rgba",
    "ja.rgba","zh-TW.rgba","ko.rgba","ru.rgba"
};
}
