#pragma once
#include <Windows.h>
#include <cstdint>
#include <cstring>

namespace thief {
// Called inside the native draw job: its shader and bytecode are live for
// the duration of the call. Inspect each draw afresh, without a cross-frame
// pointer cache. Isolate SEH in a leaf function with no destructible locals.
inline bool isRoughDirtDecalShader(uintptr_t draw) noexcept {
 __try {
  const auto shader=*reinterpret_cast<const uintptr_t*>(draw+0x1b0);
  if(!shader)return false;
  const auto container=*reinterpret_cast<const uintptr_t*>(shader+8);
  if(!container)return false;
  const auto bytecode=*reinterpret_cast<const uintptr_t*>(container);
  if(!bytecode)return false;
  constexpr unsigned char expected[20]{
   0x44,0x58,0x42,0x43,0x6f,0x25,0x21,0x4d,0x11,0x1a,
   0x11,0x16,0x60,0xc7,0x6d,0x70,0xa5,0x6a,0xb5,0x90};
  return std::memcmp(reinterpret_cast<const void*>(bytecode),expected,sizeof(expected))==0;
 } __except(GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION ||
            GetExceptionCode()==EXCEPTION_IN_PAGE_ERROR ?
            EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
  return false;
 }
}
}
