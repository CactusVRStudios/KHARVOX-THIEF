#pragma once
#include "gameplay_observer.hpp"
#include "scene_state.hpp"
namespace thief {
// Native ProcessWeapon type captured from the user's bolt-action rifle.
// Never infer bolt cycling from scope support: other scoped guns are automatic.
inline constexpr uint32_t manualBoltRifleType=0x33e29a1b;
inline constexpr bool usesManualBolt(uint32_t type,bool legacy){return type==manualBoltRifleType||(legacy&&type==0x10ea501e);}
inline bool manualBoltRifle(uintptr_t weapon){uint32_t type{};return weapon&&readField(weapon+gameRva(0x820,0x860),type)&&usesManualBolt(type,lostLegacy());}
}
