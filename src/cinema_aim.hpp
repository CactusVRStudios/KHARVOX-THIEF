#pragma once
#include "native_identity.hpp"
namespace thief {
// Read-only native StartAiming/StopAiming latch (1023660/1023d80),
// not the presence of a gun or the physical LT button (toggle aim works too).
// The caller additionally validates gameplay, firearm identity and attachment.
template<class Read> bool cinemaFirearmAim(uintptr_t base,NativeObjectIdentity owner,
 uintptr_t player,uintptr_t weaponControl,uintptr_t camera,Read&& read,bool legacy=false){
 auto pointer=[&](uintptr_t at){uintptr_t value{};return read(at,value)?value:0;};
 if(!player||!weaponControl||!camera||resolveNativeIdentity(owner,read)!=player||
    pointer(player+(legacy?0x1d88:0x1b28))!=weaponControl||pointer(weaponControl)!=base+(legacy?0x2a47f90:0x28fa708)||
    pointer(weaponControl+0x108)!=player)return false;
 unsigned mode{};unsigned char aiming{};
 if(!read(weaponControl+0x134,mode)||mode!=4||
    !read(weaponControl+0x13d,aiming)||aiming!=1)return false;
 // Cinema does not install the VR grenade adapter. Observe its native
 // controller directly so throws cannot borrow a still-held firearm ray.
 const auto grenade=pointer(player+(legacy?0x1e50:0x1bf0));unsigned throwing{};
 if(!grenade||pointer(grenade)!=base+(legacy?0x2a227a0:0x28d5208)||pointer(grenade+0x108)!=player||
    !read(grenade+0x120,throwing)||throwing!=0)return false;
 const auto cameraType=pointer(camera);if(!cameraType)return false;
 if(cameraType==base+(legacy?0x2992170:0x284acb0)){
  NativeObjectIdentity target;unsigned char scope{},optionalZoom{};
  // The scope/FOV update writes the scope byte at 74a141 / 7977b1.
  if(!read(camera+0x108,target.handle)||!read(camera+0x110,target.generation)||target!=owner||
     !read(camera+(legacy?0xa38:0x978),scope)||!read(camera+(legacy?0x6164:0x60a4),optionalZoom)||scope||optionalZoom)return false;
 }
 unsigned checkMode{};unsigned char checkAim{};
 return resolveNativeIdentity(owner,read)==player&&pointer(player+(legacy?0x1d88:0x1b28))==weaponControl&&
  read(weaponControl+0x134,checkMode)&&checkMode==mode&&
  read(weaponControl+0x13d,checkAim)&&checkAim==aiming;
}
}
