// Execute the game's actual cone helper and both original CALL instructions.
// Only external CRT imports and the random-state observer are fixture stubs.
// SafetyHook exercises the same min/max XMM2/XMM3 edit used in production.
#include <Windows.h>
#include <safetyhook.hpp>
#include "gun_accuracy.hpp"
#include <array>
#include <vector>
#include <fstream>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <stdexcept>
namespace {
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
bool original{},owned{};unsigned callbacks{},assistanceCallbacks{},randomNotifications{};
void randomObserver(unsigned){++randomNotifications;}
void coneHook(safetyhook::Context& c){++callbacks;thief::preciseGunCone(original,owned,c.xmm2.f32[0],c.xmm3.f32[0]);}
void assistanceHook(safetyhook::Context& c){++assistanceCallbacks;if(!original&&owned)c.rax=0;}
using Cone=float*(*)(float*,const float*,float,float);
struct Output {float before[4];float value[4];float after[4];};
}
int main(int argc,char** argv){try{
 const bool legacy=argc==2&&!strcmp(argv[1],"tll");
 require(argc==1||legacy,"usage: thief-gun-accuracy-native-check [tll]");
 std::ifstream file(legacy?"build/lost-legacy/r246-accuracy/cone-fixture.bin":"research/gun-accuracy-r064/cone-fixture.bin",std::ios::binary);
 uint32_t magic{},count{};file.read((char*)&magic,4);file.read((char*)&count,4);
 require(magic==(legacy?0x32414347:0x31414347)&&count>0&&count<64,"verified native fixture header");
 const unsigned imageSize=legacy?0x3f30000:0x3d7e000;
 auto* image=(unsigned char*)VirtualAlloc(nullptr,imageSize,MEM_RESERVE,PAGE_READWRITE);require(image,"reserve private native fixture");
 std::vector<unsigned> pages;
 for(unsigned i=0;i<count;++i){uint32_t rva{},size{};file.read((char*)&rva,4);file.read((char*)&size,4);
  require(size==4096&&rva<imageSize&&(rva&4095)==0,"fixture page range");
  require(VirtualAlloc(image+rva,size,MEM_COMMIT,PAGE_READWRITE)!=nullptr,"commit fixture page");
  file.read((char*)image+rva,size);require(bool(file),"complete fixture page");pages.push_back(rva);
 }
 const auto crt=LoadLibraryW(L"ucrtbase.dll");require(crt!=nullptr,"load CRT for native sinf/cosf");
 const auto cosine=GetProcAddress(crt,"cosf"),sine=GetProcAddress(crt,"sinf");require(cosine&&sine,"native float trig imports");
 memcpy(image+(legacy?0x25d6ee8:0x2492ef0),&cosine,8);memcpy(image+(legacy?0x25d6fa0:0x2492f38),&sine,8);
 const auto observer=&randomObserver;memcpy(image+(legacy?0x2ffafd8:0x2e89fb0),&observer,8);
 // Keep each real relative CALL at its native RVA, bracketed by a minimal
 // Win64 ABI wrapper. This is not the engine's full projectile dispatcher.
 const std::array<unsigned,2> sites=legacy?std::array<unsigned,2>{0x1519f01,0x14f2015}:std::array<unsigned,2>{0x144ce44,0x14264f5};
 const unsigned char prologue[]{0x48,0x83,0xec,0x28,0x90,0x90,0x90,0x90};
 const unsigned char epilogue[]{0x48,0x83,0xc4,0x28,0xc3};
 for(auto site:sites){memcpy(image+site-8,prologue,sizeof(prologue));memcpy(image+site+5,epilogue,sizeof(epilogue));}
 // Keep the native TEST/JZ and its original branch displacement. The two
 // fixture endpoints report whether precomputed assisted rays were accepted.
 const unsigned char assistanceEntry[]{0x48,0x83,0xec,0x28,0x8b,0xc1};
 auto* branch=image+(legacy?0x14f1f7f:0x142645f);
 memset(branch-0x1f,0x90,0x1f);memcpy(branch-0x1f,assistanceEntry,sizeof(assistanceEntry));
 const unsigned char accepted[]{0xb8,1,0,0,0};memcpy(branch+4,accepted,sizeof(accepted));memcpy(branch+9,epilogue,sizeof(epilogue));
 const unsigned char rejected[]{0x31,0xc0};memcpy(branch+0x42,rejected,sizeof(rejected));memcpy(branch+0x44,epilogue,sizeof(epilogue));
 for(auto page:pages)if(page<(legacy?0x25d6000:0x2492000)){DWORD old{};require(VirtualProtect(image+page,4096,PAGE_EXECUTE_READ,&old),"protect native code");}
 FlushInstructionCache(GetCurrentProcess(),image,imageSize);
 auto native=reinterpret_cast<Cone>(image+(legacy?0x14f9ee0:0x142dc50));
 const std::array<std::array<float,4>,4> directions{{{0,0,1,0},{0,0,-1,0},{.6f,0,.8f,0},{-.48f,.64f,.6f,0}}};
 auto seed=[&]{const unsigned values[]{1234567,7654321,9876543,314159,271828};memcpy(image+(legacy?0x3f2ebb8:0x3d7cae8),values,sizeof(values));randomNotifications=0;};
 unsigned cases{};
 for(auto site:sites){
  auto hook=safetyhook::create_mid(image+site,coneHook,safetyhook::MidHook::StartDisabled);require(bool(hook)&&bool(hook.enable()),"install original-call-site hook");
  const auto invoke=reinterpret_cast<Cone>(image+site-8);
  for(auto& direction:directions)for(float angle:{.25f,2.f,10.f})for(unsigned mode=0;mode<4;++mode){
   original=(mode&1)!=0;owned=(mode&2)!=0;
   std::array<float,4> reference{};seed();native(reference.data(),direction.data(),angle*.1f,angle);
   require(randomNotifications>0,"native nonzero cone must consume randomness");
   require(memcmp(reference.data(),direction.data(),16)!=0,"native spread negative control must deflect the ray");
   Output result;memset(&result,0x5a,sizeof(result));auto before=result;seed();auto returned=invoke(result.value,direction.data(),angle*.1f,angle);
   require(returned==result.value,"native result pointer preserved");
   require(!memcmp(result.before,before.before,16)&&!memcmp(result.after,before.after,16),"only native output vector may change");
   if(owned&&!original){
    require(!memcmp(result.value,direction.data(),16),"precise path must copy every direction bit, no distance-dependent angular error");
    require(randomNotifications==0,"zero cone must take the native nonrandom branch");
   }else{
    require(!memcmp(result.value,reference.data(),16),"original option and unowned shots must retain native random results");
    require(randomNotifications>0,"original random path remains active");
   }
   ++cases;
  }
  require(bool(hook.disable()),"quiescent hook teardown");
 }
 require(callbacks==cases,"each native call edited at most once");
 auto assistance=safetyhook::create_mid(branch,assistanceHook);require(bool(assistance),"assisted-pellet branch hook");
 auto assisted=reinterpret_cast<unsigned(*)(unsigned)>(branch-0x1f);
 for(unsigned mode=0;mode<4;++mode)for(unsigned nativeRays:{0u,1u,16u}){
  original=(mode&1)!=0;owned=(mode&2)!=0;
  require(assisted(nativeRays)==unsigned(nativeRays&&(!owned||original)),"precise pellets must reject assisted rays; original/NPC keep native branch");
 }
 require(assistanceCallbacks==12&&bool(assistance.disable()),"assistance branch cases and teardown");
 VirtualFree(image,0,MEM_RELEASE);FreeLibrary(crt);
 printf("Native gun accuracy passed: %u cone cases + %u assisted-pellet branch cases; exact zero-cone rays, original spread negative controls, bounds and Win64 ABI.\n",cases,assistanceCallbacks);return 0;
}catch(const std::exception& error){fprintf(stderr,"FAIL: %s\n",error.what());return 1;}}
