// Exercises the actual native eligibility reader against local memory fixtures.
#include "finger_gesture.hpp"
#include "native_hand_action.hpp"
#include "combat_control.hpp"
#include <Windows.h>
#include <array>
#include <cstring>
#include <cstdio>
#include <stdexcept>
namespace thief {
uintptr_t mockWeapon{};bool mockRightAttached=true,mockSupport{};
bool mockAmmoReserved{},mockAmmoCarrying{};
bool manualReloadReserved(const NativePlayerSample&){return mockAmmoReserved;}
bool manualReloadCarrying(const NativePlayerSample&){return mockAmmoCarrying;}
bool manualCockingReserved(const NativePlayerSample&){return false;}
bool manualCockingHeld(const NativePlayerSample&){return false;}
float manualReloadGripCurl(const NativePlayerSample&){return .75f;}
uintptr_t activeControllerWeapon(const NativePlayerSample&){return mockWeapon;}
bool controllerWeaponPrimaryAttached(const NativePlayerSample&,uintptr_t){return mockRightAttached;}
bool twoHandAim(const NativePlayerSample&,const circle::motor::hands::Snapshot&){return mockSupport;}
}
namespace circle::motor::hands {Snapshot fixture;Snapshot latest(){return fixture;}}
namespace thief::hands {circle::motor::hands::Snapshot visualLatest(){return circle::motor::hands::latest();}}
void require(bool value,const char* text){if(!value)throw std::runtime_error(text);}
int main(){try{
 std::array<unsigned char,0x1e20> actor{};
 std::array<unsigned char,0x400> controller{};
 std::array<unsigned char,0x40> process{};
 std::array<unsigned char,0xc0> object{};
 std::array<uintptr_t,2> node{};
 auto put=[](auto& bytes,size_t offset,const auto& value){memcpy(reinterpret_cast<unsigned char*>(bytes.data())+offset,&value,sizeof(value));};
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 thief::NativePlayerSample p;p.player=uintptr_t(actor.data());p.weapon=uintptr_t(controller.data());
 p.body=thief::BodyContext::OnFoot;strcpy_s(p.state,".?AVMove@Player@@");
 put(controller,0,base+0x28fa708);put(controller,0x108,p.player);put(actor,0x1b90,uintptr_t(process.data()));
 require(thief::unarmedFingerGesture(p),"explicit empty process handle permits free hands");
 p.handle=0x1234;p.generation=7;
 auto& input=circle::motor::hands::fixture;input.focused=true;input.tick=GetTickCount64();input.session=1;input.bindingsEpoch=1;
 for(auto& h:input.hands){h.tracked=true;h.squeeze=1;h.thumbRest=true;}
 thief::updateFingerGesture(p,input,{true,true},true,input.tick);
 require(thief::fingerGesture(p).active[0],"finger pose published for current actor");
 std::array<unsigned char,0x1d0> lightCtl{};
 std::array<unsigned char,0x680> torch{};
 std::array<uintptr_t,2> torchNode{0,uintptr_t(torch.data())},locators{};
 std::array<unsigned char,48> entry{};
 put(actor,0x1d90,uintptr_t(lightCtl.data()));put(lightCtl,0,base+0x28d6998);put(lightCtl,8,p.player);
 put(lightCtl,0x1b8,uintptr_t(torchNode.data()));put(lightCtl,0x1c0,17u);
 put(torch,0,base+0x27d9900);put(torch,0xbc,17u);put(torch,0x4c0,p.handle);put(torch,0x4c8,p.generation);
 put(actor,0x1e0,uintptr_t(locators.data()));put(locators,4,1u);put(locators,8,uintptr_t(entry.data()));put(entry,32,0xe446a2ceu);
 require(!thief::fingerGesture(p).active[0]&&thief::fingerGesture(p).active[1],"only the hand holding the flame torch retains its native grip");
 put(torch,0,base+0x28795f0);
 require(!thief::fingerGesture(p).active[0],"native Torch and scripted SimpleAttachable use the same left-hand slot");
 put(entry,32,0x9706055eu);
 require(thief::fingerGesture(p).active[0],"stowing the torch releases the left hand");
 put(entry,32,0xe446a2ceu);put(torch,0xbc,18u);
 require(thief::fingerGesture(p).active[0],"recycled torch cannot retain finger ownership");
 auto movedActor=actor;const auto oldPlayer=p.player;p.player=uintptr_t(movedActor.data());put(controller,0x108,p.player);
 require(thief::fingerGesture(p).active[0],"published finger pose survives actor relocation before next input poll");
 for(auto& h:input.hands)h.trigger=1;
 thief::updateFingerGesture(p,input,{true,true},true,input.tick);
 require(thief::fingerGesture(p).extension[0]>.9f,"armed thumb-rest gesture survives relocation without resetting trigger gate");
 ++p.generation;require(!thief::fingerGesture(p).active[0],"reused actor handle cannot inherit finger pose");--p.generation;
 // Skin upload can see contact entry before the next input poll. A fresh
 // old free-hand sample must not overwrite the new native hold pose.
 for(const char* state:{".?AVEdge@Player@@",".?AVFreeRope@Player@@",".?AVWallRope@Player@@"}){
  strcpy_s(p.state,state);p.body=thief::classifyNativeBody(state);
  require(!thief::fingerGesture(p).active[0],"live contact immediately rejects prior input gesture");
 }
 strcpy_s(p.state,".?AVMove@Player@@");p.body=thief::BodyContext::OnFoot;
 require(thief::fingerGesture(p).active[0],"fresh empty-hand curl is independent of per-frame arm solve flags");
 p.player=oldPlayer;put(controller,0x108,p.player);
 strcpy_s(p.state,".?AVGunMove@Player@@");p.body=thief::BodyContext::GunMove;
 require(thief::nativeHandAction(p)&&thief::unarmedControllerHands(p),"unarmed GunMove uses native hands while retaining empty-hand LT evidence");
 require(!thief::fingerGesture(p).active[0]&&!thief::unarmedFingerGesture(p),"native reach immediately rejects buffered curl before the next input poll");
 thief::updateFingerGesture(p,input,{true,true},true,input.tick);
 require(!thief::fingerGesture(p).active[0],"native reach cannot publish a cosmetic hand pose");
 put(actor,0x1b28,p.weapon);auto minimal=p;minimal.weapon=0;
 require(thief::nativeHandAction(minimal),"minimal locomotion observer recognizes owned native hands");
 thief::mockWeapon=1;require(!thief::nativeHandAction(p),"armed GunMove keeps controller arms and firearm aim policy");thief::mockWeapon=0;
 // Real local memory graph, including current task, owner and generations.
 std::array<unsigned char,0x380> full{};std::array<unsigned char,0x130> actions{},scriptProcess{};
 std::array<unsigned char,0x50> task{};std::array<uintptr_t,2> actorNode{},scriptNode{},sentinel{};
 auto ptr=[](auto& a){return uintptr_t(a.data());};
 actorNode[1]=p.player;scriptNode[1]=ptr(scriptProcess);sentinel[0]=ptr(task);
 put(actor,0xbc,uint32_t(7));put(actor,0x1c10,ptr(full));put(full,0,base+0x28edfb0);
 put(full,0x10,ptr(actorNode));put(full,0x18,uint32_t(7));put(full,0x250,base+0x28ee050);
 put(full,0x358,p.player);put(full,0x360,ptr(actions));put(actions,0x120,ptr(sentinel));
 put(task,0x28,ptr(full)+0x250);put(task,0x18,uint32_t(1));put(task,0x1c,uint32_t(0));
 put(full,0x38,ptr(scriptNode));put(full,0x40,uint32_t(19));put(scriptProcess,0,base+0x2a34b28);put(scriptProcess,0xbc,uint32_t(19));
 strcpy_s(p.state,".?AVScript@Player@@");p.body=thief::BodyContext::ScriptedAction;
 require(thief::nativeHandAction(p)&&thief::unarmedControllerHands(p),"active full-body Script owns hands without losing LT evidence");
 for(uint32_t stage:{0u,4u}){put(task,0x18,stage);require(!thief::nativeHandAction(p),"inactive task cannot acquire native hands");}put(task,0x18,uint32_t(1));
 put(task,0x28,ptr(full));require(!thief::nativeHandAction(p),"other component's task rejected");put(task,0x28,ptr(full)+0x250);
 put(scriptProcess,0xbc,uint32_t(20));require(!thief::nativeHandAction(p),"stale script generation rejected");put(scriptProcess,0xbc,uint32_t(19));
 put(actor,0xbc,uint32_t(8));require(!thief::nativeHandAction(p),"stale actor generation rejected");put(actor,0xbc,uint32_t(7));
 strcpy_s(p.state,".?AVMove@Player@@");p.body=thief::BodyContext::OnFoot;
 require(!thief::nativeHandAction(p)&&thief::unarmedFingerGesture(p),"stale allocated script never steals ordinary free hands");

 node[1]=uintptr_t(object.data());put(process,0x30,uintptr_t(node.data()));put(process,0x38,uint32_t(17));
 put(object,0,base+0x2949130);put(object,0xbc,uint32_t(17));
 require(thief::unarmedFingerGesture(p),"live unarmed ProcessWeaponBase placeholder with empty inventory permits gestures");
 put(object,0xbc,uint32_t(18));require(!thief::unarmedFingerGesture(p),"stale placeholder fails closed");put(object,0xbc,uint32_t(17));
 put(object,0,base+0x294a9e8);require(!thief::unarmedFingerGesture(p),"real weapon class never mistaken for empty placeholder");put(object,0,base+0x2949130);
 put(controller,0x148,uintptr_t(node.data()));put(controller,0x150,uint32_t(17));
 require(!thief::unarmedFingerGesture(p),"allocated inventory weapon blocks placeholder exception");
 put(controller,0x148,uintptr_t(0));put(controller,0x150,uint32_t(0));
 for(uint32_t mode:{1u,2u,3u,4u}){put(controller,0x134,mode);require(!thief::unarmedFingerGesture(p),"draw/aim/swap states retain authored fingers");}put(controller,0x134,uint32_t(0));
 thief::mockWeapon=1;require(!thief::unarmedFingerGesture(p),"active owned weapon never becomes globally unarmed");
 put(controller,0x134,uint32_t(2));put(controller,0x384,uint32_t(1));
 auto step=[&]{input.tick=GetTickCount64();thief::updateFingerGesture(p,input,{true,true},true,input.tick);return thief::fingerGesture(p);};
 input.hands[0].trigger=0;input.hands[1].trigger=0;step();
 input.hands[0].trigger=1;auto pose=step();
 require(pose.active[0]&&pose.extension[0]==1&&!pose.active[1],"armed right-hand weapon leaves left middle gesture available only");
 for(uint32_t mode:{2u,3u,4u}){put(controller,0x134,mode);pose=step();require(pose.active[0]&&!pose.active[1],"one-handed idle/reload/aim retains free offhand");}
 thief::mockSupport=true;
 thief::mockAmmoReserved=thief::mockAmmoCarrying=true;
 pose=step();require(pose.active[0]&&pose.curl[0]==.75f&&!pose.extension[0],"carried ammo owns its geometry-fitted offhand, never a middle finger or support pose");
 thief::mockAmmoCarrying=false;pose=step();require(!pose.active[0],"inserted ammo reserves grip without leaving its cosmetic hand pose");
 thief::mockAmmoReserved=false;
 require(!thief::fingerGesture(p).active[0],"support acquired after input poll immediately rejects stale gesture at upload");
 pose=step();require(!pose.active[0]&&!pose.active[1],"latched support owns both weapon hands");
 thief::mockSupport=false;pose=step();require(pose.active[0]&&!pose.extension[0],"support release allows fist but cannot inherit held gesture trigger");
 input.hands[0].trigger=0;step();input.hands[0].trigger=1;
 require(step().extension[0]==1,"fresh trigger reactivates middle gesture after support release");
 thief::mockRightAttached=false;require(!thief::fingerGesture(p).active[0],"left/holstered attachment cannot receive free-left fingers");thief::mockRightAttached=true;
 for(uint32_t mode:{0u,1u,5u,7u}){put(controller,0x134,mode);require(!thief::fingerGesture(p).active[0],"swap/pickup transition keeps authored fingers");}
 put(controller,0x134,uint32_t(2));put(controller,0x384,uint32_t(0));require(!thief::fingerGesture(p).active[0],"native left-handed transition remains protected");put(controller,0x384,uint32_t(1));
 thief::mockWeapon=0;require(!thief::fingerGesture(p).active[0],"failed weapon lookup is not empty-hand evidence");
 put(controller,0x134,uint32_t(0));
 for(const char* state:{".?AVEdge@Player@@",".?AVFreeRope@Player@@",".?AVWallRope@Player@@"}){
  strcpy_s(p.state,state);p.body=thief::classifyNativeBody(state);require(!thief::unarmedFingerGesture(p),"native contact hands remain protected");
 }
 puts("Native finger ownership: empty/armed offhand, support takeover/release, reload, weapon transitions, stale handles and contact exclusions passed.");return 0;
}catch(const std::exception& e){printf("Finger ownership failed: %s\n",e.what());return 1;}}
