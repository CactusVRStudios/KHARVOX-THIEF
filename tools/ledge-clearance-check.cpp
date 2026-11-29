// Execute the original InTunnelProbe result-consumption branch in isolation.
// The old state spoof is replayed for comparison; no game process is opened.
#include <Windows.h>
#include <array>
#include <vector>
#include <fstream>
#include <cstdio>
#include <cstring>
#include <stdexcept>
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
template<class T>void put(void* p,size_t off,T v){memcpy((char*)p+off,&v,sizeof(v));}
std::vector<char> file(const char* name){std::ifstream f(name,std::ios::binary);return {(std::istreambuf_iterator<char>(f)),{}};}
void* locator(const void* source,void* out){memcpy(out,source,16);return out;}
int main(){try{
 auto code=file("research/ledge-clearance-r054/native-result.bin"),threshold=file("research/ledge-clearance-r054/height-threshold.bin");
 require(code.size()==0x77&&threshold.size()==16,"native fixtures");
 auto* image=(unsigned char*)VirtualAlloc(nullptr,0x2aa0000,MEM_RESERVE,PAGE_READWRITE);require(image,"reserve fixture");
 for(size_t rva:{0xced000u,0x144000u,0x2a93000u})require(VirtualAlloc(image+rva,4096,MEM_COMMIT,PAGE_READWRITE),"commit fixture");
 memcpy(image+0xced7b9,code.data(),code.size());memcpy(image+0x2a93ea0,threshold.data(),threshold.size());
 // Windows x64 adapter: retain RSI/R13, provide native scratch at rsp+40,
 // controller in RSI and queried Crouch state hash in EDX.
 const unsigned char entry[]{0x56,0x41,0x55,0x48,0x83,0xec,0x68,0x48,0x8b,0xf1,0x45,0x33,0xed,0xe9,0,0,0,0};
 memcpy(image+0xced780,entry,sizeof(entry));put(image,0xced780+14,int32_t(0xced7b9-(0xced780+18)));
 const unsigned char exit[]{0x0f,0xb6,0x86,0xc0,0x05,0x00,0x00,0x48,0x83,0xc4,0x68,0x41,0x5d,0x5e,0xc3};
 memcpy(image+0xced830,exit,sizeof(exit));
 const unsigned char jump[]{0x48,0xb8,0,0,0,0,0,0,0,0,0xff,0xe0};memcpy(image+0x144430,jump,sizeof(jump));put(image,0x144432,(uintptr_t)locator);
 DWORD old{};require(VirtualProtect(image+0xced000,4096,PAGE_EXECUTE_READWRITE,&old)&&VirtualProtect(image+0x144000,4096,PAGE_EXECUTE_READ,&old),"protect fixture");
 std::array<unsigned char,0x600> control{};std::array<unsigned char,0x200> actor{};std::array<uintptr_t,4> node{},state{};
 std::array<unsigned char,0x30> type{};
 put(control.data(),0x108,(uintptr_t)actor.data());put(actor.data(),0xc0,(uintptr_t)node.data());node[0]=(uintptr_t)state.data();state[2]=(uintptr_t)type.data();
 auto evaluate=[&](uint32_t nativeState,float root,float hit,bool oldOverride){
  put(type.data(),0x18,nativeState);put(actor.data(),0x104,root);put(control.data(),0x494,hit);control[0x5c0]=1;
  image[0xced7f2]=oldOverride?0xeb:0x74;FlushInstructionCache(GetCurrentProcess(),image+0xced000,4096);
  return reinterpret_cast<int(*)(void*,uint32_t)>(image+0xced780)(control.data(),0xabcdef01);
 };
 unsigned cases{};
 for(float root:{-.72f,.11f,.31f,3.f})for(float height:{.25f,.56f,.89f,.91f,1.2f}){
  require(evaluate(0x12345678,root,root+height,false)==int(height>.9f),"standing native height rejection");
  require(evaluate(0xabcdef01,root,root+height,false)==1,"native Crouch retains its low-ceiling restriction");
  require(evaluate(0x12345678,root,root+height,true)==1,"old override wrongly treats every hit as a ceiling");++cases;
 }
 VirtualFree(image,0,MEM_RELEASE);printf("Ledge clearance: %u native-code cases passed; landing/ledge hits rejected, real overhead and existing crouch preserved.\n",cases);return 0;
}catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
