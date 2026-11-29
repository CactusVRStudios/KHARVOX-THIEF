// Run the actual supported-game machine code in this test process, with
// private objects and explicitly stubbed metadata services. Never inject.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>
#include <stdexcept>
#include "manual_cocking_ejection.hpp"
#include "manual_magazine_visibility.hpp"
#include <safetyhook.hpp>
void check(bool v,const char* s){if(!v)throw std::runtime_error(s);}
template<class T>void put(void* p,size_t n,T v){memcpy((char*)p+n,&v,sizeof(v));}
template<class T>T get(void* p,size_t n){T v{};memcpy(&v,(char*)p+n,sizeof(v));return v;}
unsigned char definition[0x100]{},art[0x100]{};
uintptr_t pool(){return 1;}
uintptr_t lookup(uintptr_t,uint32_t){return uintptr_t(definition);}
bool turret(uintptr_t,uint32_t){return false;}
int capacity(uintptr_t){return 100;}
unsigned visualDirty{};void dirtyVisual(uintptr_t){++visualDirty;}
thief::CockingShellTicket shellTicket;uint64_t shellNow=1000;unsigned hookVisits{};
thief::NativeObjectIdentity ownedRifle;uintptr_t skipShells{};
void countHook(safetyhook::Context& c){
 ++hookVisits;
 const thief::NativeObjectIdentity id{get<uintptr_t>((void*)c.rsi,0xa8),get<uint32_t>((void*)c.rsi,0xbc)};
 if(shellTicket.take(id,shellNow))c.rcx=1;
 else if(id.valid()&&id==ownedRifle)c.rip=skipShells;
}
std::vector<char> file(const char* p){std::ifstream f(p,std::ios::binary);check(bool(f),p);return {std::istreambuf_iterator<char>(f),{}};}
int main(){try{
 auto* image=(unsigned char*)VirtualAlloc(nullptr,0x4000000,MEM_RESERVE,PAGE_READWRITE);check(image,"reserve image");
 for(size_t at:{0x1444000u,0x1445000u,0x144a000u,0x1451000u,0x142e000u,0x1529000u,0x16d2000u,0x23aa000u,0x2e83000u,0x2f04000u,0x2a91000u,0x2797000u,0x3c6a000u})
  check(VirtualAlloc(image+at,4096,MEM_COMMIT,PAGE_READWRITE),"commit code/data fixture");
 auto copy=[&](const char* p,size_t at){auto bytes=file(p);memcpy(image+at,bytes.data(),bytes.size());};
 copy("research/cocking-r103/native-consume.bin",0x1451940);copy("research/cocking-r103/native-message.bin",0x14446e0);copy("research/cocking-r103/crc.bin",0x2a913c0);
 copy("research/cocking-r103/native-set-clip.bin",0x144adb0);
 // Replay the game's actual count selection and decrement/loop branch at
 // their original relative offsets. Replace only the expensive shell-object
 // creation body with a counter; hook the exact production instruction.
 copy("research/cocking-r106/native-shell-count.bin",0x14459d6);
 copy("research/cocking-r106/native-shell-loop-count.bin",0x1445a65);
 copy("research/cocking-r106/native-shell-loop-tail.bin",0x1445f2c);
 auto bytes=[&](size_t at,std::initializer_list<unsigned char> v){memcpy(image+at,v.begin(),v.size());};
 auto branch=[&](size_t at,size_t to){image[at]=0xe9;put(image,at+1,int32_t(to-at-5));};
 // Windows ABI: (metadata, weapon art, weapon). Preserve nonvolatile GPRs
 // and align the scratch stack used by the captured vmovaps at the hook.
 bytes(0x1445830,{0x53,0x56,0x57,0x41,0x57,0x48,0x81,0xec,0x68,0x06,0,0,
  0x48,0x8b,0xc1,0x4c,0x8b,0xfa,0x49,0x8b,0xf0,0x31,0xff,0x45,0x31,0xd2});
 branch(0x144584a,0x14459d6);branch(0x14459f7,0x1445a65);
 branch(0x1445a67,0x1445a70);bytes(0x1445a70,{0x41,0xff,0xc2});branch(0x1445a73,0x1445f2c);
 branch(0x1445f36,0x1445f5f);
 bytes(0x1445f5f,{0x41,0x8b,0xc2,0x48,0x81,0xc4,0x68,0x06,0,0,0x41,0x5f,0x5f,0x5e,0x5b,0xc3});
 auto jump=[&](size_t at,void* fn){unsigned char bytes[]{0x48,0xb8,0,0,0,0,0,0,0,0,0xff,0xe0};memcpy(bytes+2,&fn,8);memcpy(image+at,bytes,sizeof(bytes));};
 jump(0x142e0f0,(void*)pool);jump(0x1529cd0,(void*)lookup);jump(0x16d2890,(void*)turret);image[0x23aaa50]=0xc3;
 memcpy(image+0x27976a8,"Turret",7);put(definition,0xb8,uintptr_t(art));
 DWORD old{};for(size_t at:{0x1444000u,0x1445000u,0x144a000u,0x1451000u,0x142e000u,0x1529000u,0x16d2000u,0x23aa000u})check(VirtualProtect(image+at,4096,PAGE_EXECUTE_READ,&old),"execute protection");
 FlushInstructionCache(GetCurrentProcess(),image,0x4000000);
 unsigned char weapon[0xd00]{};put(weapon,0x8c0,short(12));put(weapon,0x8c2,short(25));
 const auto consume=reinterpret_cast<void(*)(uintptr_t)>(image+0x1451940);
 for(short n=12;n>0;--n){consume(uintptr_t(weapon));check(get<short>(weapon,0x8c0)==n-1,"native consume removes exactly one round");check(get<short>(weapon,0x8c2)==25,"reserve preserved");}
 unsigned char table[0x800]{};put(table,0x7f8,uintptr_t(capacity));put(weapon,0,uintptr_t(table));
 const auto setClip=reinterpret_cast<bool(*)(uintptr_t,int)>(image+0x144adb0);
 for(short n=0;n<=100;++n){put(weapon,0x8c0,n);put(weapon,0x8c8,uint16_t(0x100));
  setClip(uintptr_t(weapon),n);check(get<short>(weapon,0x8c0)==n&&get<short>(weapon,0x8c2)==25,"closing preserves clip and reserve");
  check(weapon[0x8c8]==(n>0)&&weapon[0x8c9]==0,"native ready flags refreshed after closure");
 }
 const auto message=reinterpret_cast<void(*)(uintptr_t,const uint32_t*)>(image+0x14446e0);const uint32_t event=0xe9b9a992;
 put(table,0x2b0,uintptr_t(dirtyVisual));
 for(unsigned flags:{0u,1u,2u,4u,8u,16u,32u,64u,128u,255u})for(bool hide:{false,true}){
  put(weapon,0xab0,(unsigned char)flags);weapon[0xab1]=0x40;visualDirty=0;
  auto before=std::vector<unsigned char>(weapon,weapon+sizeof(weapon));
  const uint32_t visibility=hide?thief::hideMagazineEvent:thief::showMagazineEvent;
  message(uintptr_t(weapon),&visibility);
  const bool changed=bool(flags&2)!=hide;
  before[0xab0]=hide?(flags|2):(flags&~2u);if(changed)before[0xab1]|=2;
  check(visualDirty==unsigned(changed),"native magazine change invalidates cached visuals exactly once");
  check(!memcmp(weapon,before.data(),sizeof(weapon)),"native magazine message only changes visibility/dirty bits, not ammo or slide");
 }
 for(unsigned flags:{0u,1u,2u,4u,8u,16u,32u,64u,128u,255u}){
  put(weapon,0xab0,(unsigned char)flags);auto before=std::vector<unsigned char>(weapon,weapon+sizeof(weapon));message(uintptr_t(weapon),&event);
  check(weapon[0xab0]==(flags|128),"native message requests shell ejection");before[0xab0]|=128;
  check(!memcmp(weapon,before.data(),sizeof(weapon)),"no other fields/ammo touched by native ejection request");
 }
 {
  auto hook=safetyhook::create_mid(image+0x14459ee,countHook);check(bool(hook),"actual count-site hook installs");
  const auto shells=reinterpret_cast<unsigned(*)(void*,void*,void*)>(image+0x1445830);
  const thief::NativeObjectIdentity id{0x12340000,7};put(weapon,0xa8,id.handle);put(weapon,0xbc,id.generation);
  for(unsigned count:{1u,3u,20u,255u}){
   put(definition,0xc,count);art[0x29]=0;shellTicket={};
   check(shells(definition,art,weapon)==count,"ordinary firing preserves weapon-defined shell batch");
   shellTicket.request(id,shellNow);
   check(shells(definition,art,weapon)==1,"manual stroke spawns exactly one shell through native loop");
   check(shells(definition,art,weapon)==count,"manual count override consumed only once");
   shellTicket.request(id,shellNow);put(weapon,0xbc,id.generation+1);
   check(shells(definition,art,weapon)==count,"recycled weapon cannot consume another lifetime ticket");
   put(weapon,0xbc,id.generation);put(weapon,0xa8,id.handle+32);
   check(shells(definition,art,weapon)==count,"another actor's weapon unaffected");
   put(weapon,0xa8,id.handle);check(shells(definition,art,weapon)==1,"correct lifetime still consumes ticket");
   shellTicket.request(id,shellNow);shellNow+=251;
   check(shells(definition,art,weapon)==count,"expired override cannot affect later firing");
   art[0x29]=1;check(shells(definition,art,weapon)==1,"native single-shell weapon path preserved");
  }
  art[0x29]=0;put(definition,0xc,0u);shellTicket={};
  check(shells(definition,art,weapon)==0,"native no-effect path remains empty");
  check(hookVisits==32,"count callback executes on each eligible native path");
  ownedRifle=id;skipShells=uintptr_t(image)+0x1445f5f;put(definition,0xc,3u);
  check(shells(definition,art,weapon)==0,"owned rifle automatic casing suppressed via native empty branch");
  shellTicket.request(id,shellNow);
  check(shells(definition,art,weapon)==1,"manual rifle rear stroke releases exactly one pending casing");
  check(shells(definition,art,weapon)==0,"late automatic event cannot duplicate manual casing");
  put(weapon,0xbc,id.generation+1);
  check(shells(definition,art,weapon)==3,"other/recycled rifle keeps native ejection");
 }
 VirtualFree(image,0,MEM_RELEASE);puts("Native cocking replay passed: exact consumption, reserve/ready flags, shell message, actual hooked shell count and loop; manual=1, normal=1/3/20/255.");return 0;
}catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
