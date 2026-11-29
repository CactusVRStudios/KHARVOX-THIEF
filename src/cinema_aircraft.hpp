#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>

namespace thief {
// The seaplane is split into an animated vehicle and a background package
// containing the rigid cabin. Either can be the only mesh submitted at a LOD.
inline bool cinemaSeaplaneMesh(const char* name) {
    if (!name) return false;
    constexpr char collection[] = "pmCollection0.";
    if (std::strncmp(name, collection, sizeof(collection) - 1) == 0)
        name += sizeof(collection) - 1;
    constexpr char background[] =
        "art/objects/vehicles/sea-plane/geometry/seaplane-u4-fma-background.ma|seaplane_geo_bg|";
    if (*name == 'a') return std::strncmp(name, background, sizeof(background) - 1) == 0;
    constexpr char vehicle[] = "seaplane-u4";
    if (std::strncmp(name, vehicle, sizeof(vehicle) - 1) != 0) return false;
    const char* suffix = name + sizeof(vehicle) - 1;
    return !*suffix || std::strcmp(suffix, "-fma") == 0 ||
           std::strcmp(suffix, "-lod1") == 0 || std::strcmp(suffix, "-lod2") == 0;
}

// Native eye recording joins its mesh workers before returning. Watch just
// its FrameParams and stop looking up names as soon as one worker matches.
class CinemaAircraftDraw {
    static constexpr uintptr_t found = 1;
    std::atomic<uintptr_t> state{};
public:
    void begin(uintptr_t params) { state.store(params, std::memory_order_release); }
    template<class Name> void observe(uintptr_t params, Name name) {
        if (params <= found || state.load(std::memory_order_acquire) != params) return;
        if (cinemaSeaplaneMesh(name()))
            state.compare_exchange_strong(params, found, std::memory_order_relaxed);
    }
    bool finish() { return state.exchange(0, std::memory_order_acq_rel) == found; }
};
}
