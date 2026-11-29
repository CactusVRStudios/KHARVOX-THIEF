#pragma once
#include "controller_tracking.hpp"
#include <cstdint>
namespace thief {
struct StrugglePromptSample {uintptr_t handle{};uint32_t generation{};uint64_t tick{};bool active{};};
constexpr bool freshStrugglePrompt(const StrugglePromptSample& s,uintptr_t handle,uint32_t generation,uint64_t now){
 return s.active&&s.handle&&s.handle==handle&&s.generation&&s.generation==generation&&s.tick&&now>=s.tick&&now-s.tick<250;
}
inline const char* strugglePromptText(hands::Profile profile,bool right=false){
 switch(profile){
 case hands::Profile::Touch:case hands::Profile::TouchPlus:case hands::Profile::TouchPro:return right?"Press A (right) to escape struggle":"Press X (left) to escape struggle";
 case hands::Profile::Index:return right?"Press A (right) to escape struggle":"Press A (left) to escape struggle";
 default:return nullptr;
 }
}
void installStrugglePrompt();
bool nativeStrugglePromptActive(uint64_t now);
}
