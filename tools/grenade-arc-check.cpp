// Production hook and replay code, exercised with the game's actual standalone
// DynamicGpuBuffer::Allocate bytes (u4+1899ee0..1899f64, no external references).
#include "../src/grenade_arc_buffers.cpp"
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <vector>
using namespace thief::GrenadeArcBuffers;
void require(bool v,const char* text){if(!v)throw std::runtime_error(text);}
void logf(const char*,...){}
bool gpuComplete=true,inspectBeforeReset{};unsigned waits{};
bool finishDeferredNativeEyeGpu(){
 ++waits;
 if(inspectBeforeReset)for(const auto& b:*buffers){
  require(b.used==b.capacity&&b.atomicUsed==b.capacity,"GPU wait must precede every cursor reset");
  require(*reinterpret_cast<const unsigned char*>(b.data)==0x5a,"first-eye vertices survive until retirement");
 }
 return gpuComplete;
}
int main(){try{
 std::ifstream in("research/crash-r046/native-allocate.bin",std::ios::binary);
 std::vector<unsigned char> allocator((std::istreambuf_iterator<char>(in)),{});
 require(allocator.size()==0x84,"verified native allocator fixture present");
 auto* machine=static_cast<unsigned char*>(VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
 require(machine,"allocate executable fixture");memcpy(machine,allocator.data(),allocator.size());
 FlushInstructionCache(GetCurrentProcess(),machine,allocator.size());
 auto allocate=reinterpret_cast<uintptr_t(*)(Buffer*,uint64_t,uint64_t*)>(machine);
 const size_t imageSize=buffersRva+0x1000;
 auto* game=static_cast<unsigned char*>(VirtualAlloc(nullptr,imageSize,MEM_RESERVE,PAGE_READWRITE));
 require(game,"reserve fixture image");
 require(VirtualAlloc(game+(drawRva&~uintptr_t(4095)),4096,MEM_COMMIT,PAGE_EXECUTE_READWRITE),"commit draw fixture");
 require(VirtualAlloc(game+(buffersRva&~uintptr_t(4095)),4096,MEM_COMMIT,PAGE_READWRITE),"commit buffer fixture");
 require(!install(reinterpret_cast<uintptr_t>(game)),"signature mismatch rejects installation");
 memcpy(game+drawRva,drawEntry.data(),drawEntry.size());
 // Native entry and stack layout, followed by a leaf fixture that records the
 // original three arguments. The production SafetyHook trampoline relocates it.
 const unsigned char body[]{0x48,0xff,0x01,0x48,0x89,0x51,0x08,0x4c,0x89,0x41,0x10,
  0x48,0x81,0xc4,0x40,0x0c,0,0,0x41,0x5d,0x5f,0x5b,0xc3};
 memcpy(game+drawRva+drawEntry.size(),body,sizeof(body));
 require(!install(reinterpret_cast<uintptr_t>(game)),"mismatched native buffer references reject installation");
 for(const auto& site:bufferReferences)memcpy(game+site.rva,site.bytes.data(),site.bytes.size());
 FlushInstructionCache(GetCurrentProcess(),game+drawRva,drawEntry.size()+sizeof(body));
 require(install(reinterpret_cast<uintptr_t>(game)),"production hook installs on native prologue");
 auto call=reinterpret_cast<void(*)(uintptr_t,unsigned,uintptr_t)>(game+drawRva);
 uint64_t called[3]{};
 call(reinterpret_cast<uintptr_t>(called),0,0x1234);
 require(!called[0],"missing buffers cannot reach native renderer");
 require(prepareReplay()&&!waits,"uninitialized buffers are not reset");
 std::array<std::array<unsigned char,2352>,3> vertices{};
 for(unsigned i=0;i<3;++i){auto& b=(*buffers)[i];b={};b.atomicCursor=1;b.stride=std::array<uint64_t,3>{12,4,8}[i];b.capacity=196*b.stride;b.data=reinterpret_cast<uintptr_t>(vertices[i].data());b.handle=1;}
 const auto initial=*buffers;
 call(reinterpret_cast<uintptr_t>(called),0,0x1234);
 require(called[0]==1&&called[1]==0&&called[2]==0x1234,"valid native draw retains arguments and return stack");
 call(reinterpret_cast<uintptr_t>(called),1,0);
 require(called[0]==1,"unsupported native screen index does not assert");
 require(prepareReplay()&&!waits,"inactive arc preserves GPU overlap");
 for(auto& b:*buffers){uint64_t offset=99;
  require(allocate(&b,196,&offset)==b.data&&offset==0,"native first-eye allocation succeeds at vertex zero");
  *reinterpret_cast<unsigned char*>(b.data)=0x5a;
  require(!allocate(&b,196,&offset),"unfixed native second-eye allocation returns NULL");
 }
 const auto full=*buffers;
 call(reinterpret_cast<uintptr_t>(called),0,0);
 require(called[0]==1,"full buffers cannot reach crashing native writer");
 inspectBeforeReset=true;gpuComplete=false;
 require(!prepareReplay()&&memcmp(&full,buffers,sizeof(full))==0,"failed GPU retirement leaves all buffer state intact");
 gpuComplete=true;
 require(prepareReplay()&&waits==2,"second eye recycles only after confirmed retirement");
 require(memcmp(&initial,buffers,sizeof(initial))==0,"reset preserves native resources, capacities and backing memory");
 inspectBeforeReset=false;
 for(auto& b:*buffers){uint64_t offset=99;
  require(allocate(&b,196,&offset)==b.data&&offset==0,"fixed second eye obtains all native vertex streams");
 }
 // Many native frames, both allocator modes, and partial/exhausted buffers.
 for(unsigned n=0;n<500;++n){
  require(prepareReplay(),"subsequent frame reset");
  for(auto& b:*buffers){b.atomicCursor=n%2;uint64_t offset{};
   require(allocate(&b,196,&offset)==b.data&&offset==0,"native allocation remains valid over repeated stereo frames");}
 }
 require(prepareReplay(),"final reset");
 (*buffers)[1].data=0;call(reinterpret_cast<uintptr_t>(called),0,0);
 require(called[0]==1,"one missing stream rejects the whole draw");
 *buffers=initial;(*buffers)[0].stride=0;call(reinterpret_cast<uintptr_t>(called),0,0);
 require(called[0]==1,"invalid stride cannot reach native division");
 *buffers=initial;(*buffers)[2].used=(*buffers)[2].capacity+1;const auto corrupt=*buffers;
 require(prepareReplay()&&memcmp(&corrupt,buffers,sizeof(corrupt))==0,"unexpected native layout is never repaired blindly");
 call(reinterpret_cast<uintptr_t>(called),0,0);require(called[0]==1,"corrupt capacity rejected");
 *buffers=initial;(*buffers)[0].used=12;(*buffers)[0].atomicUsed=12;
 require(prepareReplay(),"partial native consumption resets all streams together");
 call(reinterpret_cast<uintptr_t>(called),0,0x5678);require(called[0]==2&&called[2]==0x5678,"native draw resumes after recovery");
 require(drawHook->disable().has_value(),"disable fixture hook");delete drawHook;drawHook=nullptr;buffers=nullptr;
 VirtualFree(game,0,MEM_RELEASE);VirtualFree(machine,0,MEM_RELEASE);
 puts("PASS: native exhaustion reproduced; installed draw guard, GPU retirement ordering/failure, both allocator modes, partial buffers and 500 replay cycles verified.");
 return 0;
 }catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
