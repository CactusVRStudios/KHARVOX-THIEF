#pragma once
#include "common/pose.hpp"
#include <algorithm>
#include <cmath>
#include <bit>
#include <atomic>
#include <cstdint>

namespace thief {
inline std::atomic<uint64_t> portraitDepthSample{};
inline float portraitDepth(uint64_t now){
 const uint64_t value=portraitDepthSample.load(std::memory_order_relaxed);
 if(uint32_t(now)-uint32_t(value>>32)>100)return 0;
 return std::bit_cast<float>(uint32_t(value));
}
inline std::atomic<uint64_t> portraitInspectionTick{};
inline bool portraitInspectionFresh(uint64_t tick,uint64_t now){
 return tick&&now>=tick&&now-tick<=100;
}
inline bool portraitPoseMatches(uintptr_t expected,uintptr_t actual,uint64_t sampled,uint64_t inspecting,uint64_t now){
 return expected&&expected==actual&&portraitInspectionFresh(sampled,now)&&portraitInspectionFresh(inspecting,now);
}

}
