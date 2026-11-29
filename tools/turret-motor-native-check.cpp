#include <Windows.h>
#include <safetyhook.hpp>
#include "turret_control.hpp"
#include <array>
#include <fstream>
#include <stdexcept>
#include <cstdio>
#include <cstring>
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
bool active{};float axis{};unsigned calls{};
void motor(safetyhook::Context& c){++calls;if(!active)return;float target{};
 if(thief::turretMotorTarget(c.xmm3.f32[0],c.xmm1.f32[0],axis,target)){
  c.xmm0.f32[0]=target;memcpy((void*)(c.rdi+0xc64),&target,4);
 }}
}
int main(){try{
 std::array<unsigned char,0x3d> native{};std::ifstream file("research/grenade-turret-r075/turret-motor.bin",std::ios::binary);
 file.read((char*)native.data(),native.size());require(bool(file),"native yaw fixture present");
 require(!memcmp(native.data()+0x14,"\xc4\xc1\x72\x5f\xd1\xc5\xfa\x5c\xcb",9),"hook at actual yaw clamp boundary");
 auto* code=(unsigned char*)VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE);require(code,"native fixture allocation");
 // Win64 wrapper: (gun RCX, dt XMM1, rate XMM2). Preserve RDI and all
 // nonvolatile XMM registers used by the original native block.
 const unsigned char entry[]{0x57,0x48,0x83,0xec,0x60,0x48,0x8b,0xf9,
  0xc5,0xf8,0x29,0x74,0x24,0x20,0xc5,0xf8,0x29,0x7c,0x24,0x30,0xc5,0x78,0x29,0x4c,0x24,0x40,
  0xc5,0xf8,0x28,0xf2,0xc5,0xf8,0x28,0xc1,0xc4,0x41,0x30,0x57,0xc9,
  0xb8,0x00,0x00,0x00,0x80,0xc5,0xf9,0x6e,0xf8}; // XMM7 sign bit for negative clamp
 const unsigned char exit[]{0xc5,0xf8,0x28,0x74,0x24,0x20,0xc5,0xf8,0x28,0x7c,0x24,0x30,
  0xc5,0x78,0x28,0x4c,0x24,0x40,0x48,0x83,0xc4,0x60,0x5f,0xc3};
 memcpy(code,entry,sizeof(entry));memcpy(code+sizeof(entry),native.data(),native.size());memcpy(code+sizeof(entry)+native.size(),exit,sizeof(exit));
 FlushInstructionCache(GetCurrentProcess(),code,4096);
 auto hook=safetyhook::create_mid(code+sizeof(entry)+0x14,motor);require(bool(hook),"real motor instruction SafetyHook relocation");
 std::array<unsigned char,0xd00> gun{};auto& actual=*reinterpret_cast<float*>(gun.data()+0xc5c);auto& desired=*reinterpret_cast<float*>(gun.data()+0xc64);
 using Step=void(*)(void*,float,float);auto step=reinterpret_cast<Step>(code);
 active=false;actual=0;desired=.0232f;step(gun.data(),.0222f,1.0472f);require(actual>.023f,"negative control reproduces native chase of stale animated muzzle");
 desired=0;step(gun.data(),.0222f,1.0472f);require(std::abs(actual)<.00001f,"negative control reproduces idle alternating yaw");
 active=true;axis=0;actual=.4f;
 for(int n=0;n<1000;++n){desired=actual+(n%2?.0232f:-.0232f);step(gun.data(),.0222f,1.0472f);require(actual==.4f&&desired==actual,"neutral motor cannot chase animated muzzle");}
 unsigned cases{};
 for(float dt:{0.f,.0111f,.0222f,.04f,.5f})for(float rate:{0.f,1.0472f,1.7453f})for(float input:{-1.f,-.3f,0.f,.3f,1.f}){
  axis=input;actual=.4f;desired=-2.f;step(gun.data(),dt,rate);
  const float expected=.4f+input*std::min(dt*rate,.087266463f);
  require(std::abs(actual-expected)<.00001f,"actual game clamp respects analog rate and bounded step");++cases;
 }
 axis=0;const auto before=actual;desired=-3.f;step(gun.data(),.0222f,1.0472f);require(actual==before,"release stops in same simulation update");
 require(bool(hook.disable()),"native hook teardown");VirtualFree(code,0,MEM_RELEASE);
 printf("Native turret motor: %u rate/dt/axis cases, 1000 measured stale-muzzle oscillations, negative controls, release and real hook ABI passed (%u calls).\n",cases,calls);return 0;
}catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
