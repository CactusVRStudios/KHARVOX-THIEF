#pragma once
#include "scene_state.hpp"
#include "common/pose.hpp"

namespace thief {
// Active state, not the many allocated cover states. Shared by camera/input
// and the scoped root-motion filter; does not change native cover selection.
struct CoverStateSample {
 uintptr_t controller{},state{},vtable{};uint32_t id{},side{};
 bool settled{},moving{},low{};
};
// One deliberate action spans native lean preparation. It is not a repeated
// button press and cannot outlive tracking, its corner, or a short deadline.
struct CoverCornerRequest {
 bool pending{},armed{};uint64_t until{};
 bool update(bool enabled,bool eligible,bool button,float x,float y,uint64_t now){
  if(!enabled||!std::isfinite(x)||!std::isfinite(y)){*this={};return false;}
  if(!eligible){pending=false;until=0;armed=!button;return false;}
  if(!button)armed=true;
  if(pending&&(now>=until||y<-.3f||(std::abs(x)>.85f&&std::abs(x)>std::abs(y)))){
   pending=false;until=0;if(button)armed=false;return false;
  }
  if(pending&&button)armed=false;
  if(!pending&&armed&&button&&y>.35f&&std::abs(x)<y*.75f){
   pending=true;armed=false;until=now+1200;return true;
  }
  return false;
 }
};
inline bool offeredCoverCorner(const NativePlayerSample& p,const CoverStateSample& cover){
 unsigned mode{};if(!readField(p.player+gameRva(0x3088,0x32e8),mode))return false;
 const auto rva=cover.vtable-reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 return rva==gameRva(0x28c7470,0x2a15de8)||(mode==3&&cover.settled);
}
// RTTI-verified in the live cover controller (2026-11-07). Idle/move pairs
// share a posture: starting/stopping lateral travel must not recapture bob.
// Entry, exit, corner and vault animations remain transitional (group 0).
constexpr unsigned coverViewPosture(uintptr_t vtableRva){
 switch(vtableRva){
 case 0x28c8020:case 0x2a14770:case 0x28c7e78:case 0x2a14d00:return 1; // Base / Move
 case 0x28c96c0:case 0x2a164b8:return 2; // AimBack
 case 0x28c9a18:case 0x2a16668:case 0x28c7cd0:case 0x2a16818:return 3; // AimOver / MoveAimOver
 case 0x28c9870:case 0x2a16d10:case 0x28c7980:case 0x2a16b68:return 4; // AimSide / MoveAimSide
 case 0x28c77d8:case 0x2a169c0:return 5; // BlindFire
 case 0x28c7470:case 0x2a15de8:return 6; // PeekAround
 default:return 0;
 }
}
inline bool readCoverState(const NativePlayerSample& p,CoverStateSample& out){
 if(!p.player||p.body!=BodyContext::Cover)return false;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 uintptr_t owner{},vt{},stateController{},stateOwner{};
 if(!readField(p.player+gameRva(0x1b58,0x1db8),out.controller)||!readField(out.controller,vt)||vt!=base+gameRva(0x28c9eb8,0x2a18550)||
    !readField(out.controller+0x108,owner)||owner!=p.player||
    !readField(out.controller+0x598,out.state)||!out.state||!readField(out.state,out.vtable)||
    !readField(out.state+8,stateController)||stateController!=out.controller||
    !readField(out.state+0x10,stateOwner)||stateOwner!=p.player||
    !readField(out.state+0x18,out.id)||!readField(out.state+0x1c,out.side)||out.side<1||out.side>6)return false;
 // Executable CRC strings: CoverHighMoveLeft = 9a8857fd (side 1),
 // CoverLowMoveLeft = 9d89a0d8 (side 4), CoverLowLeft = b0c8d85d.
 out.moving=out.vtable==base+gameRva(0x28c7e78,0x2a14d00);
 out.settled=out.moving||out.vtable==base+gameRva(0x28c8020,0x2a14770);
 out.low=out.side>=4;
 return true;
}
inline bool coverLocatorRotation(uintptr_t locator,circlevr::Quat& rotation){
 // Same parent-handle + cached-parent fallback as Locator::GetWorldRotation.
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 uint32_t index{},generation{},check{};uintptr_t parentNode{};
 circlevr::Quat parent{},local{};
 if(!readField(locator+8,index)||!readField(locator+12,generation)||
    !readField(locator+0x20,parent)||!readField(locator+0x40,local))return false;
 if(index<0x100000&&readField(base+gameRva(0x36d4080,0x386fd00)+uintptr_t(index)*8,parentNode)&&parentNode&&
    readField(parentNode+0x50,check)&&check==generation&&!readField(parentNode+0x10,parent))return false;
 auto unit=[](circlevr::Quat q){const auto n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;return std::isfinite(n)&&n>.99f&&n<1.01f;};
 if(!unit(parent)||!unit(local))return false;
 rotation=circlevr::normalize(parent*local);return true;
}
inline bool coverTangent(const CoverStateSample& cover,circlevr::Vec3& tangent){
 // CoverController+5c0 is the cover locator consumed by UpdateApDelta.
 circlevr::Quat rotation;
 if(!coverLocatorRotation(cover.controller+0x5c0,rotation))return false;
 tangent=circlevr::rotate(rotation,{1,0,0});
 const float length=std::hypot(tangent.x,tangent.z);
 if(length<.9f)return false;
 tangent={tangent.x/length,0,tangent.z/length};return true;
}
inline bool coverModelForward(const NativePlayerSample& p,circlevr::Vec3& forward){
 // ce0b50 tests world input against the FIRST BASE MODEL's +Z, not the
 // actor root. At the recorded low-cover corner those differ by 90 degrees.
 // Mirror the read-only lookup in1637b00 (CRC("base")=7339d08c), then
 // resolve the same locator as16dae0. No animation evaluator/native calls.
 uintptr_t metadata{},rows{};unsigned count{};
 if(!readField(p.player+0x1a0,metadata)||!metadata||!readField(metadata+0x28,count)||count>128||
    !readField(metadata+0x30,rows)||!rows)return false;
 for(unsigned i=0;i<count;++i){
  const auto row=rows+i*32;uint32_t hash{},kind{},models{};unsigned char active{};
  if(!readField(row,hash)||!readField(row+0x14,active))return false;
  if(hash!=0x7339d08c||!active)continue;
  uintptr_t baseModel{},list{},entry{},handle{},model{};circlevr::Quat rotation;
  if(!readField(row+8,baseModel)||!baseModel||!readField(baseModel+8,kind)||kind!=2||
     !readField(baseModel+0x500,models)||!models||models>128||
     !readField(baseModel+0x4f8,list)||!list||!readField(list,entry)||!entry||
     !readField(entry,handle)||!handle||!readField(handle,model)||!model||
     !coverLocatorRotation(model+0x10,rotation))return false;
  forward=circlevr::rotate(rotation,{0,0,1});const float length=std::hypot(forward.x,forward.z);
  if(!std::isfinite(length)||length<.9f)return false;
  forward={forward.x/length,0,forward.z/length};return true;
 }
 return false;
}
}
