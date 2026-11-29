#pragma once
#include "native_identity.hpp"
#include "manual_reload_visual.hpp"
#include "legacy_gun_models.hpp"
namespace thief {
inline void alignLegacyMuzzleRim(uint32_t type,int bone,circlevr::Vec3& position){
 if(bone!=0)return;
 // A different attachment can have the same type but its own barrel.
 if(type==0xc14cb0b7&&circlevr::length(position-circlevr::Vec3{0,.067f,.560f})<.001f)
  position={.0002f,.0647f,.6573f};
 else if(type==0xb6b0dd17&&circlevr::length(position-circlevr::Vec3{0,.077f,.270f})<.001f)
  position={0,.0775f,.2158f};
}
struct WeaponFireView {
 circlevr::Pose muzzle{};
 NativeInputIdentity player{};
 NativeObjectIdentity weapon{};
 uint64_t frame{},tick{};
};
inline WeaponFireView stereoWeaponFireView(const WeaponFireView& left,const WeaponFireView& right,uint64_t frame,float scale){
 if(!left.tick||!right.tick||!left.player.actor.valid()||!left.weapon.valid()||
    left.frame!=frame||right.frame!=frame||left.player!=right.player||left.weapon!=right.weapon)return {};
 const auto& a=left.muzzle;const auto& b=right.muzzle;
 const auto dot=a.orientation.x*b.orientation.x+a.orientation.y*b.orientation.y+a.orientation.z*b.orientation.z+a.orientation.w*b.orientation.w;
 if(!(std::abs(dot)>.999f&&circlevr::length(a.position-b.position)<.025f*scale))return {};
 auto view=left;view.muzzle={reloadMidpoint(a.orientation,b.orientation),(a.position+b.position)*.5f};
 return view;
}
inline bool currentWeaponFireView(const WeaponFireView& view,NativeInputIdentity player,NativeObjectIdentity weapon,
                                 uint64_t now,circlevr::Vec3 currentMuzzle,float scale){
 return view.tick&&view.player==player&&view.weapon==weapon&&now>=view.tick&&now-view.tick<=75&&
        circlevr::length(view.muzzle.position-currentMuzzle)<.45f*scale;
}
}
