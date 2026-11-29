#pragma once
#include "weapon_startup.hpp"
#include <cstddef>
namespace thief {
// No weapon names or cached object addresses: scoped pistols, rifles and
// upgrades all use the native scope predicates. Only the current owned prop
// may lose those predicates in Full VR; NPCs and inventory props stay native.
template<class Read> bool ownedScopeWeapon(uintptr_t base,NativeObjectIdentity owner,
 uintptr_t player,uintptr_t weapon,Read&& read,bool legacy=false){
 auto pointer=[&](uintptr_t address){uintptr_t value{};return read(address,value)?value:0;};
 auto identity=[&](uintptr_t address){NativeObjectIdentity id;return read(address,id.handle)&&read(address+8,id.generation)?id:NativeObjectIdentity{};};
 auto resolve=[&](uintptr_t address){return resolveNativeIdentity(identity(address),read);};
 if(!weapon||!player||resolveNativeIdentity(owner,read)!=player||pointer(weapon)!=base+(legacy?0x2a9bf48:0x294a9e8))return false;
 const auto control=pointer(player+(legacy?0x1d88:0x1b28)),anim=pointer(player+(legacy?0x1df0:0x1b90));
 if(!control||!anim||pointer(control)!=base+(legacy?0x2a47f90:0x28fa708)||pointer(control+0x108)!=player||
    pointer(anim)!=base+(legacy?0x2a46778:0x28f90f0)||pointer(anim+0x10)!=player)return false;
 const auto active=identity(anim+0x30);
 return resolveNativeIdentity(active,read)==weapon&&resolve(weapon+(legacy?0x4e0:0x4c0))==player&&
  (resolve(control+0x148)==weapon||resolve(control+0x158)==weapon)&&
  resolveNativeIdentity(owner,read)==player&&resolveNativeIdentity(active,read)==weapon;
}
// Validate the camera and the selected weapon-hand locator as well as the mesh.
// Parent ownership alone also admits a holstered weapon. Never keep that prop,
// an NPC mesh or a recycled/relocated mesh visible through a cached address.
template<class Read> bool ownedScopeMesh(uintptr_t base,NativeObjectIdentity owner,
 uintptr_t player,uintptr_t weapon,uintptr_t camera,uintptr_t mesh,Read&& read,unsigned side=1,bool legacy=false){
 auto pointer=[&](uintptr_t at){uintptr_t v{};return read(at,v)?v:0;};
 if(!mesh||!camera||!ownedScopeWeapon(base,owner,player,weapon,read,legacy)||
    pointer(weapon+0x198)!=mesh||pointer(camera)!=base+(legacy?0x2992170:0x284acb0))return false;
 NativeObjectIdentity target;
 if(!read(camera+0x108,target.handle)||!read(camera+0x110,target.generation)||
    target!=owner||resolveNativeIdentity(target,read)!=player)return false;
 const auto locators=pointer(player+0x1e0),entries=pointer(locators+8);
 uint32_t count{},hash{};unsigned char index{};
 return locators&&entries&&read(locators+4,count)&&count&&count<=1024&&
  read(weapon+(legacy?0x688:0x678),index)&&index<count&&read(entries+std::size_t(index)*48+32,hash)&&
  hash==handLocator(side)&&pointer(weapon+0x198)==mesh&&
  resolveNativeIdentity(owner,read)==player;
}
void installSniperScope();
}
