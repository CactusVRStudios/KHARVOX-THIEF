#pragma once
#include "gameplay_observer.hpp"
#include "scene_state.hpp"
#include <cstring>

namespace thief {
// These are native locomotion profiles, not attached traversal states. Stealth
// was captured as Move / PlayerMoveModeStealth at 28e2a10 on young Nathan.
// Retain its native gameplay/collision profile; use the ordinary ground adapter.
inline uintptr_t groundMoveModeRva(uintptr_t player){
 uintptr_t mode{},vt{};
 if(!readField(player+gameRva(0x3c50,0x3eb0),mode)||!readField(mode,vt))return 0;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 return vt>=base?vt-base:0;
}
inline bool freeGroundMoveMode(uintptr_t rva){
 if(lostLegacy())return rva==0x2a2f680||rva==0x2a2f700||rva==0x2a2f6c0||rva==0x2a2f3f8||rva==0x2a2f370;
 return rva==0x28e2800||rva==0x28e2880||rva==0x28e2840||rva==0x28e2a98||rva==0x28e2a10;
}
inline bool stealthGroundMove(const NativePlayerSample& p){
 return (!strcmp(p.state,".?AVMove@Player@@")||!strcmp(p.state,".?AVGunMove@Player@@"))&&
  groundMoveModeRva(p.player)==gameRva(0x28e2a10,0x2a2f370);
}
}
