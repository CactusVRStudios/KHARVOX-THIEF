#include "decal_shader_identity.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
void need(bool value){if(!value)std::abort();}
int main(){
 std::array<uintptr_t,56> draw{};
 uintptr_t shader[2]{};
 uintptr_t container{};
 unsigned char bytes[20]{0x44,0x58,0x42,0x43,0x6f,0x25,0x21,0x4d,0x11,0x1a,0x11,0x16,0x60,0xc7,0x6d,0x70,0xa5,0x6a,0xb5,0x90};
 const auto address=reinterpret_cast<uintptr_t>(draw.data());
 draw[0x1b0/8]=reinterpret_cast<uintptr_t>(shader);
 shader[1]=reinterpret_cast<uintptr_t>(&container);
 container=reinterpret_cast<uintptr_t>(bytes);
 need(thief::isRoughDirtDecalShader(address));
 for(unsigned i=0;i<20;++i){bytes[i]^=1;need(!thief::isRoughDirtDecalShader(address));bytes[i]^=1;}
 need(thief::isRoughDirtDecalShader(address));
 auto* page=VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_NOACCESS);
 need(page!=nullptr);
 container=reinterpret_cast<uintptr_t>(page);need(!thief::isRoughDirtDecalShader(address));
 shader[1]=reinterpret_cast<uintptr_t>(page);need(!thief::isRoughDirtDecalShader(address));
 draw[0x1b0/8]=reinterpret_cast<uintptr_t>(page);need(!thief::isRoughDirtDecalShader(address));
 need(!thief::isRoughDirtDecalShader(reinterpret_cast<uintptr_t>(page)));
 need(!thief::isRoughDirtDecalShader(0));
 VirtualFree(page,0,MEM_RELEASE);
 std::puts("PASS: complete shader identity, mutation, inaccessible chain and bytecode");
}
