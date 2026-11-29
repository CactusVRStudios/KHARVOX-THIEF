// Run the native exit-result instruction sequence through an installed
// SafetyHook trampoline. No attachment or writes to the game process.
#include <Windows.h>
#include <safetyhook.hpp>
#include <array>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <stdexcept>
namespace {
bool recover{};
void callback(safetyhook::Context& c){if(recover)c.rax=(c.rax&~uintptr_t(0xff))|1u;}
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
}
int main(){try{
 std::array<unsigned char,96> bytes;bytes.fill(0x90);
 const unsigned char prologue[]{0x41,0x55,0x45,0x33,0xed,0x8b,0xc1}; // preserve R13, zero R13b, AL=native query
 memcpy(bytes.data(),prologue,sizeof(prologue));
 constexpr unsigned site=sizeof(prologue),flag=80;
 // u4+ca2be1: test AL; reject on false; test native global exit lock.
 const unsigned char sequence[]{0x84,0xc0,0x74,0x2a,0x44,0x38,0x2d,0,0,0,0,0x75,0x21,
  0xb8,1,0,0,0,0xeb,0x1c};
 memcpy(bytes.data()+site,sequence,sizeof(sequence));
 const int32_t displacement=flag-(site+11);memcpy(bytes.data()+site+7,&displacement,4);
 const unsigned char epilogue[]{0x33,0xc0,0x41,0x5d,0xc3};
 memcpy(bytes.data()+site+0x2e,epilogue,sizeof(epilogue));bytes[flag]=0;
 auto* code=static_cast<unsigned char*>(VirtualAlloc(nullptr,bytes.size(),MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
 require(code!=nullptr,"executable fixture allocation");memcpy(code,bytes.data(),bytes.size());FlushInstructionCache(GetCurrentProcess(),code,bytes.size());
 auto fn=reinterpret_cast<unsigned(*)(unsigned)>(code);
 require(fn(0)==0&&fn(1)==1,"unmodified native query result");
 auto hook=safetyhook::create_mid(code+site,callback);require(bool(hook),"installed native exit-site trampoline");
 for(unsigned i=0;i<256;++i){
  recover=i%2!=0;code[flag]=0;
  require(fn(0)==unsigned(recover),"restored-cover request changes only the exit result");
  require(fn(1)==1,"native accepted exit passes through");
  code[flag]=1;
  require(fn(0)==0&&fn(1)==0,"native exit lock remains authoritative after relocated branch");
 }
 require(bool(hook.disable()),"fixture hook disabled");hook.reset();VirtualFree(code,0,MEM_RELEASE);
 puts("Loaded-cover installed hook: native branch relocation, boolean override and exit-lock preservation passed.");return 0;
 }catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
