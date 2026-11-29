#pragma once
// Executable Windows x64 call frames with the original game's intercepted
// call AND following instruction. Unlike direct Context unit tests, these
// exercise SafetyHook relocation and continuation through a real installed
// hook. Both paths return a stack sentinel only if the displaced epilogue
// instruction executes. No attachment to or writes into the game process.
#include <windows.h>
#include <safetyhook.hpp>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>
struct BodyDrawHookFixture {
 unsigned char* code{};size_t site{};safetyhook::MidHook hook;
 using Fn=uintptr_t(*)(uintptr_t,void*,const void*);
 BodyDrawHookFixture(bool batch,uintptr_t expectedCaller,safetyhook::MidHookFn callback){
  std::vector<unsigned char> bytes;
  auto emit=[&](std::initializer_list<unsigned char> b){bytes.insert(bytes.end(),b);};
  if(!batch){
   // Preserve nonvolatile registers; R12=submesh, RBP=local frame, RCX=list.
   emit({0x41,0x54,0x55,0x48,0x81,0xec,0x68,0x01,0,0,0x4c,0x8b,0xe1,0x48,0x8b,0xec,0x48,0x8b,0xca});
   emit({0x41,0x0f,0x10,0,0x0f,0x11,0x45,0x38}); // original view at RBP+38
   emit({0x48,0xc7,0x85,0x20,0x01,0,0,0x78,0x56,0x34,0x12}); // native cookie slot
   emit({0x41,0x8b,0x14,0x24}); // EDX=[R12]
  }else{
   emit({0x48,0x81,0xec,0xc8,0,0,0}); // stack aligned, caller-frame slots
   emit({0x48,0x89,0x8c,0x24,0x88,0,0,0}); // saved caller RSI=submesh
   emit({0x41,0x0f,0x10,0,0x0f,0x11,0x84,0x24,0xa0,0,0,0}); // original view
   emit({0x49,0x89,0xd2,0x8b,0x11,0x49,0x8b,0xca}); // list in RCX, count in EDX
   emit({0x48,0xb8});const auto off=bytes.size();bytes.resize(off+8);memcpy(bytes.data()+off,&expectedCaller,8);
   emit({0x48,0x89,0x44,0x24,0x68}); // validated caller return address
   emit({0x48,0xc7,0x44,0x24,0x50,0x78,0x56,0x34,0x12});
  }
  emit({0x48,0x8b,0x01,0x41,0xb8,1,0,0,0,0x45,0x33,0xc9,0x44,0x89,0x4c,0x24,0x20,0x44,0x89,0x4c,0x24,0x28});
  site=bytes.size();emit({0xff,0x50,0x68}); // DrawIndexedInstanced
  if(!batch){
   // Exact displaced instruction at u4+1787e5f (seven bytes).
   emit({0x48,0x8b,0x8d,0x20,0x01,0,0,0x48,0x8b,0xc1});
   emit({0x48,0x81,0xc4,0x68,0x01,0,0,0x5d,0x41,0x5c,0xc3});
  }else{
   // Exact displaced instruction at u4+15b02d0 (five bytes).
   emit({0x4c,0x8d,0x5c,0x24,0x60,0x49,0x8b,0x43,0xf0});
   emit({0x48,0x81,0xc4,0xc8,0,0,0,0xc3});
  }
  code=static_cast<unsigned char*>(VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(code);
  memcpy(code,bytes.data(),bytes.size());DWORD old{};assert(VirtualProtect(code,4096,PAGE_EXECUTE_READ,&old));FlushInstructionCache(GetCurrentProcess(),code,bytes.size());
  hook=safetyhook::create_mid(code+site,callback);assert(hook);
  assert(hook.original_bytes().size()>3); // Next instruction really is relocated.
 }
 uintptr_t run(uintptr_t submesh,void* list,const void* view)const{return reinterpret_cast<Fn>(code)(submesh,list,view);}
 ~BodyDrawHookFixture(){hook.reset();if(code)VirtualFree(code,0,MEM_RELEASE);}
 BodyDrawHookFixture(const BodyDrawHookFixture&)=delete;
 BodyDrawHookFixture& operator=(const BodyDrawHookFixture&)=delete;
};
