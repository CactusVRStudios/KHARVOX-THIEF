#pragma once
#include <safetyhook.hpp>
#include <cstdint>
#include <cstddef>

namespace thief {
struct HudDisplayGate {
 uintptr_t before,branch;const char* bytes;size_t length;const char* name;bool cinemaOnly{};
 bool enabled(bool cinema)const{return cinema||!cinemaOnly;}
};
inline constexpr HudDisplayGate hudDisplayGates[]{
 {0x12b004f,0x12b0056,"\x80\xb8\x28\x3b\x00\x00\x00\x0f\x84\x6a\x08\x00\x00",13,"reticle"},
 {0x12b1a4b,0x12b1a52,"\x80\xbb\x28\x3b\x00\x00\x00\x0f\x84\x39\x0a\x00\x00",13,"blindfire-reticle"},
 {0x12c3629,0x12c3630,"\x80\xb8\x28\x3b\x00\x00\x00\x0f\x84\xb3\x0a\x00\x00",13,"hit-marker"},
 // hud-draw-marked-npc: retain argument cleanup/nil return, skip HUD slot refresh.
 {0x351396,0x35139d,"\x80\xb8\x28\x3b\x00\x00\x00\x0f\x84\xfb\x00\x00\x00",13,"marked-npc",true}
};
inline constexpr HudDisplayGate legacyHudDisplayGates[]{
 {0x135a67f,0x135a686,"\x80\xb8\x48\x3b\x00\x00\x00\x0f\x84\x6a\x08\x00\x00",13,"reticle"},
 {0x135c07b,0x135c082,"\x80\xbb\x48\x3b\x00\x00\x00\x0f\x84\x39\x0a\x00\x00",13,"blindfire-reticle"},
 {0x136f1e9,0x136f1f0,"\x80\xb8\x48\x3b\x00\x00\x00\x0f\x84\x27\x0a\x00\x00",13,"hit-marker"},
 {0x375276,0x37527d,"\x80\xb8\x48\x3b\x00\x00\x00\x0f\x84\xfb\x00\x00\x00",13,"marked-npc",true}
};
inline void suppressAimHud(safetyhook::Context& c){
 // Set ZF for the native HUD-only early exit. No other CPU state is changed.
 // Deliberately independent of laser freshness/readiness. Separate sniper,
 // throw/puzzle widgets and general HUD do not use these display gates.
 c.rflags|=uintptr_t(1)<<6;
}
}
