#pragma once
#include "controller_tracking.hpp"
#include "input/velocity_punch.hpp"
#include "native_identity.hpp"
namespace thief {
// All recognition uses physical tracking-space m/s. Artificial locomotion,
// world scale and stick turns must never be added to the measured velocity.
class CombatSwing {
 std::array<hands::VelocityPunchDetector,2> hand{};
 NativeInputIdentity owner;uint64_t session{},epoch{},stamp{},tick{},until{},lastStrike{};
public:
 struct Result {bool down{};unsigned fired{};};
 Result update(const hands::Snapshot& s,NativeInputIdentity identity,bool eligible,uint64_t now,bool firePriority=false){
  const bool fresh=s.focused&&s.tick&&now>=s.tick&&now-s.tick<=100;
  if(identity!=owner||session!=s.session||epoch!=s.bindingsEpoch||now<lastStrike){
   hand={};stamp=tick=until=lastStrike=0;owner=identity;session=s.session;epoch=s.bindingsEpoch;
  }
  // Firing cancels recognition AND a pending pulse. Do not buffer a swing
  // through a shot: a new slow sample is required after releasing the trigger.
  if(!fresh||!eligible||firePriority){for(auto& detector:hand)detector.armed=false;stamp=tick=until=0;return {};}
  Result result;result.down=now<until;
  if(s.sequence==stamp)return result;
  const bool continuous=tick&&s.tick>=tick&&s.tick-tick<=100;
  stamp=s.sequence;tick=s.tick;
  for(unsigned h=0;h<2;++h){const auto& v=s.hands[h];
   const bool fired=hand[h].update({v.velocity.x,v.velocity.y,v.velocity.z},{},s.tick,continuous&&v.tracked&&v.velocityValid);
   if(fired&&(!lastStrike||now-lastStrike>=350)){result.fired|=1u<<h;lastStrike=now;until=now+90;}
  }
  result.down=now<until;return result;
 }
};
// Release clicks prevent a two-stick recenter chord from throwing a grenade
// or opening the journal. Native grenade press/release still owns the throw.
enum class GameplayClickContext { OnFoot, Vehicle, Swimming };
class GameplayClicks {
 bool old[2]{},ready[2]{},blocked{};uint64_t journalUntil{},grenadeUntil{};
 GameplayClickContext context{};bool initialized{};
public:
 struct Result {bool journal{},grenade{},nativeLeft{};};
 Result update(bool eligible,bool leftReady,bool rightReady,bool left,bool right,GameplayClickContext next,uint64_t now){
  if(!eligible){*this={};return {};}
  // Do not convert a held underwater action into a journal pulse on exit,
  // or carry a journal/grenade pulse across a vehicle/swim handoff.
  if(!initialized||context!=next){*this={};context=next;initialized=true;}
  const bool vehicle=context==GameplayClickContext::Vehicle;
  const bool swim=context==GameplayClickContext::Swimming;
  if(!leftReady){ready[0]=old[0]=false;journalUntil=0;}
  if(!rightReady){ready[1]=old[1]=false;grenadeUntil=0;}
  if(left&&right){blocked=true;journalUntil=grenadeUntil=0;}
  if(!blocked){
   if(!vehicle&&!swim&&leftReady&&ready[0]&&old[0]&&!left)journalUntil=now+90;
   if(!vehicle&&rightReady&&ready[1]&&old[1]&&!right)grenadeUntil=now+90;
  }
  const bool suppress=blocked;
  if(!left&&!right)blocked=false;
  old[0]=left;old[1]=right;
  if(leftReady&&!left)ready[0]=true;if(rightReady&&!right)ready[1]=true;
  // The native swim L3 action needs real press/hold/release, not a delayed
  // journal pulse. Its contextual meaning and success stay with the game.
  return {suppress?false:(vehicle?leftReady&&ready[0]&&left:now<journalUntil),
   !suppress&&now<grenadeUntil,!suppress&&swim&&leftReady&&ready[0]&&left};
 }
};
}
