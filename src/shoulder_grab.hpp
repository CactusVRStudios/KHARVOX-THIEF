#pragma once
#include "motion_mapping.hpp"
#include "gameplay_context.hpp"
#include "common/pose.hpp"
#include "native_identity.hpp"

namespace thief {
constexpr bool shoulderGrabContext(std::string_view state){
 return state==".?AVMove@Player@@"||state==".?AVGunMove@Player@@"||
        state==".?AVCrouch@Player@@"||state==".?AVCover@Player@@";
}
// Shoulder recognition shared by draw/holster and optional manual reload.
// OpenXR metres, +X right, -Z forward. Pitch/roll cannot move a shoulder
// through the face. Head yaw follows physical turning, never artificial yaw.
inline bool nearTrackingShoulder(const XrPosef& head,const XrVector3f& hand,unsigned side,bool wideLeft=false,bool leftHanded=false){
 using namespace circlevr;
 const Quat q{head.orientation.x,head.orientation.y,head.orientation.z,head.orientation.w};
 const float norm=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
 const Vec3 relative{hand.x-head.position.x,hand.y-head.position.y,hand.z-head.position.z};
 if(side>1||!std::isfinite(norm)||std::abs(norm-1)>.02f||!std::isfinite(length(relative)))return false;
 auto forward=rotate(q,{0,0,-1});forward.y=0;
 if(length(forward)<.2f)return false;
 forward=normalize(forward);const auto right=cross(forward,{0,1,0});
 const float x=dot(relative,right)*(side?1.f:-1.f),y=relative.y,z=-dot(relative,forward);
 if(x<.08f)return false; // never accept the opposite shoulder or face centre
 // A right-hand reload near the cheek must stay outside the holster volume.
 // Require a fresh squeeze behind the head plane for the right shoulder.
 const bool holster=side==(leftHanded?0u:1u);
 if(holster||wideLeft){
  if(z<(holster?.06f:-.16f))return false;
  const float dx=(x-.22f)/.32f,dy=(y+.12f)/.36f,dz=(z-.12f)/.36f;
  return dx*dx+dy*dy+dz*dz<=1.f;
 }
 const float dx=(x-.20f)/.22f,dy=(y+.20f)/.24f,dz=(z-.08f)/.24f;
 return dx*dx+dy*dy+dz*dz<=1.f;
}
inline bool nearWeaponSideHolster(const XrPosef& head,const XrVector3f& hand,bool leftHanded){
 using namespace circlevr;
 const Quat q{head.orientation.x,head.orientation.y,head.orientation.z,head.orientation.w};
 const float norm=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
 const Vec3 delta{hand.x-head.position.x,hand.y-head.position.y,hand.z-head.position.z};
 if(!std::isfinite(norm)||std::abs(norm-1)>.02f||!std::isfinite(length(delta)))return false;
 auto forward=rotate(q,{0,0,-1});forward.y=0;
 if(length(forward)<.2f)return false;
 forward=normalize(forward);
 const auto right=cross(forward,{0,1,0});
 const float side=dot(delta,right)*(leftHanded?1.f:-1.f);
 if(side<.055f||delta.y>-.22f||delta.y<-.72f)return false;
 const float x=(side-.22f)/.26f,y=(delta.y+.45f)/.26f,z=(dot(delta,forward)-.13f)/.36f;
 return x*x+y*y+z*z<=1.f;
}
class ShoulderGrabs {
 NativeInputIdentity owner;uint64_t session{},epoch{};
 std::array<bool,2> ready{},old{},reserved{};
public:
 struct Result {unsigned pressed{};std::array<bool,2> consumed{};bool hip{};};
 Result update(const hands::Snapshot& s,const MappedMotion& mapped,NativeInputIdentity identity,bool eligible,uint64_t now,bool manualLeft=false,bool leftHanded=false,bool splitHolsters=false){
  if(owner!=identity||session!=s.session||epoch!=s.bindingsEpoch){
   *this={};owner=identity;session=s.session;epoch=s.bindingsEpoch;
  }
  if(!eligible||!s.focused||!s.tick||now<s.tick||now-s.tick>100||!s.headTracked){ready=old=reserved={};return {};}
  Result result;
  for(unsigned h=0;h<2;++h){
   if(!mapped.handsReady[h]||!s.hands[h].tracked){ready[h]=old[h]=reserved[h]=false;continue;}
   const bool down=mapped.grips[h];
   if(!down){ready[h]=true;reserved[h]=false;}
   if(ready[h]&&down&&!old[h]){
    ready[h]=false;
    // Firing wins. Both-grip strikes win except at the explicit manual-ammo
    // shoulder. A rejected grip needs release; a held grip cannot trigger a swap.
    const bool hip=h==1&&splitHolsters&&nearWeaponSideHolster(s.head,s.hands[h].grip.position,leftHanded);
    const bool shoulder=nearTrackingShoulder(s.head,s.hands[h].grip.position,leftHanded?1-h:h,manualLeft,leftHanded);
    if((!mapped.grips[1-h]||(h==0&&manualLeft))&&s.hands[0].trigger<.1f&&s.hands[1].trigger<.1f&&
       !s.hands[h].lower&&!s.hands[h].upper&&!s.hands[h].click&&!s.hands[h].menu&&
       !mapped.dpadLayer&&(hip||shoulder)){
     result.pressed|=1u<<h;
     if(h==1)result.hip=hip;
     reserved[h]=h==1; // The manual-reload owner reserves left only on pickup.
    }
   }
   old[h]=down;result.consumed[h]=reserved[h];
  }
  return result;
 }
};
}
