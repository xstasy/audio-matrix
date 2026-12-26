#pragma once
#include <atomic>

// Private to the controller process and its filter-chain plugin. Each instance
// owns one entry until PipeWire has destroyed the filter. No desktop stream
// volume or WirePlumber history key is modified.
struct StreamControl {
    static constexpr int Capacity = 128;
    std::atomic<bool> normalized{}, muted{}, limited{};
    std::atomic<float> target{}, trim{}, correction{};
    std::atomic<unsigned> instances{};
};
