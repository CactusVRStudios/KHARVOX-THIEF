// Executes the original SfxProcess spawn-description constructor in isolated
// memory. No game process, audio device, animation or ammo mutation is used.
#include <Windows.h>
#include "reload_audio.hpp"
#include "manual_reload_policy.hpp"
#include <fstream>
#include <vector>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
using namespace thief::reload_audio;
void require(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
template<class T>T get(const void* p,size_t off){T v{};memcpy(&v,(const char*)p+off,sizeof(v));return v;}
std::vector<char> file(const char* name){std::ifstream f(name,std::ios::binary);return {(std::istreambuf_iterator<char>(f)),{}};}
bool found=true;uint32_t requested{};unsigned spawned{};uintptr_t expectedContext{};
uintptr_t fixtureBase{};
LONG CALLBACK fault(EXCEPTION_POINTERS* e){fprintf(stderr,"Fixture exception code=%lx rva=%llx address=%llx\n",e->ExceptionRecord->ExceptionCode,e->ContextRecord->Rip-fixtureBase,e->ExceptionRecord->ExceptionInformation[1]);return EXCEPTION_CONTINUE_SEARCH;}
void init(void* p,uint32_t,uintptr_t){memset(p,0,0x280);}
bool params(void* p,const uint32_t* id){requested=*id;memset(p,0,0x168);return found;}
uintptr_t spawn(void* p,void* error){
 require(!error,"native null error pointer");
 require(get<uintptr_t>(p,0x238)==0x123400&&get<uint32_t>(p,0x240)==42,"generation-checked sound owner ABI");
 require(!get<uintptr_t>(p,0x248)&&!get<uint32_t>(p,0x250),"empty secondary attachment");
 require(get<uint32_t>(p,0x258)==0x19d64d2a&&get<int>(p,0x25c)==3,"root joint and attachment mode ABI");
 require(get<uintptr_t>(p,0x268)==expectedContext&&!get<uint32_t>(p,0x230),"optional/default audio context ABI");
 require(requested==0x12345678,"native metadata uses selected sound");
 if(!found)require(get<uint32_t>(p,0x120)==requested,"native unresolved event fallback");
 ++spawned;return 123;
}
int main(){try{
 const auto code=file("research/reload-audio/native-sfx-constructor.bin"),crc=file("research/reload-audio/crc-table.bin");
 require(code.size()==0x27f&&crc.size()==1024,"verified native fixtures");
 auto* image=(unsigned char*)VirtualAlloc(nullptr,0x62c0000,MEM_RESERVE,PAGE_READWRITE);require(image,"reserve fixture");fixtureBase=(uintptr_t)image;AddVectoredExceptionHandler(1,fault);
 for(size_t rva:{0x1c69000u,0x1c7000u,0x1a46000u,0x23ac000u,0x23aa000u,0x2e83000u,0x2a91000u,0x2a95000u,0x273b000u,0x27a0000u,0x62bb000u})
  require(VirtualAlloc(image+rva,4096,MEM_COMMIT,PAGE_READWRITE),"commit fixture page");
 memcpy(image+0x1c690f0,code.data(),code.size());memcpy(image+0x2a913c0,crc.data(),crc.size());memcpy(image+0x27a0a08,"SfxProcess",11);
 auto jump=[&](size_t rva,void* fn){unsigned char bytes[]{0x48,0xb8,0,0,0,0,0,0,0,0,0xff,0xe0};memcpy(bytes+2,&fn,8);memcpy(image+rva,bytes,sizeof(bytes));};
 jump(0x1c7ef0,(void*)init);jump(0x1a46840,(void*)params);jump(0x23acea0,(void*)memset);image[0x23aaa50]=0xc3;
 DWORD old{};for(size_t rva:{0x1c69000u,0x1c7000u,0x1a46000u,0x23ac000u,0x23aa000u})require(VirtualProtect(image+rva,4096,PAGE_EXECUTE_READ,&old),"protect fixture");
 FlushInstructionCache(GetCurrentProcess(),image,0x62c0000);
 const auto construct=reinterpret_cast<Construct>(image+0x1c690f0);
 require(environmentReady(1,2,true,3)&&!environmentReady(0,2,true,3)&&!environmentReady(1,0,true,3)&&!environmentReady(1,2,false,3)&&!environmentReady(1,2,true,0),"only required metadata environment gates sound");
 for(uintptr_t context:{uintptr_t(0),uintptr_t(0xabcdef00)})for(bool available:{true,false}){expectedContext=context;found=available;
  require(emit(construct,spawn,0x12345678,{0x123400,42},0x19d64d2a,context)==123,"native audio-only spawn including null context");}
 VirtualFree(image,0,MEM_RELEASE);
 for(const char* chosen:insertionEvents){auto selected=insertionEvent([&](const char* e){return std::string_view(e)==chosen;});require(selected==chosen,"per-weapon event fallback");}
 require(!insertionEvent([](const char*){return false;}),"no invented sound if missing metadata");
 for(bool back:{false,true})for(bool bolt:{false,true}){
  const auto chosen=cockingEvent(back,bolt,[](const char*){return true;});
  require(std::string_view(chosen)==(bolt?(back?"bolt-open":"bolt-close"):(back?"charge-back":"charge-release")),"rifle uses its own bolt sounds, other weapons keep charge events");
 }
 for(bool back:{false,true}){
  const auto selected=legacyStrokeEvent("aug-90",back,false,[](const char* name){return std::string_view(name)!="charge-back";});
  require(selected&&std::string_view(selected)==(back?"clip-eject":"clip-insert"),"F90 resolves a playable bank command on each half of the stroke");
  require(!legacyStrokeEvent("aug-90",back,false,[](const char*){return false;}),"unavailable F90 audio does not spawn a process");
 }
 require(automaticBoltSound(0xf3ffba61,true)&&automaticBoltSound(0xfe848c21,true)&&!automaticBoltSound(0xfe848c21,false),"RPA animation audio filtered only for TLL");
 require(automaticBoltSound(0xb74cccce)&&automaticBoltSound(0x4793c6ac)&&automaticBoltSound(0xe344c911)&&!automaticBoltSound(0xfb3e2e63)&&!automaticBoltSound(0xf8c3c5de),"only M24 cycling events filtered; insertion and pistol untouched");
 thief::ManualReloadPolicy policy;thief::ManualReloadKey key{{{100,2},3},{200,4},5,6};
 policy.controls(key,true,false,false,true,10);require(policy.controls(key,true,true,true,true,11),"pickup");
 policy.contact(false,12);policy.contact(true,13);require(!policy.dispatch(14,true,true),"shooting priority");
 require(policy.dispatch(15,false,true),"insert ticket");policy.accepted(true);
 for(int i=0;i<500;++i){policy.controls(key,true,true,true,true,16+i);require(!policy.dispatch(16+i,false,true),"one sound/completion per insertion");}
 printf("Reload audio passed: native 8-argument constructor/spawn ABI (%u cases), weapon-specific fallback, missing events, firing priority, no duplicate insertion.\n",spawned);return 0;
}catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
