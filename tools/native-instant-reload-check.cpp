// Executes the ORIGINAL ProcessWeapon::Reload machine code in an isolated
// private fixture. Native capacity/reserve virtual calls have fixture objects;
// no game process is opened and no reload animation/action system is present.
#include <Windows.h>
#include <array>
#include <vector>
#include <fstream>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <stdexcept>
#include "manual_reload_gate.hpp"
#include "manual_magazine_visibility.hpp"
#include "manual_reload_policy.hpp"
#include <safetyhook.hpp>
void require(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
template<class T>void put(void* p,size_t off,T value){memcpy((char*)p+off,&value,sizeof(value));}
int capacity=30;
int getCapacity(uintptr_t){return capacity;}
int getReserve(uintptr_t p){return *reinterpret_cast<short*>(p+0x8c2);}
bool noInfinite(uintptr_t){return false;}
uintptr_t gateBase{};bool manualOption{},supportedMagazine{true};unsigned category{1};std::string_view weaponName="ak-assault-rifle";
thread_local thief::ManualReloadPermit gatePermit;safetyhook::InlineHook* gateHook{},*roundHook{};
auto read=[](uintptr_t at,auto& value){SIZE_T done{};return ReadProcessMemory(GetCurrentProcess(),(void*)at,&value,sizeof(value),&done)&&done==sizeof(value);};
void guarded(uintptr_t weapon,int index,safetyhook::InlineHook* original){
 const auto owner=thief::inventoryReloadOwner(gateBase,weapon,read,index);
 const auto table=*reinterpret_cast<const uintptr_t*>(weapon);
 const auto type=*reinterpret_cast<const uint32_t*>(weapon+0x820);
 const bool supported=table==gateBase+thief::rpgWeaponVtableRva?thief::manualReloadRpg(gateBase,table,type):thief::manualReloadCategory(category,weaponName);
 if(manualOption&&supportedMagazine&&owner.valid()&&supported&&!gatePermit.allows(owner))return;
 original->call<void>(weapon,index);
}
void guardedReload(uintptr_t weapon,int index){guarded(weapon,index,gateHook);}
void guardedRound(uintptr_t weapon,int index){guarded(weapon,index,roundHook);}
int main(){try{
 std::ifstream f("research/native-magazine/native-instant-reload.bin",std::ios::binary);
 std::vector<char> code((std::istreambuf_iterator<char>(f)),{});require(code.size()==0x23e,"native function fixture size");
 auto* image=(unsigned char*)VirtualAlloc(nullptr,0x3d50000,MEM_RESERVE,PAGE_READWRITE);require(image,"reserve private native address space");
 for(size_t rva:{0x1451000u,0x142e000u,0x3d4c000u,0x3644000u,0x3c6a000u,0x2eff000u})require(VirtualAlloc(image+rva,4096,MEM_COMMIT,PAGE_READWRITE),"commit native fixture page");
 memcpy(image+0x14512b0,code.data(),code.size());
 std::ifstream sf("research/reload-r110/native-single-round-reload.bin",std::ios::binary);
 std::vector<char> single((std::istreambuf_iterator<char>(sf)),{});require(single.size()==0x201,"native single-round fixture size");
 memcpy(image+0x14514f0,single.data(),single.size());
 // Art lookup absent in fixture: takes the native ordinary-bullet branch.
 // All ammunition arithmetic below is unmodified code from the executable.
 const unsigned char emptyLookup[]{0x48,0x31,0xc0,0xc3};memcpy(image+0x142e0f0,emptyLookup,sizeof(emptyLookup));
 DWORD old{};require(VirtualProtect(image+0x1451000,4096,PAGE_EXECUTE_READ,&old)&&VirtualProtect(image+0x142e000,4096,PAGE_EXECUTE_READ,&old),"protect native fixture executable");
 FlushInstructionCache(GetCurrentProcess(),image,0x3d50000);
 auto complete=reinterpret_cast<void(*)(void*,int)>(image+0x14512b0);
 std::array<uintptr_t,0xb00/8> weaponVt{},playerVt{};weaponVt[0x7f8/8]=(uintptr_t)getCapacity;weaponVt[0x800/8]=(uintptr_t)getReserve;playerVt[0xae8/8]=(uintptr_t)noInfinite;
 std::array<unsigned char,0xb00> weapon{};std::array<unsigned char,0x2000> actor{};std::array<unsigned char,0x5000> gameSettings{};
 std::array<uintptr_t,2> node{0,(uintptr_t)actor.data()};put(actor.data(),0,(uintptr_t)playerVt.data());put(actor.data(),0xbc,17u);
 put(image,0x3644750,(uintptr_t)gameSettings.data());
 put(image,0x3d4c4e0+2*16,(uintptr_t)node.data());put(image,0x3d4c4e0+2*16+8,17u);
 unsigned cases{};
 for(int cap:{1,6,8,30,100})for(int clip:{0,1,5})for(int reserve:{0,1,3,32,200}){
  if(clip>cap)continue;capacity=cap;weapon.fill(0x55);put(weapon.data(),0,(uintptr_t)weaponVt.data());put(weapon.data(),0x8c0,short(clip));put(weapon.data(),0x8c2,short(reserve));weapon[0xab0]=0;
  auto before=weapon;const int transferred=std::min(reserve,cap-clip);complete(weapon.data(),2);
  require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==clip+transferred,"instant native clip equals available capacity");
  require(*reinterpret_cast<short*>(weapon.data()+0x8c2)==reserve-transferred,"instant native reserve correctly deducted");
  require(weapon[0x8c8]==1&&actor[0x72]==1,"native HUD/save dirty markers retained");
  for(unsigned i=0;i<weapon.size();++i)if(i<0x8c0||i>0x8c3&&i!=0x8c8)require(weapon[i]==before[i],"completion does not change weapon animation/attachment state");++cases;
 }
 capacity=30;weapon.fill(0);put(weapon.data(),0,(uintptr_t)weaponVt.data());put(weapon.data(),0x8c0,short(4));image[0x2effd66]=1;
 complete(weapon.data(),2);require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==30&&getReserve((uintptr_t)weapon.data())==0,"native infinite reserve retained");
 // R055 exposes the game's persistent Infinite Ammo switch independently of
 // its existing script-owned this-frame switch. Prove both refill an empty
 // reserve without changing it, and disabling restores normal subtraction.
 image[0x2effd66]=0;image[0x2effd65]=1;put(weapon.data(),0x8c0,short(0));
 complete(weapon.data(),2);require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==30&&getReserve((uintptr_t)weapon.data())==0,"persistent Infinite Ammo works from empty reserve");
 image[0x2effd65]=0;put(weapon.data(),0x8c0,short(0));put(weapon.data(),0x8c2,short(5));
 complete(weapon.data(),2);require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==5&&getReserve((uintptr_t)weapon.data())==0,"disable Infinite Ammo restores finite reserve");
 // Install a real trampoline over the exact native completion fixture. Test
 // both inventory slots independently of active prop/mode/attachment state.
 gateBase=uintptr_t(image);
 require(VirtualAlloc(image+0x294a000,8192,MEM_COMMIT,PAGE_READWRITE),"native weapon vtable pages");
 memcpy(image+0x294a9e8,weaponVt.data(),sizeof(weaponVt));put(weapon.data(),0,gateBase+0x294a9e8);
 std::array<unsigned char,0x400> control{};put(control.data(),0,gateBase+0x28fa708);put(control.data(),0x108,uintptr_t(actor.data()));
 put(actor.data(),0x1b28,uintptr_t(control.data()));put(actor.data(),0xa8,uintptr_t(node.data()));
 std::array<uintptr_t,2> gunNode{0,uintptr_t(weapon.data())};put(weapon.data(),0xa8,uintptr_t(gunNode.data()));put(weapon.data(),0xbc,29u);
 auto owner=[&](int index=-1){return thief::inventoryReloadOwner(gateBase,uintptr_t(weapon.data()),read,index);};
 auto hook=safetyhook::create_inline((void*)complete,(void*)guardedReload,safetyhook::InlineHook::StartDisabled);gateHook=&hook;
 const auto one=reinterpret_cast<void(*)(void*,int)>(image+0x14514f0);
 auto shellHook=safetyhook::create_inline((void*)one,(void*)guardedRound,safetyhook::InlineHook::StartDisabled);roundHook=&shellHook;
 require(bool(hook)&&bool(hook.enable())&&bool(shellHook)&&bool(shellHook.enable()),"both actual native reload prologues accept trampolines");manualOption=true;
 unsigned guarded{};
 for(int slot:{0,1})for(unsigned mode:{0u,1u,2u,3u,4u,5u,6u,7u})for(short clip:{short(0),short(1),short(29)}){
  put(control.data(),0x148,uintptr_t(0));put(control.data(),0x158,uintptr_t(0));
  put(control.data(),0x148+slot*16,uintptr_t(gunNode.data()));put(control.data(),0x150+slot*16,29u);put(control.data(),0x134,mode);
  put(weapon.data(),0x4c0,uintptr_t(0)); // stowed/detached; still in player's inventory
  require(owner().valid()&&owner(2).valid()&&!owner(1).valid(),"registered ownership covers holstered guns and checks caller player index");
  put(weapon.data(),0x8c0,clip);put(weapon.data(),0x8c2,short(50));const auto before=weapon;
  complete(weapon.data(),2);require(weapon==before,"blocked reload changes no clip, reserve, flags or weapon fields");++guarded;
  one(weapon.data(),2);require(weapon==before,"blocked single-round reload changes no native fields");
  const auto id=owner();gatePermit={id.player,id.weapon};complete(weapon.data(),2);gatePermit={};
  require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==30&&getReserve(uintptr_t(weapon.data()))==50-(30-clip),"only explicit exact-weapon insertion transfers native ammo");
 }
 category=1;
 // RPG overrides delegate to the same native ammo transfers verified above.
 // Replay the RPG's actual inventory class and capacity through those transfers.
 require(VirtualAlloc(image+0x2946000,8192,MEM_COMMIT,PAGE_READWRITE),"RPG fixture vtable");
 memcpy(image+thief::rpgWeaponVtableRva,weaponVt.data(),sizeof(weaponVt));
 put(weapon.data(),0,gateBase+thief::rpgWeaponVtableRva);put(weapon.data(),0x820,0x7525aa5cu);
 capacity=1;put(weapon.data(),0x8c0,short(0));put(weapon.data(),0x8c2,short(2));
 const auto rpgOwner=owner(2);require(rpgOwner.valid(),"player-owned RPG recognized");
 const auto emptyRpg=weapon;complete(weapon.data(),2);one(weapon.data(),2);
 require(weapon==emptyRpg,"automatic RPG reload preserves empty clip and reserve");
 thief::ManualReloadPolicy rpgPolicy;thief::ManualReloadKey rpgKey{{rpgOwner.player,1},rpgOwner.weapon,1,1};
 rpgPolicy.controls(rpgKey,true,false,false,true,100);
 require(rpgPolicy.controls(rpgKey,true,true,true,true,110),"RPG shoulder pickup");
 rpgPolicy.controls(rpgKey,true,false,false,true,120);
 require(!rpgPolicy.dispatch(130,false,true)&&weapon==emptyRpg,"cancelled pickup consumes nothing");
 require(rpgPolicy.controls(rpgKey,true,true,true,true,140),"fresh RPG pickup after cancellation");
 rpgPolicy.contact(false,150);rpgPolicy.contact(true,160);
 require(rpgPolicy.dispatch(170,false,true),"manual RPG gesture completes");
 gatePermit={rpgOwner.player,rpgOwner.weapon};complete(weapon.data(),2);gatePermit={};rpgPolicy.accepted(true);
 require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==1&&getReserve(uintptr_t(weapon.data()))==1&&!rpgPolicy.dispatch(400,false,true),"exactly one RPG round consumed per gesture");
 put(weapon.data(),0x8c0,short(0));manualOption=false;complete(weapon.data(),2);manualOption=true;
 require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==1&&getReserve(uintptr_t(weapon.data()))==0,"automatic RPG reload still works with option off");
 require(!thief::manualReloadRpg(gateBase,gateBase+thief::rpgWeaponVtableRva,0)&&!thief::manualReloadRpg(gateBase,gateBase+0x294a9e8,0x7525aa5c),"RPG profile requires both class and type");
 put(weapon.data(),0,gateBase+0x294a9e8);capacity=30;
 puts("RPG inventory ownership, empty hold, cancelled pickup, one transfer and option-off passed.");
 for(auto name:{"ruger-scoped-rifle","m14-sniper-rifle","rpa-bolt-sniper-rifle","ruger-semiauto-rifle"})for(short reserve:{short(0),short(3)}){
  weaponName=name;
  const auto item=thief::rifleReloadItem(name,false);
  require(item==thief::ManualReloadItem::Magazine,"clip-fed scoped rifle takes a magazine");
  put(weapon.data(),0x8c0,short(23));put(weapon.data(),0x8c2,reserve);
  const auto before=weapon;
  complete(weapon.data(),2);one(weapon.data(),2);
  require(weapon==before,"scoped rifle waits for manual insertion");
  const auto id=owner();gatePermit={id.player,id.weapon};
  reinterpret_cast<void(*)(void*,int)>(image+thief::manualReloadCompletionRva(item))(weapon.data(),2);gatePermit={};
  require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==23+reserve&&getReserve(uintptr_t(weapon.data()))==0,"manual magazine transfers only the available reserve");
 }
 for(auto name:{"winchester-1866-lever-rifle","sniper-rifle-bolt","musket"}){
  weaponName=name;const auto item=thief::rifleReloadItem(name,weaponName=="winchester-1866-lever-rifle");
  require(item==thief::ManualReloadItem::RifleRound,"internal-feed rifle takes a single round");
  const auto id=owner();thief::ManualReloadPolicy policy;
  const thief::ManualReloadKey key{{id.player,1},id.weapon,1,1};uint64_t now=100;
  put(weapon.data(),0x8c0,short(0));put(weapon.data(),0x8c2,short(3));
  for(short clip=0;clip<3;++clip){
   complete(weapon.data(),2);one(weapon.data(),2);
   require(getReserve(uintptr_t(weapon.data()))==3-clip,"automatic completion blocked between pickups");
   policy.controls(key,true,false,false,true,++now);
   require(policy.controls(key,true,true,true,true,++now),"fresh shoulder grab picks up one round");
   policy.contact(false,++now);policy.contact(true,++now);
   require(policy.dispatch(++now,false,true),"one round reached the weapon");
   gatePermit={id.player,id.weapon};
   reinterpret_cast<void(*)(void*,int)>(image+thief::manualReloadCompletionRva(item))(weapon.data(),2);gatePermit={};
   require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==clip+1&&getReserve(uintptr_t(weapon.data()))==2-clip,"one insertion transfers exactly one round");
   policy.accepted(true);
   require(!policy.controls(key,true,true,true,true,++now)&&!policy.dispatch(++now,false,true),"holding grip cannot transfer a second round");
  }
  const auto insert=reinterpret_cast<void(*)(void*,int)>(image+thief::manualReloadCompletionRva(item));
  gatePermit={id.player,id.weapon};insert(weapon.data(),2);
  require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==3&&getReserve(uintptr_t(weapon.data()))==0,"empty reserve cannot supply a round");
  image[0x2effd65]=1;insert(weapon.data(),2);image[0x2effd65]=0;
  require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==4&&getReserve(uintptr_t(weapon.data()))==0,"infinite ammo still supplies one per insertion");
  put(weapon.data(),0x8c0,short(capacity));put(weapon.data(),0x8c2,short(1));insert(weapon.data(),2);gatePermit={};
  require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==capacity&&getReserve(uintptr_t(weapon.data()))==1,"a full rifle cannot consume a spare round");
 }
 for(auto name:{"shotgun","shotgun-upgrade","saiga-shotgun","shotgun-pistol","pistol-sniper-1shot"}){
  weaponName=name;category=std::string_view(name).find("shotgun")!=std::string_view::npos?2:1;
  if(weaponName=="shotgun-pistol"||weaponName=="pistol-sniper-1shot")category=0;
  put(weapon.data(),0x8c0,short(1));put(weapon.data(),0x8c2,short(50));complete(weapon.data(),2);
  require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==30,"shotguns/snipers preserve full native reload");
  put(weapon.data(),0x8c0,short(1));put(weapon.data(),0x8c2,short(50));one(weapon.data(),2);
  require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==2&&getReserve(uintptr_t(weapon.data()))==49,"shotguns/snipers also retain native single-round reload");
 }
 weaponName="ak-assault-rifle";category=1;
 auto resetAmmo=[&]{put(weapon.data(),0x8c0,short(1));put(weapon.data(),0x8c2,short(50));};
 manualOption=false;resetAmmo();complete(weapon.data(),2);require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==30,"manual reload disabled preserves native completion");manualOption=true;
 supportedMagazine=false;resetAmmo();complete(weapon.data(),2);require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==30,"unsupported geometry retains native fallback");supportedMagazine=true;
 // Redraw an empty weapon. Exercise the equipped gate, actual native ammo
 // transfer and visibility policy together, including a failed restore read.
 const auto switched=owner();thief::ManualMagazineVisibility vis;bool readable=true;
 auto inspect=[&](auto w,auto a,unsigned char& flags){if(!readable||w!=switched.weapon||a!=switched.player)return false;flags=weapon[0xab0];return true;};
 auto event=[&](auto,uint32_t e){if(e==thief::hideMagazineEvent)weapon[0xab0]|=2;else weapon[0xab0]&=~2u;return true;};
 auto retire=[](auto){return false;};
 for(bool ready:{false,true}){
  put(weapon.data(),0x8c0,short(0));put(weapon.data(),0x8c2,short(7));weapon[0xab0]=0;
  vis.update(switched.weapon,switched.player,true,inspect,event,retire);
  require(weapon[0xab0]&2,"empty magazine hidden before switch");
  readable=false;vis.update({},switched.player,false,inspect,event,retire);
  supportedMagazine=thief::manualEquippedReloadGate(switched,switched.player,switched.weapon,ready);
  complete(weapon.data(),2);
  if(ready){
   require(getReserve(uintptr_t(weapon.data()))==7,"ready rig waits for manual insertion");
   thief::ManualReloadPolicy policy;thief::ManualReloadKey key{{switched.player,1},switched.weapon,1,1};
   policy.controls(key,true,false,false,true,100);
   require(policy.controls(key,true,true,true,true,110),"fresh grip after switch");
   policy.contact(false,120);policy.contact(true,130);require(policy.dispatch(140,false,true),"insert after switch");
   gatePermit={switched.player,switched.weapon};complete(weapon.data(),2);gatePermit={};
   policy.accepted(*reinterpret_cast<short*>(weapon.data()+0x8c0)>0);
   require(!policy.visible(),"manual ticket consumed");
  }
  require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==7&&getReserve(uintptr_t(weapon.data()))==0,"redraw transfers seven rounds exactly once");
  readable=true;vis.update(switched.weapon,switched.player,false,inspect,event,retire);
  require(!(weapon[0xab0]&2)&&vis.pending.empty(),"refilled magazine visible after retry");
 }
 puts("Redraw + streaming fallback and manual insertion: seven rounds transferred once, magazine visible after retry.");
 const auto validOwner=owner();gatePermit={validOwner.player,{validOwner.weapon.handle,validOwner.weapon.generation+1}};resetAmmo();complete(weapon.data(),2);
 require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==1,"wrong-generation insertion permit cannot bypass gate");gatePermit={};
 put(control.data(),0x158,uintptr_t(0));resetAmmo();complete(weapon.data(),2);require(*reinterpret_cast<short*>(weapon.data()+0x8c0)==30,"NPC/dropped weapon without inventory membership remains native");
 put(control.data(),0x158,uintptr_t(gunNode.data()));put(weapon.data(),0xbc,30u);require(!owner().valid(),"recycled weapon identity rejected");put(weapon.data(),0xbc,29u);
 put(actor.data(),0xbc,18u);require(!owner().valid(),"recycled registered player rejected");put(actor.data(),0xbc,17u);
 require(!owner(-2).valid()&&!owner(4).valid(),"invalid native registry index rejected");
 require(bool(hook.disable())&&bool(shellHook.disable()),"native reload trampolines removed");hook.reset();shellHook.reset();
 VirtualFree(image,0,MEM_RELEASE);printf("Native reload: %u finite-reserve cases, %u inventory/mode/clip gates, scoped magazines and repeated single-round shoulder insertions passed.\n",cases,guarded);return 0;
}catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
