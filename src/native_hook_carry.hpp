#pragma once
#include "native_identity.hpp"
#include <array>

namespace thief {
enum class NativeHookCarry {Unknown,None,Active};
// PlayerHookController owns pickup/held handles +120/+130. Its drop update
// e036d0 requires ordinary Move (or Swim); our free Crouch both swallows B
// and prevents that native gate. +210 is a remembered hook, NOT possession.
// Read only current generational handles; allocated controllers alone are
// not evidence of carrying, and relocating a hook never ends its lifetime.
template<class Read> NativeHookCarry nativeHookCarry(uintptr_t base,uintptr_t player,Read&& read,bool legacy=false){
 uintptr_t control{},vt{},owner{},again{};NativeObjectIdentity pending{},held{};
 if(!base||!player||!read(player+(legacy?0x1d68:0x1b08),control)||!control||!read(control,vt)||vt!=base+(legacy?0x2a288d8:0x28daf98)||
    !read(control+0x108,owner)||owner!=player||!read(control+0x120,pending)||!read(control+0x130,held))return NativeHookCarry::Unknown;
 bool active{};
 for(auto id:std::array{pending,held}){
  if(!id.handle&&!id.generation)continue;
  const auto hook=resolveNativeIdentity(id,read);
  if(!hook||!read(hook,vt)||vt!=base+(legacy?0x29bd3b8:0x2874888))return NativeHookCarry::Unknown;
  active=true;
 }
 NativeObjectIdentity pendingAgain{},heldAgain{};
 if(!read(player+(legacy?0x1d68:0x1b08),again)||again!=control||!read(control+0x108,owner)||owner!=player||
    !read(control+0x120,pendingAgain)||pendingAgain!=pending||!read(control+0x130,heldAgain)||heldAgain!=held)return NativeHookCarry::Unknown;
 return active?NativeHookCarry::Active:NativeHookCarry::None;
}
}
