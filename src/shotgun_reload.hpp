#pragma once
#include "native_reload_part.hpp"
#include "gameplay_observer.hpp"
#include <array>
#include <algorithm>
namespace thief {
struct ShotgunReloadParts {
 std::array<ReloadPartProfile,4> shells;
 unsigned count{};
 circlevr::Vec3 muzzle{};
};
inline ReloadPartChannel shotgunChannel(unsigned i){return ReloadPartChannel(size_t(ReloadPartChannel::Shell1)+i);}
inline void clearShotgunParts(){for(unsigned i=0;i<4;++i)clearReloadPart(shotgunChannel(i));}
inline bool loadShotgunParts(uintptr_t weapon,NativeObjectIdentity owner,ShotgunReloadParts& out,bool inventory=false,uint32_t legacyType=0){
 ShotgunReloadParts next;
 constexpr uint32_t hashes[]{0x7c8bebd0,0x71c8cd09,0x7509d0be,0x6b4e80bb};
 const bool doubleBarrel=legacyType==0x12550857,launcher=legacyType==0xad18784e;
 next.count=doubleBarrel?2:launcher?1:4;
 for(unsigned i=0;i<next.count;++i){
  auto& shell=next.shells[i];
  constexpr uint32_t pistolShell[]{0xbfec1e1a,0xb5b14ba4}; // shotshell_top, shotshell_bot
  if(!loadWeaponMovingPart(weapon,owner,doubleBarrel?pistolShell[i]:hashes[i],shell,inventory)||!shell.rigid||shell.joints.size()!=1)return false;
  if(doubleBarrel||launcher){
   const auto span=shell.high-shell.low;
   const float longest=std::max({span.x,span.y,span.z});
   if(shell.joint!=11+i||longest<.04f||longest>.10f)return false;
  }
 }
 uintptr_t loc{},entries{};unsigned count{};
 if(!readField(weapon+0x1e0,loc)||!readField(loc+4,count)||!count||count>128||!readField(loc+8,entries))return false;
 bool found=false;
 for(unsigned i=0;i<count;++i){uint32_t hash{};int16_t bone{};
  if(!readField(entries+i*48+32,hash)||hash!=0x38bcbb1f)continue;
  if(!readField(entries+i*48+36,bone)||bone!=0||!readField(entries+i*48+16,next.muzzle))return false;
  const auto v=next.muzzle;if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z)||circlevr::length(v)>2)return false;
  found=true;break;
 }
 if(!found)return false;out=std::move(next);return true;
}
inline bool prepareShotgunReload(uintptr_t weapon,NativeObjectIdentity owner,bool clipFed,
                                 ReloadPartProfile& part,ShotgunReloadParts& bundle,bool& shells,bool inventory=false,uint32_t legacyType=0){
 shells=false;
 if(legacyType!=0x12550857&&clipFed&&loadWeaponMovingPart(weapon,owner,0,part,inventory)&&part.rigid)return true;
 if(!loadShotgunParts(weapon,owner,bundle,inventory,legacyType))return false;
 shells=true;part=bundle.shells[0];return true;
}
// Four original shells side by side across the palm, with their long Z axes
// pointing across the fingers. Centre each real mesh, not its animated origin.
inline circlevr::Pose shotgunShellInHand(const ReloadPartProfile& p,unsigned i,float handLength,unsigned count=4){
 using namespace circlevr;
 const auto rotation=Quat::fromAxisAngle({0,1,0},1.57079632679f);
 const Vec3 centre{0,(float(i)-.5f*(float(count)-1.f))*.024f-handLength*.25f,handLength+.012f};
 return {rotation,centre-rotate(rotation,(p.low+p.high)*.5f)};
}
inline bool shotgunInsertionContact(circlevr::Vec3 hand,circlevr::Vec3 receiver,circlevr::Vec3 muzzle,float scale){
 using namespace circlevr;if(!std::isfinite(scale)||scale<=0)return false;
 const auto axis=muzzle-receiver;const float n=dot(axis,axis);
 if(!std::isfinite(n)||n<.000001f)return false;
 const float t=std::clamp(dot(hand-receiver,axis)/n,0.f,1.f);
 const float distance=length(hand-(receiver+axis*t))/scale;
 return std::isfinite(distance)&&distance<.11f;
}
}
