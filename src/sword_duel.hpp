#pragma once
#include "native_identity.hpp"

namespace thief {
enum class DuelPhase { Inactive, Guard, Opening, Attacking };
enum class DuelEvent { Other, Opening, Attack, EndOpening, Guard };

// Event symbols broadcast by melee/rafe-fight-{player,rafe}. The chapter
// script uses the same opening, success and failure events for its tutorial.
constexpr DuelEvent swordDuelEvent(uint32_t symbol){
 switch(symbol){
 case 0x6aaa6287: return DuelEvent::Opening;    // rafe-stun-window-began
 case 0xeb1a17d8:                              // player-succeeded-stun-window
 case 0x08893792: return DuelEvent::Attack;     // player-initiated-attack-on-rafe
 case 0x28483d98: return DuelEvent::EndOpening; // stun-window-ended
 case 0x70420009:                              // player-failed-stun-window
 case 0xfab0f85e:                              // rafe-initiated-attack
 case 0x747a4a97:                              // rafe-counter
 case 0xf1b3099e:                              // boss-arm-bar-initiated
 case 0x03caad4d:                              // ground-struggle-begin
 case 0x24c4e14b: return DuelEvent::Guard;     // wall-struggle-begin
 default: return DuelEvent::Other;
 }
}
struct SwordDuelWindow {
 NativeObjectIdentity owner{};
 DuelPhase phase{DuelPhase::Guard};
 void observe(NativeObjectIdentity actor,DuelEvent event){
  if(!actor.valid()||event==DuelEvent::Other)return;
  if(owner!=actor){owner=actor;phase=DuelPhase::Guard;}
  switch(event){
  case DuelEvent::Opening: phase=DuelPhase::Opening;break;
  case DuelEvent::Attack: phase=DuelPhase::Attacking;break;
  case DuelEvent::EndOpening: if(phase==DuelPhase::Opening)phase=DuelPhase::Guard;break;
  case DuelEvent::Guard: phase=DuelPhase::Guard;break;
  default: break;
  }
 }
};
void installSwordDuelEvents();
DuelPhase swordDuelPhase(NativeObjectIdentity actor,bool equipped,bool suspended);
}
