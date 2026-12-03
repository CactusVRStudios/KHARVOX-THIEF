#include "native_hand_action.hpp"
#include "combat_control.hpp"
#include "first_person.hpp"
#include <string_view>

namespace thief {
bool unarmedControllerHands(const NativePlayerSample& sample){
 if(!sample.player)return false;
 auto p=sample;
 // Lightweight locomotion observers intentionally omit components.
 if(!p.weapon&&!readField(p.player+gameRva(0x1b28,0x1d88),p.weapon))return false;
 if(!p.weapon)return false;
 uintptr_t vt{},control{},node{},owner{};uint32_t activeGeneration{};
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 // Require a valid owned controller and explicit empty-hand evidence,
 // not merely a failed weapon lookup during loading or a weapon swap.
 if(!readField(p.weapon,vt)||vt!=base+gameRva(0x28fa708,0x2a47f90)||!readField(p.weapon+0x108,owner)||owner!=p.player||
    !readField(p.player+gameRva(0x1b90,0x1df0),control)||!control||
    (lostLegacy()&&(!readField(control,vt)||vt!=base+0x2a46778||!readField(control+0x10,owner)||owner!=p.player))||
    !readField(control+0x30,node)||
    !readField(control+0x38,activeGeneration)||activeControllerWeapon(p))return false;
 if(!node&&!activeGeneration)return true;
 if(!node||!activeGeneration)return false;
 // An unarmed scene can keep a live ProcessWeaponBase placeholder in the
 // process controller. It is NOT the inventory ProcessWeapon (294a9e8).
 // The observed empty controller is state0 with both inventory slots empty.
 // Qualify all of these facts; a failed/stale weapon lookup is still not
 // enough to grant cosmetic fingers during a pickup/swap or prop interaction.
 uintptr_t object{},objectVtable{},slots[2]{};uint32_t objectGeneration{},mode{},slotGenerations[2]{};
 if(!readField(node+8,object)||!object||!readField(object,objectVtable)||objectVtable!=base+gameRva(0x2949130,0x2a9a630)||
    !readField(object+0xbc,objectGeneration)||objectGeneration!=activeGeneration||
    !readField(p.weapon+0x134,mode)||mode!=0)return false;
 for(unsigned i=0;i<2;++i){
  if(!readField(p.weapon+0x148+16*i,slots[i])||!readField(p.weapon+0x150+16*i,slotGenerations[i])||
     (slots[i]&&slotGenerations[i]))return false;
 }
 return true;
}
bool u4PortraitInteraction(const NativePlayerSample& p){
 const auto room=portraitRoomAt(gameBinary()==GameBinary::ThiefsEnd,p.rootValid,p.root);
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 return portraitTaskActive(room,base+0x6985830,[](uintptr_t at,auto& value){return readField(at,value);});
}
bool u4KeycardInteraction(const NativePlayerSample& p){
 return keycardInteractionArea(p.rootValid,p.root,[&]{
  uintptr_t mesh{},records{};uint32_t count{};
  if(!p.player||!readField(p.player+0x198,mesh)||!mesh||!readField(mesh+8,records)||!records||
     !readField(mesh+0x14,count)||count>128)return false;
  for(unsigned i=0;i<count;++i){uint32_t id{};
   if(readField(records+i*0x250+0x18,id)&&id==0x988a1d84)return true; // hero-auction
  }
  return false;
 });
}
NativeHandMode nativeHandMode(const NativePlayerSample& p){
 const std::string_view state(p.state);
 if(state!=".?AVGunMove@Player@@"&&state!=".?AVScript@Player@@")return NativeHandMode::None;
 // Empty-handed native focus/reach (the observed stealing preparation).
 // Armed GunMove remains controller-driven, with firearm auto-aim disabled.
 if(state==".?AVGunMove@Player@@"){
  if(!lostLegacy()&&!u4PortraitInteraction(p)&&!u4KeycardInteraction(p))return NativeHandMode::None;
  return unarmedControllerHands(p)?NativeHandMode::Reach:NativeHandMode::None;
 }
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 auto handle=[](uintptr_t address){NativeObjectIdentity id{};
  return readField(address,id.handle)&&readField(address+8,id.generation)?
   resolveNativeIdentity(id,[](uintptr_t a,auto& value){return readField(a,value);}):uintptr_t{};};
 uintptr_t full{},vt{},actions{},sentinel{},task{},owner{};uint32_t stage{},type{};
 // An allocated process survives after the action. Only the CURRENT live
 // full-body task in Script can own the hands; never latch by player address.
 if(!readField(p.player+gameRva(0x1c10,0x1e70),full)||!full||!readField(full,vt)||vt!=base+gameRva(0x28edfb0,0x2a3b608)||handle(full+0x10)!=p.player||
    !readField(full+0x250,vt)||vt!=base+gameRva(0x28ee050,0x2a3b5d8)||!readField(full+0x358,owner)||owner!=p.player||
    !readField(full+0x360,actions)||!readField(actions+0x120,sentinel)||!readField(sentinel,task)||task==sentinel||
    !readField(task+0x28,owner)||owner!=full+0x250||!readField(task+0x18,stage)||stage<1||stage>3||
    !readField(task+0x1c,type)||type!=0)return NativeHandMode::None;
 const auto process=handle(full+0x38);
 if(!process)return NativeHandMode::None;
 const bool ladder=lostLegacy()&&legacyLadderTrack(base,process,[](uintptr_t a,auto& v){return readField(a,v);});
 uintptr_t current{};
 if(handle(full+0x38)!=process||!readField(sentinel,current)||current!=task)return NativeHandMode::None;
 if(ladder)return NativeHandMode::Ladder;
 return unarmedControllerHands(p)?NativeHandMode::Reach:NativeHandMode::None;
}


}
