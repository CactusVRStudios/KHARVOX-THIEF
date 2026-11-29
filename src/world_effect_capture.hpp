#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <string_view>

namespace thief {
enum class WorldParticle { Other, Smoke, Blast, WaterImpact };

// Authored effect names, before the technique/GUID/shader suffix.
// TLL has multiple native batch hashes for the same particle artwork.
constexpr WorldParticle worldParticle(std::string_view label){
 const auto path=label.substr(0,label.find(':'));
 if(path=="general/particles/big4/levels/scotland/explosion-dynamite"||
    path=="general/particles/big4/squibs-category/explosion-fireball-flipbook"||
    path=="general/particles/big4/squibs-category/explosion-puffy-flipbook"||
    path=="general/particles/big4/squibs-category/explosion-mortar-flipbook"||
    path=="general/particles/big4/squibs-category/explosion-sandy-flipbook"||
    path=="general/particles/big4/squibs-category/explosion-spike-flipbook"||
    path=="general/particles/big4/squibs-category/explosion-spikey-flipbook")return WorldParticle::Blast;
 if(path=="general/particles/big4/tracers-category/smoke-tracer"||
    path=="general/particles/big4/smoke-category/smoke-grenadelauncherswirl-noscattering"||
    path=="general/particles/big4/smoke-category/smoke-grenadelauncherswirl"||
    path=="general/particles/big4/smoke-category/smoke-swirl-long-noscattering"||
    path=="general/particles/big4/smoke-category/smoke-burst-scattering"||
    path=="general/particles/big4/smoke-category/pyroflow"||
    path=="general/particles/big4/smoke-category/smoke-swirl-long-scattering-flipbook")return WorldParticle::Smoke;
 if(path=="general/particles/big4/water-category/splash-threshold-squib"||
    path=="general/particles/big4/water-category/water-squib-foam-proj")return WorldParticle::WaterImpact;
 return WorldParticle::Other;
}

// Real eye pairs can wait in the presentation queue. Keep the native frame
// identity for both eyes so neither an adjacent nor a generated frame qualifies.
class WorldEffectFrames {
 std::array<std::array<std::atomic<uint64_t>,16>,2> frames{};
public:
 void observe(uint64_t frame,unsigned eye){
  if(frame&&eye<2)frames[eye][frame%16].store(frame,std::memory_order_release);
 }
 bool paired(uint64_t frame) const {
  return frame&&frames[0][frame%16].load(std::memory_order_acquire)==frame&&
                frames[1][frame%16].load(std::memory_order_acquire)==frame;
 }
};
inline WorldEffectFrames blastDrawFrames,waterImpactDrawFrames;
}
