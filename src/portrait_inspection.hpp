#pragma once
#include "common/pose.hpp"
#include <algorithm>
#include <cmath>
#include <bit>
#include <atomic>
#include <cstdint>

namespace thief {
// Founders' portrait puzzle volume from R139, in U4 world coordinates.
inline bool portraitZoomAllowed(bool thievesEnd,bool rootValid,const float (&root)[3]){
 if(!thievesEnd||!rootValid)return false;
 const float dx=root[0]-600.1444f,dz=root[2]+716.7717f;
 return dx*dx+dz*dz<25.f*25.f&&std::abs(root[1]-166.6027f)<4.f;
}
// U4's empty-handed GunMove is also entered by ordinary native LT/aim.
// Only forward that analog action before a verified interaction. The
// ballroom needs LT to steal the card, independently of portrait zoom.
template<class AuctionOutfit> inline bool keycardInteractionArea(bool rootValid,const float (&root)[3],AuctionOutfit auctionOutfit){
 if(!rootValid)return false;
 const float dx=root[0]+17.2383f,dz=root[2]+18.3051f;
 const float distanceSquared=dx*dx+dz*dz;
 return std::abs(root[1]-4.0047f)<=2.f&&(distanceSquared<=25.f||(distanceSquared<=40.f*40.f&&auctionOutfit()));
}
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
