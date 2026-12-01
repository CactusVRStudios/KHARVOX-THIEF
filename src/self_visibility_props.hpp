#pragma once
#include "native_identity.hpp"

#include <string_view>
namespace thief {
inline bool wornAttachmentAsset(std::string_view asset){
 for(auto part:{"cloth","-scarf","-bracelet","-necklace","-kurta","-bandage","-blanket","-jacket","-shirt","-holster","-wristwatch","-tie"})
  if(asset.find(part)!=asset.npos)return true;
 return false;
}
inline bool bodyGearBone(std::string_view name){
 for(auto token:{"holster","strap","flashlight_attach","bandolier","sling","scabbard","rope_coil"})
  if(name.find(token)!=name.npos)return true;
 return false;
}
inline bool beltPiton(uintptr_t vtable,uintptr_t base,uint32_t locator,bool legacy=false){
 return vtable==base+(legacy?0x290db20:0x27ca8f0)&&locator==0x7fe3861a; // PropPiton at the pouch
}
// PlayerWeaponController has two firearm slots followed by its throwable.
// The same ProcessWeapon moves between a body locator and a hand on draw.
inline bool stowedInventoryLocator(int slot,uint32_t tag,std::string_view bone){
 if(slot==2)return tag==0x1ec37151&&bone=="pelvis";
 return (slot==0||slot==1)&&
  ((tag==0x00ad047a&&bone=="spine_prop_alt_attachment")||
   (tag==0xbbacef13&&bone=="spine_prop_attachment"));
}
template<class Read> bool currentInventorySlot(uintptr_t player,uintptr_t base,int slot,NativeObjectIdentity item,Read read,bool legacy=false){
 uintptr_t ctl{},vt{},owner{};NativeObjectIdentity current{};
 if(slot<0||slot>2||!item.valid()||!read(player+(legacy?0x1d88:0x1b28),ctl)||!ctl||
    !read(ctl,vt)||vt!=base+(legacy?0x2a47f90:0x28fa708)||!read(ctl+0x108,owner)||owner!=player)return false;
 const auto at=ctl+0x148+slot*16;
 return read(at,current.handle)&&read(at+8,current.generation)&&current==item;
}
// ProcessWeapon owns a separate ProcessWeaponStrap. Its reference back to
// the rifle is independent of the rifle's attachment to the player's rig.
template<class Read> NativeObjectIdentity attachedRifleStrap(uintptr_t rifle,NativeObjectIdentity rifleId,uintptr_t base,Read read,bool legacy=false){
 NativeObjectIdentity strap{},weapon{};uintptr_t vt{};
 if(!rifle||!rifleId.valid()||!read(rifle+(legacy?0xae0:0xaa0),strap.handle)||!read(rifle+(legacy?0xae8:0xaa8),strap.generation))return {};
 const auto object=resolveNativeIdentity(strap,read);
 if(!object||!read(object,vt)||vt!=base+(legacy?0x2a9b0a0:0x2949b48)||
    !read(object+(legacy?0x1280:0x1240),weapon.handle)||!read(object+(legacy?0x1288:0x1248),weapon.generation)||weapon!=rifleId)return {};
 return strap;
}
template<class Read> NativeObjectIdentity stowedRope(uintptr_t player,NativeObjectIdentity owner,uintptr_t base,Read read,bool legacy=false){
 uintptr_t ctl{},vt{},actor{},target{};uint32_t phase{};NativeObjectIdentity coil{},attached{};
 if(!player||resolveNativeIdentity(owner,read)!=player||
    !read(player+(legacy?0x1e58:0x1bf8),ctl)||!ctl||!read(ctl,vt)||vt!=base+(legacy?0x2a216c8:0x28d4190)||
    !read(ctl+0x108,actor)||actor!=player||!read(ctl+(legacy?0x518:0x318),phase)||phase!=1||
    !read(ctl+(legacy?0x550:0x350),target)||target||!read(ctl+(legacy?0x570:0x370),coil.handle)||!read(ctl+(legacy?0x578:0x378),coil.generation))return {};
 auto prop=resolveNativeIdentity(coil,read);
 if(!prop||!read(prop,vt)||vt!=base+(legacy?0x29b42d8:0x286ad60)||!read(prop+(legacy?0x4e0:0x1240),attached.handle)||
    !read(prop+(legacy?0x4e8:0x1248),attached.generation)||attached!=owner)return {};
 return coil;
}
// PropControl's live list: count+58, data+60, 28-byte entries, process handle+8.
// The diving mask and Cassie's simulated hair are independently attached actors.
// Resolve both lifetimes and attachment on each use; streamed props can move.
constexpr uintptr_t headAttachmentType(std::string_view asset){
 if(asset=="dive-mask")return 0x27d1648;
 if(asset=="cassie-hair-cloth")return 0x2a57ff0; // ProcessCharCloth
 if(asset=="chloe-hair-cloth"||asset=="chloe-messy-hair-cloth")return 0x2baf780; // TLL ProcessCharCloth
 return 0;
}
template<class Read,class Member>
bool ownedHeadAttachment(uintptr_t player,NativeObjectIdentity owner,uintptr_t base,
 uintptr_t type,uintptr_t drawable,uint32_t hash,Read&& read,Member&& member,bool legacy=false,bool namedWearable=false){
 uintptr_t ctl{},vt{},records{};uint32_t count{};NativeObjectIdentity ctlOwner{};
 const uintptr_t propControl=legacy?0x1b10:0x18a0,parentSlot=legacy?0x4e0:0x4c0;
 if((!type&&!namedWearable)||!player||resolveNativeIdentity(owner,read)!=player||
    !read(player+propControl,ctl)||!ctl||!read(ctl,vt)||vt!=base+(legacy?0x2904088:0x27c14f8)||
    !read(ctl+0x68,ctlOwner.handle)||!read(ctl+0x70,ctlOwner.generation)||ctlOwner!=owner||
    !read(ctl+0x58,count)||!count||count>64||!read(ctl+0x60,records)||!records)return false;
 for(uint32_t i=0;i<count;++i){
  const auto entry=records+i*0x28;NativeObjectIdentity propId{},parent{};
  if(!read(entry+8,propId.handle)||!read(entry+0x10,propId.generation))continue;
  const auto prop=resolveNativeIdentity(propId,read);uintptr_t mesh{};
  if(!prop||(type&&(!read(prop,vt)||vt!=base+type))||
     !read(prop+parentSlot,parent.handle)||!read(prop+parentSlot+8,parent.generation)||parent!=owner||
     !read(prop+0x198,mesh)||!mesh||!member(mesh,drawable,hash))continue;
  uintptr_t currentCtl{},currentRecords{};uint32_t currentCount{};
  // Reject a relocation/list rewrite during the membership query.
  return resolveNativeIdentity(propId,read)==prop&&resolveNativeIdentity(owner,read)==player&&
   read(player+propControl,currentCtl)&&currentCtl==ctl&&read(ctl+0x60,currentRecords)&&currentRecords==records&&
   read(ctl+0x58,currentCount)&&currentCount==count&&
   read(entry+8,parent.handle)&&read(entry+0x10,parent.generation)&&parent==propId&&
   read(prop+parentSlot,parent.handle)&&read(prop+parentSlot+8,parent.generation)&&parent==owner;
 }
 return false;
}
}
