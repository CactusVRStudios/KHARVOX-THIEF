#pragma once
#include "native_identity.hpp"
#include "gameplay_context.hpp"
#include "common/pose.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
namespace thief {
inline float mountedControllerPitch(float handForwardY,bool legacy){
 const float pitch=std::asin(std::clamp(handForwardY,-1.f,1.f));
 constexpr float travel=85.f*3.14159265f/180.f;
 return std::clamp(legacy?-pitch:pitch,-travel,travel);
}
inline float mountedEyeLift(bool legacyVr,BodyContext body,float unitsPerMetre){
 return legacyVr&&body==BodyContext::MountedWeapon?.20f*unitsPerMetre:0.f;
}
inline void writeMountedOrigin(const circlevr::Pose& muzzle,float* spawn,float* nativePose){
 // Native positions have a packed fourth lane that is independent of XYZ.
 std::memcpy(spawn,&muzzle.position,sizeof(muzzle.position));
 std::memcpy(nativePose,&muzzle.position,sizeof(muzzle.position));
 std::memcpy(nativePose+4,&muzzle.orientation,sizeof(muzzle.orientation));
}
// The game copies these fields to a per-emission record. Bit 1 asks it to
// recompute aim from the stored reticle. Bit 2 supplies an explicit direction.
inline bool alignMountedShot(circlevr::Quat barrel,circlevr::Vec3 origin,float scale,
                             circlevr::Vec3& point,circlevr::Vec3& direction,uint8_t& flags){
 const float norm=barrel.x*barrel.x+barrel.y*barrel.y+barrel.z*barrel.z+barrel.w*barrel.w;
 if(!std::isfinite(norm)||std::abs(norm-1.f)>.02f||!std::isfinite(scale)||scale<=0.f||
    !std::isfinite(origin.x)||!std::isfinite(origin.y)||!std::isfinite(origin.z))return false;
 const float distance=circlevr::length(point-origin);
 direction=circlevr::rotate(circlevr::normalize(barrel),{0,0,1});
 point=origin+direction*(std::isfinite(distance)&&distance>.01f*scale?distance:100.f*scale);
 flags=uint8_t((flags&~2u)|4u);
 return true;
}
// Motor-local target from this simulation step, never from the evaluated
// barrel (which can lag/interpolate/recoil independently of the motor).
inline bool turretMotorTarget(float actual,float allowedStep,float axis,float& target){
 if(!std::isfinite(actual)||!std::isfinite(allowedStep)||!std::isfinite(axis))return false;
 // C5C is the negative local heading: the native joint builder applies
 // -C5C, and SetTargetPos's measured C64 is -atan2(localTarget.x,z).
 // Positive right-stick therefore INCREASES the motor angle.
 target=actual+std::clamp(axis,-1.f,1.f)*std::clamp(allowedStep,0.f,.087266463f);
 return true;
}
struct OwnedTurret {NativeObjectIdentity gun;};
template<class Read> bool ownedTurret(uintptr_t base,NativeObjectIdentity actor,
 uintptr_t player,uintptr_t controller,uintptr_t gun,Read&& read,OwnedTurret& out,bool legacy=false){
 out={};uintptr_t vt{},state{},owner{},current{},gunVt{};
 auto id=[&](uintptr_t address){NativeObjectIdentity value;
  if(!read(address,value.handle)||!read(address+8,value.generation))return NativeObjectIdentity{};return value;};
 if(!player||!controller||!gun||resolveNativeIdentity(actor,read)!=player||
    !read(player,vt)||vt!=base+(legacy?0x2a4bfe8:0x28fd958)||
    !read(player+(legacy?0x4a70:0x4740),state)||!state||!read(state,vt)||vt!=base+(legacy?0x2a44040:0x28f6690)||
    !read(state+8,owner)||owner!=player||!read(player+(legacy?0x1ec0:0x1c60),current)||current!=controller||
    !read(controller,vt)||vt!=base+(legacy?0x2a440f8:0x28f65f8)||!read(controller+0x108,owner)||owner!=player)return false;
 const auto identity=id(controller+0x120);
 if(resolveNativeIdentity(identity,read)!=gun||!read(gun,gunVt)||
    !read(gunVt+(legacy?0x8c8:0x870),vt)||vt!=base+(legacy?0x156fe10:0x149f510)||
    !read(gunVt+(legacy?0x948:0x8f0),vt)||vt!=base+(legacy?0x156c4d0:0x149bea0))return false;
 // Validate attachment and lifetime again. A recycled actor/turret or a
 // state change during this read must not inherit a previous aim command.
 if(resolveNativeIdentity(actor,read)!=player||resolveNativeIdentity(identity,read)!=gun||
    id(controller+0x120)!=identity||!read(player+(legacy?0x4a70:0x4740),current)||current!=state||
    !read(state+8,owner)||owner!=player||!read(player+(legacy?0x1ec0:0x1c60),current)||current!=controller||
    !read(controller+0x108,owner)||owner!=player)return false;
 out.gun=identity;return true;
}
void installTurretControl();
void observeMountedEmission(uintptr_t weapon,uintptr_t args,uintptr_t origin,uintptr_t spreadOutput);
void alignMountedProjectile(uintptr_t weapon,uintptr_t shotArgs,uintptr_t originSlot,uintptr_t projectileArgs);
}
