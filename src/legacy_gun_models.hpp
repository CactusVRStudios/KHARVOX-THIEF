#pragma once
#include "common/pose.hpp"
#include <cmath>
#include <cstdint>
#include <cstring>

namespace thief {
inline constexpr uint32_t legacyF90Type=0xc3181ebd;
// Contacts are measured in the installed model space. Palm rotations use
// Chloe's tracked hand basis; the separate contact pairs locate each receiver.
struct LegacyGripFit {
 uint32_t type;
 circlevr::Vec3 primary, support;
 circlevr::Vec3 palm(bool rear,unsigned hand) const {
  auto point=rear?primary:support;
  if(hand)point.x=-point.x;
  return point;
 }
 circlevr::Pose palmToGun(circlevr::Pose prop,unsigned hand) const {
  prop.position=circlevr::rotate(prop.orientation,palm(true,hand)*-1.f);
  return prop;
 }
 circlevr::Pose supportWrists(circlevr::Pose wrists,const circlevr::Pose& gun,
                              circlevr::Vec3 palmOffset,unsigned off) const {
  wrists.position=circlevr::transformPoint(gun,palm(false,off))-circlevr::rotate(wrists.orientation,palmOffset);
  return wrists;
 }
};
inline constexpr LegacyGripFit legacyGripFits[]{
 {legacyF90Type,{.023f,-.008f,.218f},{.030f,.037f,.414f}},
 {0x63ece256,{.019f,-.007f,.236f},{.019f,.023f,.406f}},
 {0x27617d0d,{.022f,.011f,.228f},{.019f,.045f,.465f}},
 {0xb94895c2,{.019f,-.015f,.240f},{.019f,.039f,.446f}}
};
inline const LegacyGripFit* legacyGripFit(uint32_t type){
 for(const auto& fit:legacyGripFits)if(type==fit.type)return &fit;
 return nullptr;
}
struct LegacyGunModel {
 const char* name;
 circlevr::Vec3 tip;
 bool addFlash;
 bool firesBullets() const {return std::strcmp(name,"grenade-launcher-pump")!=0;}
};
// Centres of the muzzle rings in the installed TLL actor77 meshes (model space).
inline constexpr LegacyGunModel legacyGunModels[]{
 {"ak-74-b",{0.0000f,0.0485f,0.5480f},true},
 {"ak-assault-rifle",{0.0000f,0.0569f,0.6140f},true},
 {"automag-pistol",{0.0000f,0.0707f,0.2460f},true},
 {"beretta-92-pistol",{0.0000f,0.0747f,0.2510f},true},
 {"beretta-pistol",{0.0000f,0.0691f,0.1700f},true},
 {"browning-pistol",{0.0000f,0.0744f,0.2130f},true},
 {"browning-pistol-asav",{0.0000f,0.0743f,0.2130f},true},
 {"chloe-pistol",{0.0000f,0.0702f,0.1410f},true},
 {"colt-1911-pistol",{0.0000f,0.0775f,0.2158f},true},
 {"cougar-pistol",{0.0000f,0.0700f,0.1580f},true},
 {"cougar-pistol-black",{0.0000f,0.0700f,0.1580f},true},
 {"desert-eagle-pistol",{0.0000f,0.0799f,0.2340f},true},
 {"f90-rifle-spc",{0.0000f,0.0890f,0.6700f},true},
 {"fal-burst-rifle",{0.0002f,0.0647f,0.6573f},true},
 {"fal-burst-rifle-dlc",{0.0002f,0.0647f,0.6573f},true},
 {"grenade-launcher-pump",{0.0000f,0.0864f,0.4750f},false},
 {"heavy-machine-gun",{0.0000f,0.0610f,1.4340f},true},
 {"insas-rifle",{0.0000f,0.0601f,0.6030f},true},
 {"p90",{0.0000f,0.0811f,0.6190f},false},
 {"p90-spc",{0.0000f,0.0812f,0.4780f},true},
 {"p99-silencer-dlc",{0.0000f,0.0735f,0.3370f},false},
 {"pistol-glock-nadine",{0.0000f,0.0694f,0.1720f},true},
 {"qbz-95-rifle",{0.0000f,0.0901f,0.7040f},true},
 {"rpa-bolt-sniper-rifle",{0.0000f,0.0980f,1.0680f},true},
 {"ruger-semiauto-rifle",{0.0000f,0.0946f,0.6460f},true},
 {"saiga-shotgun",{0.0000f,0.0562f,0.5200f},true},
 {"shotgun",{0.0000f,0.0814f,0.5970f},true},
 {"shotgun-pistol",{0.0000f,0.0790f,0.2580f},true},
 {"sig-assault-rifle",{0.0000f,0.0637f,0.6110f},true},
 {"sniper-rifle-bolt",{0.0000f,0.0893f,0.8650f},true},
 {"spas-12-shotgun",{0.0000f,0.0756f,0.7610f},true},
 {"sr2-veresk-spc",{0.0000f,0.0734f,0.1930f},true},
 {"tavor-rifle",{0.0000f,0.0842f,0.6430f},true},
 {"uzi-pistol-spc",{0.0000f,0.0732f,0.1440f},true},
};
inline const LegacyGunModel* legacyGunModelByName(const char* name){
 if(!name)return nullptr;
 for(const auto& model:legacyGunModels)if(!std::strcmp(name,model.name))return &model;
 return nullptr;
}
// Free-fire builders can retreat the emission point by exactly 0.2 game
// units. Keep collision-adjusted origins and alternative projectile types.
inline bool legacyRetractedOrigin(circlevr::Vec3 origin,circlevr::Vec3 muzzle,circlevr::Vec3 forward){
 return circlevr::length(origin-(muzzle-forward*.2f))<.002f;
}
// Alternate skins can share an equipped type or have no separate Art entry.
// Only normalize geometry-dependent attachments. Ammo and audio use the
// original gameplay definition throughout a weapon swap.
inline uint32_t legacyAttachmentType(uint32_t type,const LegacyGunModel* model){
 if(!model)return type;
 struct Entry {const char* name;uint32_t type;};
 constexpr Entry entries[]{
  {"p90",0x63ece256},{"p90-spc",0x63ece256},{"f90-rifle-spc",legacyF90Type},
  {"qbz-95-rifle",0x27617d0d},{"tavor-rifle",0xb94895c2},
  {"fal-burst-rifle",0xc14cb0b7},{"fal-burst-rifle-dlc",0xc14cb0b7},
  {"rpa-bolt-sniper-rifle",0x10ea501e},{"automag-pistol",0x7f6d670f},
  {"ruger-semiauto-rifle",0x3019cbee},{"sniper-rifle-bolt",0x33e29a1b}
 };
 for(const auto& entry:entries)if(!std::strcmp(model->name,entry.name))return entry.type;
 // A positively identified different model cannot inherit one of these fits.
 for(const auto& entry:entries)if(type==entry.type)return 0;
 return type==0x9f563b0a?0:type;
}
const LegacyGunModel* equippedLegacyGunModel(uintptr_t weapon);
uint32_t equippedLegacyAttachmentType(uintptr_t weapon,uint32_t type);
inline bool alignLegacyGunModel(const LegacyGunModel* model,circlevr::Pose& muzzle){
 if(!model)return false;
 const auto forward=circlevr::rotate(muzzle.orientation,{0,0,1});
 const auto offset=model->tip-muzzle.position;
 // This specific installed root locator is below and ahead of the silencer.
 // Qualify that locator explicitly instead of widening the guard for every gun.
 if(std::strcmp(model->name,"p99-silencer-dlc")==0&&forward.z>.999f&&
    circlevr::length(muzzle.position-circlevr::Vec3{0,-.075f,.471f})<.002f){
  muzzle.position=model->tip;return true;
 }
 // A moving joint or alternate accessory can use a different frame.
 if(!(forward.z>.94f&&std::abs(offset.x)<.045f&&std::abs(offset.y)<.065f&&std::abs(offset.z)<.38f))return false;
 muzzle.position=model->tip;return true;
}
}
