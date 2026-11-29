#pragma once
#include "transport.hpp"
#include <array>
#include <cstring>
// Read-only evidence, NEVER a license to call or patch these functions.
// RVAs are from this build's unwind-backed string xrefs, not guessed file offsets.
inline void inspectEngineCandidates() {
 struct Candidate { const char* name; size_t rva; std::array<unsigned char,16> bytes; };
 const Candidate candidates[]={
  {"PostRenderCameraFinalized owner",0x157740,{0x48,0x8b,0xc4,0x55,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xec,0x20}},
  {"RenderFrameJob reference owner",0x13e060,{0x48,0x8b,0xc4,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xec,0x60}},
  {"Cinema UpdateLocation reference owner",0x6caaf0,{0x4c,0x8b,0xdc,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xec,0x80}},
  {"RenderFrameUpdate reference owner",0x15ea7c0,{0x48,0x8b,0xc4,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xec,0xa0,0x0f,0,0}}
 };
 auto base=reinterpret_cast<const unsigned char*>(GetModuleHandleW(nullptr));
 for(auto& c:candidates){std::array<unsigned char,16> actual{};SIZE_T read{};MEMORY_BASIC_INFORMATION mbi{};
  auto address=base+c.rva;bool readable=ReadProcessMemory(GetCurrentProcess(),address,actual.data(),actual.size(),&read)&&read==actual.size();
  VirtualQuery(address,&mbi,sizeof(mbi));bool executable=mbi.State==MEM_COMMIT && (mbi.Protect & (PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY));
  logf("engine candidate '%s' rva=%zx address=%p bytesMatch=%d executable=%d semanticHookValidated=0",c.name,c.rva,address,readable&&actual==c.bytes,executable);
 }
}
