#pragma once
#include "gameplay_observer.hpp"
#include "portrait_inspection.hpp"
#include <string_view>
#include <array>
#include <windows.h>

namespace thief {
// Empty-hand evidence is independent of cosmetic finger eligibility. Script
// handoffs can retain LT while native animation owns the entire upper body.
bool u4KeycardInteraction(const NativePlayerSample&);
bool u4PortraitInteraction(const NativePlayerSample&);
bool unarmedControllerHands(const NativePlayerSample&);
enum class NativeHandMode { None, Reach, Ladder };
NativeHandMode nativeHandMode(const NativePlayerSample&);
inline bool nativeHandAction(const NativePlayerSample& p){return nativeHandMode(p)!=NativeHandMode::None;}
// The child holds a parent node, not a generation-tagged handle at +0x80.
// Both objects have their own canonical node. Recheck the link after reading the name.
template<class Read> bool legacyLadderTrack(uintptr_t base,uintptr_t track,Read read){
 constexpr char sequence[]="ss-sri-apartment-window-jump-1";
 std::array<char,sizeof(sequence)> name{};
 uintptr_t type{},node{},parent{},self{},current{};uint32_t generation{},after{};
 return track&&read(track,type)&&type==base+0x2b8b8e8&&read(track+0x80,node)&&node&&
  read(node+8,parent)&&parent&&read(parent,type)&&type==base+0x2b926b0&&
  read(parent+0xa8,self)&&self==node&&read(parent+0xbc,generation)&&generation&&
  read(parent+8,name)&&std::string_view(name.data(),name.size())==std::string_view(sequence,sizeof(sequence))&&
  read(parent+0xbc,after)&&after==generation&&read(node+8,current)&&current==parent&&read(track+0x80,current)&&current==node;
}
// Animation ownership is separate from native LT targeting.
inline bool nativeHandOwnsPose(const NativePlayerSample& p,NativeHandMode mode){
 if(mode==NativeHandMode::None)return false;
 return !(p.rootValid&&std::string_view(p.state)==".?AVGunMove@Player@@"&&
  portraitInspectionFresh(portraitInspectionTick.load(std::memory_order_relaxed),GetTickCount64()));
}
inline bool nativeHandOwnsPose(const NativePlayerSample& p){return nativeHandOwnsPose(p,nativeHandMode(p));}
}
