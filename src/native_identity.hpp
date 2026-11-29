#pragma once
#include <cstdint>
namespace thief {
// Process handle node + generation identifies a native lifetime. The object
// stored at node+8 may relocate; never retain that address as identity.
struct NativeObjectIdentity {
 uintptr_t handle{};uint32_t generation{};
 bool operator==(const NativeObjectIdentity&)const=default;
 constexpr bool valid()const{return handle&&generation;}
 constexpr bool matches(uintptr_t node,uint32_t gen)const{return valid()&&handle==node&&generation==gen;}
};
struct NativeInputIdentity {
 NativeObjectIdentity actor;uint64_t recenter{};
 bool operator==(const NativeInputIdentity&)const=default;
};
template<class Player> constexpr NativeObjectIdentity playerIdentity(const Player& p){return {p.handle,p.generation};}
template<class Player> constexpr NativeInputIdentity playerInputIdentity(const Player& p,uint64_t recenter){return {playerIdentity(p),recenter};}
// Read-only resolution. Native type, owner/component and current-frame checks
// still belong at each use site. A recycled handle must never resolve an old ID.
template<class Read> uintptr_t resolveNativeIdentity(NativeObjectIdentity id,Read&& read){
 uintptr_t object{},again{};uint32_t generation{};
 return id.valid()&&read(id.handle+8,object)&&object&&read(object+0xbc,generation)&&generation==id.generation&&
  read(id.handle+8,again)&&again==object?object:0;
}
}
