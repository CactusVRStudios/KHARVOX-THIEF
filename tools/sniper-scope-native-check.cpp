#include <Windows.h>
#include <safetyhook.hpp>
#include "sniper_scope.hpp"
#include <array>
#include <fstream>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>
namespace {
void require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
constexpr uintptr_t base=0x140000000;
std::array<unsigned char,0x1c00> player{},relocatedPlayer{};
std::array<unsigned char,0x400> control{},config{};
std::array<unsigned char,0x80> animation{};
std::array<unsigned char,0x900> weapon{},npc{},relocatedWeapon{};
std::array<uintptr_t,2> playerNode{},weaponNode{};
std::array<unsigned char,32> upgrade{};
void* configPtr=config.data();bool useUpgrade{},useVr{};
uintptr_t currentPlayer{};thief::NativeObjectIdentity owner;
std::array<safetyhook::InlineHook*,2> hooks{};
std::array<safetyhook::InlineHook*,2> visibilityHooks{};
std::array<unsigned char,0x6200> zoomCamera{};
std::array<unsigned char,0x40> mesh{};
std::array<unsigned char,0x500> groups{};
std::array<std::array<unsigned char,0x40>,5> drawables{};
std::array<unsigned char,0x20> locators{};
std::array<unsigned char,96> locatorEntries{};
using Visibility=void(*)(uintptr_t);
std::array<Visibility,2> nativeShow{};
bool visibilityContext{};
template<class T> void put(uintptr_t address,T value){memcpy((void*)address,&value,sizeof(value));}
template<class T> bool read(uintptr_t address,T& value){SIZE_T n{};return address&&ReadProcessMemory(GetCurrentProcess(),(void*)address,&value,sizeof(value),&n)&&n==sizeof(value);}
auto reader=[](uintptr_t at,auto& value){return read(at,value);};
void* getUpgrade(unsigned,const void*,unsigned){return useUpgrade?upgrade.data():nullptr;}
void* getDatabase(){return config.data();}
void** getConfig(void*,unsigned){return &configPtr;}
template<unsigned I> bool predicate(uintptr_t w){
 const bool native=hooks[I]->call<bool>(w);
 return native&&!(useVr&&thief::ownedScopeWeapon(base,owner,currentPlayer,w,reader));
}
std::vector<unsigned char> load(const char* path){std::ifstream f(path,std::ios::binary);require(bool(f),"native fixture missing");return {std::istreambuf_iterator<char>(f),{}};}
template<unsigned I> void visibility(uintptr_t candidate){
 const auto w=weaponNode[1];
 if(visibilityContext&&thief::ownedScopeMesh(base,owner,currentPlayer,w,
    (uintptr_t)zoomCamera.data(),candidate,reader)&&
    (hooks[0]->call<bool>(w)||hooks[1]->call<bool>(w))){nativeShow[I](candidate);return;}
 visibilityHooks[I]->call<void>(candidate);
}
void visibilityChecks(){
 auto* code=(unsigned char*)VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE);require(code,"visibility fixture allocation");
 const char* files[]{"01660490","016604f0","01660970","016609d0"};
 for(unsigned i=0;i<4;++i){const auto data=load((std::string("research/sniper-mask-r077/")+files[i]+".bin").c_str());require(data.size()==(i%2?0x60:0x5d),"original visibility method size");memcpy(code+i*0x100,data.data(),data.size());}
 FlushInstructionCache(GetCurrentProcess(),code,4096);
 nativeShow={reinterpret_cast<Visibility>(code+0x200),reinterpret_cast<Visibility>(code+0x300)};
 visibilityHooks[0]=new safetyhook::InlineHook(safetyhook::create_inline(code,(void*)visibility<0>));
 visibilityHooks[1]=new safetyhook::InlineHook(safetyhook::create_inline(code+0x100,(void*)visibility<1>));
 require(*visibilityHooks[0]&&*visibilityHooks[1],"native leaf hide hook trampolines");
 const auto w=weaponNode[1],m=(uintptr_t)mesh.data(),camera=(uintptr_t)zoomCamera.data();
 put(w+0x198,m);put(w+0x678,(unsigned char)1);
 put(currentPlayer+0x1e0,(uintptr_t)locators.data());put((uintptr_t)locators.data()+4,uint32_t(2));
 put((uintptr_t)locators.data()+8,(uintptr_t)locatorEntries.data());put((uintptr_t)locatorEntries.data()+48+32,uint32_t(0x61a48e01));
 put(camera,base+0x284acb0);put(camera+0x108,owner.handle);put(camera+0x110,owner.generation);
 put(m+8,(uintptr_t)groups.data());put(m+0x14,uint32_t(2));
 unsigned d{};
 for(unsigned g=0;g<2;++g){const auto group=(uintptr_t)groups.data()+g*0x250;const unsigned lods=g?2:3;put(group+0x242,(unsigned char)lods);
  for(unsigned l=0;l<lods;++l,++d){put(group+l*32,(uintptr_t)drawables[d].data());put(group+l*32+0x10,uintptr_t(d==4?0:1));}}
 const auto invoke=[&]{reinterpret_cast<Visibility>(code)(m);reinterpret_cast<Visibility>(code+0x100)(m);};
 auto reset=[&]{put(m+0x18,uint32_t(0x6));for(auto& draw:drawables)put((uintptr_t)draw.data()+0x18,uint32_t(0x1228a38));};
 auto check=[&](bool hidden){uint32_t flags{};read(m+0x18,flags);require(flags==(hidden?0x7:0x6),"preserve unrelated mesh flags");
  for(unsigned i=0;i<5;++i){read((uintptr_t)drawables[i].data()+0x18,flags);require(flags==(hidden&&i<4?0x1228af8:0x1228a38),"resident LOD exclusions only; preserve other drawable flags");}};
 useUpgrade=false;config[0x273]=0;config[0x274]=1;visibilityContext=false;
 reset();invoke();check(true); // baseline/Cinema/pass-through behavior
 visibilityContext=true;invoke();check(false); // repairs both already-latched exclusions
 reset();invoke();check(false); // repeated hide requests stay visible
 put((uintptr_t)locatorEntries.data()+48+32,uint32_t(0x12345678));reset();invoke();check(true); // holster
 put((uintptr_t)locatorEntries.data()+48+32,uint32_t(0x61a48e01));
 put(camera+0x110,uint32_t(owner.generation+1));reset();invoke();check(true); // stale camera target
 put(camera+0x110,owner.generation);put(camera,base+0x2846c60);reset();invoke();check(true); // no ADS
 put(camera,base+0x284acb0);config[0x274]=0;reset();invoke();check(true); // ordinary firearm
 config[0x274]=1;put(w+0x198,uintptr_t(0));reset();invoke();check(true); // stale watched mesh
 put(w+0x198,m);put(w+0xbc,uint32_t(24));reset();invoke();check(true);put(w+0xbc,uint32_t(23));
 reset();invoke();check(false); // reacquire after return to valid owned scope
 // Empty mesh must also execute both original leaf routines safely.
 put(m+0x14,uint32_t(0));invoke();put(m+0x14,uint32_t(2));
 for(auto* hook:visibilityHooks){require(bool(hook->disable()),"visibility hook teardown");delete hook;}
 VirtualFree(code,0,MEM_RELEASE);
 printf("Native visibility check passed: both hide/show methods, latched state, resident LODs, holster/camera/scope/generation/mesh guards and reacquisition.\n");
}
}
int main(){try{
 currentPlayer=(uintptr_t)player.data();const auto w=(uintptr_t)weapon.data();
 playerNode[1]=currentPlayer;weaponNode[1]=w;owner={(uintptr_t)playerNode.data(),17};
 put(currentPlayer+0xbc,uint32_t(17));put(w+0xbc,uint32_t(23));put(w,base+0x294a9e8);
 put(currentPlayer+0x1b28,(uintptr_t)control.data());put(currentPlayer+0x1b90,(uintptr_t)animation.data());
 put((uintptr_t)control.data(),base+0x28fa708);put((uintptr_t)control.data()+0x108,currentPlayer);
 put((uintptr_t)animation.data(),base+0x28f90f0);put((uintptr_t)animation.data()+0x10,currentPlayer);
 auto bind=[](uintptr_t where,thief::NativeObjectIdentity id){put(where,id.handle);put(where+8,id.generation);};
 const thief::NativeObjectIdentity wid{(uintptr_t)weaponNode.data(),23};
 bind((uintptr_t)animation.data()+0x30,wid);bind((uintptr_t)control.data()+0x158,wid);bind(w+0x4c0,owner);
 require(thief::ownedScopeWeapon(base,owner,currentPlayer,w,reader),"live active weapon recognized");
 npc=weapon;const auto other=(uintptr_t)npc.data();
 require(!thief::ownedScopeWeapon(base,owner,currentPlayer,other,reader),"same type and attachment is insufficient for NPC/inactive weapon");
 auto* code=(unsigned char*)VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE);require(code,"allocate native fixture");
 auto relay=[&](size_t offset,void* f){code[offset]=0x48;code[offset+1]=0xb8;memcpy(code+offset+2,&f,8);code[offset+10]=0xff;code[offset+11]=0xe0;};
 relay(0x400,(void*)getUpgrade);relay(0x420,(void*)getDatabase);relay(0x440,(void*)getConfig);
 const char* files[]{"research/sniper-scope-r076/0143b410.bin","research/sniper-scope-r076/0143b4e0.bin"};
 for(unsigned i=0;i<2;++i){
  const auto data=load(files[i]);require(data.size()==0x64+i,"original getter size");auto* dest=code+i*0x100;memcpy(dest,data.data(),data.size());
  const size_t callOffsets[]{0x1b,0x2e+i,0x3d+i};
  for(unsigned j=0;j<3;++j){const auto at=callOffsets[j];require(dest[at]==0xe8,"native dependency call boundary");const int32_t displacement=int32_t(code+0x400+j*0x20-(dest+at+5));memcpy(dest+at+1,&displacement,4);}
 }
 FlushInstructionCache(GetCurrentProcess(),code,4096);
 hooks[0]=new safetyhook::InlineHook(safetyhook::create_inline(code,(void*)predicate<0>));
 hooks[1]=new safetyhook::InlineHook(safetyhook::create_inline(code+0x100,(void*)predicate<1>));
 require(*hooks[0]&&*hooks[1],"real getter prologues and Win64 inline hooks");
 unsigned cases{};
 for(unsigned i=0;i<2;++i)for(bool upgraded:{false,true})for(unsigned flags=0;flags<4;++flags)for(bool vr:{false,true})for(auto candidate:{w,other}){
  useUpgrade=upgraded;useVr=vr;
  config[0x273]=flags&1;config[0x274]=(flags>>1)&1;
  // Opposite upgrade values prove that native upgrade selection still runs.
  upgrade[0]=!(flags&1);upgrade[1]=!((flags>>1)&1);
  const bool original=(upgraded?upgrade[i]:config[0x273+i])!=0;
  const bool result=reinterpret_cast<bool(*)(uintptr_t)>(code+i*0x100)(candidate);
  require(result==(original&&!(vr&&candidate==w)),"scope fallback, original/Cinema route, NPC and upgrade precedence");++cases;
 }
 visibilityChecks();
 put(w+0xbc,uint32_t(24));require(!thief::ownedScopeWeapon(base,owner,currentPlayer,w,reader),"recycled weapon generation rejected");put(w+0xbc,uint32_t(23));
 put(currentPlayer+0xbc,uint32_t(18));require(!thief::ownedScopeWeapon(base,owner,currentPlayer,w,reader),"recycled actor generation rejected");put(currentPlayer+0xbc,uint32_t(17));
 put((uintptr_t)control.data()+0x160,uint32_t(99));require(!thief::ownedScopeWeapon(base,owner,currentPlayer,w,reader),"inventory generation independently checked");put((uintptr_t)control.data()+0x160,uint32_t(23));
 relocatedPlayer=player;const auto old=currentPlayer;currentPlayer=(uintptr_t)relocatedPlayer.data();playerNode[1]=currentPlayer;
 put((uintptr_t)control.data()+0x108,currentPlayer);put((uintptr_t)animation.data()+0x10,currentPlayer);
 require(!thief::ownedScopeWeapon(base,owner,old,w,reader)&&thief::ownedScopeWeapon(base,owner,currentPlayer,w,reader),"actor relocation follows current handle");
 relocatedWeapon=weapon;weaponNode[1]=(uintptr_t)relocatedWeapon.data();
 require(!thief::ownedScopeWeapon(base,owner,currentPlayer,w,reader)&&thief::ownedScopeWeapon(base,owner,currentPlayer,weaponNode[1],reader),"weapon relocation follows current handle");
 const auto reset=load("research/sniper-scope-r076/007471a0.bin");require(reset.size()==8,"native zoom reset size");memcpy(code+0x500,reset.data(),reset.size());
 FlushInstructionCache(GetCurrentProcess(),code+0x500,reset.size());std::array<unsigned char,0x6200> camera;camera.fill(0x5a);const auto before=camera;
 reinterpret_cast<void(*)(void*)>(code+0x500)(camera.data());require(camera[0x60a4]==0,"restored optional scope latch reset");
 camera[0x60a4]=before[0x60a4];require(camera==before,"native reset changes only latch, no aim/fire/other camera state");
 for(auto* hook:hooks){require(bool(hook->disable()),"hook teardown");delete hook;}
 VirtualFree(code,0,MEM_RELEASE);
 printf("Native scope check passed: %u getter/upgrade/ownership/route cases, actor+weapon relocation, recycled generations, inventory and native reset bounds.\n",cases);
 return 0;
}catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
