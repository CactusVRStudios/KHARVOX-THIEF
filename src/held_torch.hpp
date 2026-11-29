#pragma once
#include "native_identity.hpp"

namespace thief {
// The flame torch is a separate attachment from the flashlight on the belt.
template<class Read> NativeObjectIdentity leftHandTorch(uintptr_t base,uintptr_t player,NativeObjectIdentity owner,Read read,bool legacy=false){
 uintptr_t controller{},vtable{},actor{},locators{},entries{};uint32_t count{},tag{};uint8_t index{};
 NativeObjectIdentity torch{},parent{};
 if(!player||!owner.valid()||!read(player+(legacy?0x1ff0:0x1d90),controller)||!controller||
    !read(controller,vtable)||vtable!=base+(legacy?0x2a23ea8:0x28d6998)||!read(controller+8,actor)||actor!=player||
    !read(controller+0x1b8,torch.handle)||!read(controller+0x1c0,torch.generation))return {};
 const auto object=resolveNativeIdentity(torch,read);
 if(!object||!read(object,vtable)||(vtable!=base+(legacy?0x291d808:0x27d9900)&&vtable!=base+(legacy?0x29c2460:0x28795f0))||
    !read(object+(legacy?0x4e0:0x4c0),parent.handle)||!read(object+(legacy?0x4e8:0x4c8),parent.generation)||parent!=owner||
    !read(object+(legacy?0x688:0x678),index)||!read(player+0x1e0,locators)||!locators||
    !read(locators+4,count)||index>=count||count>1024||!read(locators+8,entries)||!entries||
    !read(entries+size_t(index)*48+32,tag)||tag!=0xe446a2ce)return {};
 return torch;
}
}
