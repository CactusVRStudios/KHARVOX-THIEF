#pragma once
#include "common/pose.hpp"
#include <cstdint>
#include <cmath>
#include <array>
#include "native_identity.hpp"
#include "weapon_fire_view.hpp"
namespace thief {
// Immutable ray, carried with the actual rendered pair (also through FrameGen).
// World snapshot uses native units; StereoEye stores the converted XR LOCAL ray.
struct LaserSightRay {
 circlevr::Vec3 from{},to{},hitNormal{};
 NativeObjectIdentity owner,weapon;
 uint64_t sampledAt{},serial{};
 bool valid{},hit{},pointOnly{};
 // A flash follows the current render pose; the tracer uses from/to at emission.
 circlevr::Vec3 flashAt{};
 bool flashAttached{};
 uint64_t firstPairAt{};
 bool mounted{};
};
inline bool aimAtLaserContact(const LaserSightRay& dot,NativeObjectIdentity player,NativeObjectIdentity weapon,
                             circlevr::Vec3 from,uint64_t now,float scale,circlevr::Vec3& direction){
 if(!dot.valid||!dot.hit||dot.owner!=player||dot.weapon!=weapon||!player.valid()||!weapon.valid()||
    now<dot.sampledAt||now-dot.sampledAt>=150||!(circlevr::length(dot.from-from)<.5f*scale))return false;
 const auto delta=dot.to-from;const auto distance=circlevr::length(delta);
 if(!(distance>.025f*scale&&distance<=101.f*scale))return false;
 direction=delta*(1.f/distance);return true;
}
void presentWeaponLaser(const LaserSightRay& left,const LaserSightRay& right,uint64_t recenter);
LaserSightRay presentedWeaponLaser(uint64_t recenter);
void publishShotVisual(const LaserSightRay& ray);
LaserSightRay shotVisualSnapshot(uint64_t frame,unsigned eye);
inline bool weaponLaserPresentation(bool cinemaFrame,bool cinemaMode){return !cinemaFrame||cinemaMode;}
// Original SegmentQuery data is const: Cinema Game must never inherit the
// Full VR muzzle rewrite. Packed native lanes [3]/[7] are not coordinates.
inline bool nativeCinemaLaserRay(const float (&input)[8],LaserSightRay& ray){
 ray={};
 for(unsigned i:{0u,1u,2u,4u,5u,6u})if(!std::isfinite(input[i]))return false;
 const circlevr::Vec3 from{input[0],input[1],input[2]},to{input[4],input[5],input[6]};
 const float distance=circlevr::length(to-from);
 if(!std::isfinite(distance)||distance<.001f||distance>100000.f)return false;
 ray.from=from;ray.to=to;return true;
}
inline LaserSightRay nativeCinemaLaserAnchor(LaserSightRay ray,circlevr::Vec3 muzzle){
 // Native third-person aim converges from a camera ray to the weapon. A
 // different animated barrel direction must not move the observed impact.
 if(!std::isfinite(muzzle.x)||!std::isfinite(muzzle.y)||!std::isfinite(muzzle.z))return {};
 ray.from=muzzle;return ray;
}
inline bool sameLaserSource(const LaserSightRay& a,const LaserSightRay& b){
 return a.valid&&b.valid&&a.owner.valid()&&a.weapon.valid()&&a.owner==b.owner&&a.weapon==b.weapon;
}
struct ShotPresentationClock {
 NativeObjectIdentity owner{},weapon{};
 uint64_t serial{},firstPairAt{};
 void stamp(LaserSightRay& shot,uint64_t pairAt){
  if(!shot.valid||!shot.serial||!pairAt)return;
  if(serial!=shot.serial||owner!=shot.owner||weapon!=shot.weapon||pairAt<firstPairAt){
   serial=shot.serial;owner=shot.owner;weapon=shot.weapon;firstPairAt=pairAt;
  }
  shot.firstPairAt=firstPairAt;
 }
};
inline void shareStereoLaserContact(LaserSightRay& left,LaserSightRay& right){
 if(!sameLaserSource(left,right)||left.serial==right.serial)return;
 auto& older=left.serial<right.serial?left:right;
 const auto& newer=left.serial<right.serial?right:left;
 const auto origin=older.from;
 older=newer;
 older.from=origin;
}
void attachShotFlash(LaserSightRay&,uint64_t frame,unsigned eye);
bool readRenderedWeaponMuzzle(uintptr_t weapon,circlevr::Pose& nearby);
void finishWeaponFireView(uint64_t frame,bool accepted);
WeaponFireView recentWeaponFireView();
bool legacyShotSamplingEnabled();
struct NpcLaserSegment {circlevr::Vec3 from{},to{};uint64_t sampledAt{};bool tracer{};};
struct NpcLasers {std::array<NpcLaserSegment,32> beams{};unsigned count{};};
NpcLasers nativeNpcLasers();
LaserSightRay recentWeaponMeshRay(NativeObjectIdentity owner,NativeObjectIdentity weapon);
void installLaserSight();
void beginLaserSightEye(uintptr_t params,uint64_t frame,uintptr_t camera,unsigned eye);
void endLaserSightEye();
LaserSightRay laserSightWorldSnapshot(uint64_t frame,unsigned eye);
bool scopeWorldSnapshot(uint64_t frame,unsigned eye,circlevr::Pose& scope,uint32_t& type);
LaserSightRay laserSightToLocal(const LaserSightRay&,const float* nativeView,
 const circlevr::Pose& xrEye,float unitsPerMetre);
}
