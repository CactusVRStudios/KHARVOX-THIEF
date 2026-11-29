#pragma once
#include "native_identity.hpp"
#include <array>
#include <string_view>

namespace thief {
// The Scotland light puzzle has three authored rear-view camera objects.
// Fixed alone is NOT a puzzle: ledge jumps and the TV game also use it.
inline bool lightPuzzleCameraObject(std::string_view name,uint32_t id){
 return (name=="camera-obj-libra-1"&&id==0xbd956636)||
        (name=="camera-obj-libra-2"&&id==0xb0d640ef)||
        (name=="camera-obj-libra-3"&&id==0xb4175d58);
}
// Fixed::Update1e39b90 resolves its authored locator at +368/+36c through
// the transform registry. Follow that LIVE reference, not an allocated puzzle
// object or a remembered player state. SimpleObject::GetJointCache1ab6f90
// gives the root record via +238 -> +2c/+48; prove this is that same record.
// All accesses are read-only; generational handles are re-resolved every call.
template<class Read>
bool readLightPuzzleCamera(uintptr_t base,NativeObjectIdentity camera,uintptr_t expectedCamera,
                          NativeObjectIdentity player,uintptr_t expectedPlayer,Read&& read){
 if(!base||!expectedCamera||!expectedPlayer||
    resolveNativeIdentity(camera,read)!=expectedCamera||resolveNativeIdentity(player,read)!=expectedPlayer)return false;
 uintptr_t vt{},node{},point{},owner{},joints{},jointOwner{},records{};
 uint32_t index{},generation{},actual{},id{},count{},root{};
 NativeObjectIdentity target{},object{};
 std::array<char,32> name{};
 if(!read(expectedCamera,vt)||vt!=base+0x283f4c8||
    !read(expectedCamera+0xa8,node)||node!=camera.handle||
    !read(expectedCamera+0x108,target.handle)||!read(expectedCamera+0x110,target.generation)||target!=player||
    !read(expectedCamera+0x368,index)||index>=0x100000||
    !read(expectedCamera+0x36c,generation)||!generation||
    !read(base+0x36d4080+uintptr_t(index)*8,point)||!point||
    !read(point+0x50,actual)||actual!=generation||
    !read(point+0x68,owner)||!owner||!read(owner,vt)||vt!=base+0x27db790||
    !read(owner+0xa8,object.handle)||!read(owner+0xbc,object.generation)||
    resolveNativeIdentity(object,read)!=owner||
    !read(owner+8,name)||name.back()!=0||!read(owner+0xd8,id)||!lightPuzzleCameraObject(name.data(),id)||
    !read(owner+0x238,joints)||!joints||!read(joints+8,jointOwner)||jointOwner!=owner||
    !read(joints+0x10,count)||!count||count>4096||!read(joints+0x2c,root)||root>=count||
    !read(joints+0x48,records)||!records||records+uintptr_t(root)*0x100!=point)return false;
 uintptr_t samePoint{},sameOwner{};uint32_t sameIndex{},sameGeneration{};NativeObjectIdentity sameTarget{};
 return read(expectedCamera+0x368,sameIndex)&&sameIndex==index&&
  read(expectedCamera+0x36c,sameGeneration)&&sameGeneration==generation&&
  read(base+0x36d4080+uintptr_t(index)*8,samePoint)&&samePoint==point&&
  read(point+0x50,actual)&&actual==generation&&read(point+0x68,sameOwner)&&sameOwner==owner&&
  read(expectedCamera+0x108,sameTarget.handle)&&read(expectedCamera+0x110,sameTarget.generation)&&sameTarget==player&&
  resolveNativeIdentity(object,read)==owner&&resolveNativeIdentity(camera,read)==expectedCamera&&
  resolveNativeIdentity(player,read)==expectedPlayer;
}
// TLL has one lockpick HUD slot. It keeps the lifetime of the interaction
// piece until ClearLockPickWidget, including while the stick is centered.
template<class Read>
NativeObjectIdentity readLockpick(uintptr_t base,uintptr_t camera,NativeObjectIdentity player,Read read){
 uintptr_t hud{},currentHud{},vtable{};uint8_t active{};NativeObjectIdentity piece{},check{},target{};
 if(!base||!camera||!player.valid()||
    !read(base+0x3ef1f20,hud)||!hud||!read(hud+0x2ecd,active)||active!=1||
    !read(camera+0x108,target.handle)||!read(camera+0x110,target.generation)||target!=player||
    !read(hud+0x2e78,piece.handle)||!read(hud+0x2e80,piece.generation))return {};
 const auto object=resolveNativeIdentity(piece,read);
 if(!object||!read(object,vtable)||vtable!=base+0x29b7400||
    !read(hud+0x2e78,check.handle)||!read(hud+0x2e80,check.generation)||check!=piece||
    !read(hud+0x2ecd,active)||active!=1||!read(base+0x3ef1f20,currentHud)||currentHud!=hud||
    !read(camera+0x108,target.handle)||!read(camera+0x110,target.generation)||target!=player)return {};
 return piece;
}

}
