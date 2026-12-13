// Native adaptation of Shaak4's crouched tall-grass handling, community-vr-1.3.
// This option is separate from the launcher's unrestricted stealth cheat.
#include "grass_cover.hpp"
#include "scene_state.hpp"
#include <safetyhook.hpp>
#include <atomic>

namespace thief::grass {
namespace {
std::atomic<bool> enabled{};
uintptr_t base(){return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}
template<size_t N> bool matches(uintptr_t rva,const char (&bytes)[N]){
 char code[N-1]{};
 return readMemory(base()+rva,code,sizeof(code))&&!std::memcmp(code,bytes,sizeof(code));
}
uintptr_t liveState(const Contact& sample){
 const auto player=resolveNativeIdentity(sample.owner.actor,[](uintptr_t p,auto& out){return readField(p,out);});
 uintptr_t state{},vt{};
 if(!player||player!=sample.actor||!readField(player+gameRva(0x4740,0x4a70),state)||!state||
    !readField(state,vt))return 0;
 return vt-base();
}
void query(safetyhook::Context& c){
 if(!enabled)return;
 const auto sample=snapshot();
 if(sample.actor!=c.rbx||!sample.current(GetTickCount64()))return;
 if(sample.crouched){
  std::lock_guard lock(guard);
  if(contact.owner==sample.owner)contact.observe(c.rbx,(c.rax&0xff)!=0,GetTickCount64());
 }else if(c.rax&0xff){
  // Filter the local grass query result only at this caller. Leave the shared
  // engine predicate and all non-player queries alone.
  const auto state=liveState(sample);
  if(state!=gameRva(0x28e3368,0x2a30780)&&state!=gameRva(0x28da3f8,0x2a27780))return;
  uintptr_t controller{},actor{};uint32_t request{};
  if(readField(sample.actor+gameRva(0x1d30,0x1f90),controller)&&controller&&
     readField(controller+0x108,actor)&&actor==sample.actor&&
     readField(controller+0x120,request)&&!request)c.rax&=~uintptr_t(0xff);
 }
}
bool covered(NativeObjectIdentity id){
 const auto sample=snapshot();
 return sample.covered(id,GetTickCount64())&&liveState(sample)==gameRva(0x28cbdc8,0x2a19460);
}
void acquisition(safetyhook::Context& c){
 if(enabled&&covered({c.r14,uint32_t(c.rbp)}))c.xmm6.f32[0]=0.f;
}
void stimulus(safetyhook::Context& c){
 NativeObjectIdentity target{};
 if(enabled&&c.rbp&&readField(c.rbp+0xa0,target.handle)&&readField(c.rbp+0xa8,target.generation)&&
    covered(target))c.rip=base()+0x601bd1; // U4's existing early return
}
}
void install(){
 if(!alphaSettings().gestureTraversal||gameBinary()==GameBinary::Unknown)return;
 const auto site=gameRva(0xc19c22,0xc987c2),result=gameRva(0x39a148,0x3bf718);
 const bool valid=lostLegacy()?
  matches(site-6,"\xff\x90\x90\x00\x00\x00\x80\xbb\x49\x1b\x00\x00\x00\x0f\xb6\xf8")&&
  matches(0xc989af,"\x4c\x8d\x05\xc2\x10\xd7\x01"):
  matches(site-6,"\xff\x90\x90\x00\x00\x00\x80\xbb\xe9\x18\x00\x00\x00\x0f\xb6\xf8")&&
  matches(0xc19e0f,"\x4c\x8d\x05\xd2\x2e\xca\x01");
 if(!valid||!matches(result,"\xc5\xf8\x28\xc6\x48\x8b\x8c\x24\x60\x04\x00\x00")){
  logf("Free Climb grass signatures did not match. Leaving native behavior.");return;
 }
 static auto* predicate=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base()+site),query));
 static auto* visual=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base()+result),acquisition));
 enabled=bool(*predicate)&&bool(*visual);
 bool extra=false;
 if(enabled&&!lostLegacy()&&matches(0x601ab0,"\x48\x85\xd2\x0f\x84\x18\x01\x00\x00\x48\x8b\xcd\xe8\xff\x39\x00\x00")&&
    matches(0x601bd1,"\x48\x8b\x5c\x24\x70\x48\x8b\x6c\x24\x78")){
  static auto* guardVision=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base()+0x601ab9),stimulus));
  extra=bool(*guardVision);
 }
 logf("Free Climb tall grass ready=%d extra U4 visual filter=%d",enabled.load(),extra);
}
}
