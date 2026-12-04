#pragma once
#include "weapon_startup.hpp"
#include <string_view>
namespace thief {
// ss-hom-nerf-fight gives the player "toy-gun". The attic script tracks its darts.
template<class Read> bool readManualReloadType(uintptr_t weapon,bool legacy,uint32_t& type,Read read){
 return weapon&&read(weapon+(legacy?0x860:0x820),type)&&(legacy||type!=0xa0884721u);
}
inline bool manualReloadCategory(unsigned category,std::string_view name){
 if(name.empty()||name.find("shotgun")!=name.npos)return false;
 if(category==1)return true;
 return (category==0||category==3)&&name.find("sniper")==name.npos&&name.find("scoped")==name.npos;
}
enum class ManualReloadItem { Magazine, RifleRound, ShotgunShells, Rocket, LauncherRound };
constexpr bool carriedShells(ManualReloadItem item){return item==ManualReloadItem::ShotgunShells||item==ManualReloadItem::LauncherRound;}
constexpr bool manualReloadRpg(uintptr_t base,uintptr_t vtable,uint32_t type,bool legacy=false){
 return vtable==base+(legacy?0x2a97eb0:rpgWeaponVtableRva)&&type==0x7525aa5c;
}
inline constexpr uintptr_t rpgReloadRva=0x142b150,rpgSingleReloadRva=0x142b360;
inline constexpr uintptr_t manualReloadCompletionRva(ManualReloadItem item,bool legacy=false){
 if(legacy)return item==ManualReloadItem::Rocket?0x14f73e0:(item==ManualReloadItem::RifleRound||item==ManualReloadItem::LauncherRound)?0x151e2f0:0x151e0b0;
 if(item==ManualReloadItem::Rocket)return rpgReloadRva;
 return item==ManualReloadItem::RifleRound?0x14514f0:0x14512b0;
}
inline ManualReloadItem rifleReloadItem(std::string_view name,bool looped){
 // The M24's authored loading part contains cartridges. The musket uses
 // the clip action even though it has no detachable magazine.
 return looped||name=="sniper-rifle-bolt"||name=="musket"
  ?ManualReloadItem::RifleRound:ManualReloadItem::Magazine;
}
struct InventoryReloadOwner {
 NativeObjectIdentity player,weapon;uintptr_t actor{},control{};int index{-1};
 bool valid()const{return player.valid()&&weapon.valid()&&actor&&control&&index>=0&&index<4;}
};
inline bool manualEquippedReloadGate(const InventoryReloadOwner& held,NativeObjectIdentity preparedOwner,NativeObjectIdentity preparedWeapon,bool usable){
 return held.valid()&&held.player==preparedOwner&&held.weapon==preparedWeapon&&usable;
}
// Unlike the held-weapon predicate, this covers BOTH inventory slots during
// stow/draw/climbing. Ownership is not tied to pose, camera, focus or a rig.
template<class Read> InventoryReloadOwner inventoryReloadOwner(uintptr_t base,uintptr_t weapon,Read&& read,int requestedIndex=-1,bool legacy=false){
 if(!weapon||requestedIndex< -1||requestedIndex>3)return {};
 auto ptr=[&](uintptr_t at){uintptr_t p{};return read(at,p)?p:0;};
 auto identity=[&](uintptr_t at){NativeObjectIdentity id;return read(at,id.handle)&&read(at+8,id.generation)?id:NativeObjectIdentity{};};
 NativeObjectIdentity gun{ptr(weapon+0xa8),0};
 if(!inventoryWeaponClass(base,ptr(weapon),legacy)||!read(weapon+0xbc,gun.generation)||resolveNativeIdentity(gun,read)!=weapon)return {};
 for(int i=0;i<4;++i){
  if(requestedIndex>=0&&requestedIndex!=i)continue;
  const auto registry=base+(legacy?0x3eebe80:0x3d4c4e0)+i*16;const auto owner=identity(registry);const auto actor=resolveNativeIdentity(owner,read);
  if(!actor||ptr(actor+0xa8)!=owner.handle)continue;
  const auto control=ptr(actor+(legacy?0x1d88:0x1b28));
  if(!control||ptr(control)!=base+(legacy?0x2a47f90:0x28fa708)||ptr(control+0x108)!=actor)continue;
  for(int slot=0;slot<2;++slot){const auto at=control+0x148+slot*16;const auto held=identity(at);
   if(held==gun&&resolveNativeIdentity(held,read)==weapon&&identity(registry)==owner&&identity(at)==gun&&
      resolveNativeIdentity(owner,read)==actor&&ptr(actor+(legacy?0x1d88:0x1b28))==control)return {owner,gun,actor,control,i};
  }
 }
 return {};
}
struct ManualReloadPermit {
 NativeObjectIdentity player,weapon;
 bool allows(const InventoryReloadOwner& owner)const{return owner.valid()&&player==owner.player&&weapon==owner.weapon;}
};
}
