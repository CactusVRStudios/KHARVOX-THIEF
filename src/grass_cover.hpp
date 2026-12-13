#pragma once
#include "native_identity.hpp"
#include <array>
#include <cmath>
#include <mutex>

namespace thief::grass {
// Short-lived, player-specific evidence. Never carry contact through a state,
// checkpoint, tracking or controller change, even if the actor address recurs.
struct Contact {
 NativeInputIdentity owner{};
 uintptr_t actor{};
 uint64_t poseTime{},queryTime{},insideTime{};
 bool crouched{};
 std::array<float,3> root{},insideRoot{};
 bool current(uint64_t now) const {return poseTime&&now>=poseTime&&now-poseTime<=100;}
 void sample(NativeInputIdentity id,uintptr_t player,uint64_t now,bool low,const float* xyz){
  if(!id.actor.valid()||!player||!std::isfinite(xyz[0])||!std::isfinite(xyz[1])||!std::isfinite(xyz[2])){
   *this={};return;
  }
  if(id!=owner||player!=actor||!current(now)||!low||low!=crouched)*this={};
  owner=id;actor=player;poseTime=now;crouched=low;root={xyz[0],xyz[1],xyz[2]};
  if(insideTime&&std::hypot(root[0]-insideRoot[0],root[1]-insideRoot[1],root[2]-insideRoot[2])>.025f)
   insideTime=0;
 }
 void observe(uintptr_t player,bool inside,uint64_t now){
  if(!crouched||player!=actor||!current(now))return;
  queryTime=now;
  if(inside){insideTime=now;insideRoot=root;}
 }
 bool covered(NativeObjectIdentity id,uint64_t now)const{
  return id.valid()&&owner.actor==id&&crouched&&current(now)&&
    queryTime&&now>=queryTime&&now-queryTime<=100&&insideTime&&now>=insideTime&&now-insideTime<=200;
 }
};
inline std::mutex guard;
inline Contact contact;
inline Contact snapshot(){std::lock_guard lock(guard);return contact;}
inline void update(NativeInputIdentity id,uintptr_t player,uint64_t now,bool low,const float* xyz){
 std::lock_guard lock(guard);contact.sample(id,player,now,low,xyz);
}
void install();
}
