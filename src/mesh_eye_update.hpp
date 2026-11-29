#pragma once
#include "cinema_aircraft.hpp"
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>

namespace thief {
// MeshInstance::Update's cached path uses FrameParams::frame as its sole key.
// A pair has one simulation frame but two different ObjectToAltWorld origins.
// In particular shadow-only casters do not receive the unconditional main-view
// update. Their second eye otherwise reuses the first eye's object constants.
// Change ONLY the key of this native atomic cache; retain native allocation,
// update and synchronization. Never change FrameParams or simulation time.
struct MeshEyeUpdate {
 inline static CinemaAircraftDraw cinemaAircraft;
 static constexpr uint64_t eyeKey(uint64_t frame,unsigned eye){
  return (uint64_t(1)<<63)|(frame<<1)|eye;
 }
 static void particleModelGate(safetyhook::Context& c){
  // DrawEnvJob::Run checks geometry+20 against the real simulation frame
  // BEFORE MeshInstance::Update can check its eye-qualified object upload.
  // On a cache hit, reopen only the mesh branch with an actual opposite-eye
  // upload for this frame. The original function still owns both stamps.
  constexpr uintptr_t zeroFlag=uintptr_t(1)<<6;
  if(!(c.rflags&zeroFlag)||c.rax>=(uint64_t(1)<<62))return;
  uint32_t flags{};uintptr_t model{};uint64_t stamp{};
  if(!readField(c.rbx+4,flags)||(flags&0xb)!=0xb||
     !readField(c.rbx+gameRva(0x610,0x620),model)||!model||!readField(model+0x1d0,stamp))return;
  NativeTemporalSample sample{};
  if(!nativeEyeTemporalSample(c.rsi,sample)||sample.baseline||sample.frame!=c.rax||
     stamp!=eyeKey(sample.frame,1-sample.eye))return;
  c.rflags&=~zeroFlag;
 }
 static void restoreFrame(safetyhook::Context& c){
  // Both the unconditional and renewed cached update meet here. RBX is the
  // live MeshInstance and RDI its FrameParams. The name belongs to the mesh.
  if(!lostLegacy())cinemaAircraft.observe(c.rdi,[&] {
   const char* name{};
   std::memcpy(&name,reinterpret_cast<const void*>(c.rbx+0x178),sizeof(name));
   return name;
  });
  // R8 is also passed to the later motion/previous-transform lookup177f310.
  // Its key must remain the REAL simulation frame, not the eye-cache stamp.
  if(!(c.r8>>63))return;
  uint64_t frame{};
  if(readField(c.rdi,frame)&&((c.r8&~(uint64_t(1)<<63))>>1)==frame)c.r8=frame;
 }
 static void cacheKey(safetyhook::Context& c){
  NativeTemporalSample sample{};uintptr_t camera{};unsigned char protectedEye{};
  if(!nativeEyeTemporalSample(c.rdi,sample)||sample.eye>1||c.r8!=sample.frame||
     sample.frame>=(uint64_t(1)<<62)||
     !readField(c.rdi+gameRva(0x108b0,0x10910),camera)||
     !readField(camera+0x3e3,protectedEye)||protectedEye!=1)return;
  // This site is reached only when the caller requested cached preparation.
  // 178efd4..178efe7 performs the original lock cmpxchg / already-current skip.
  const uint64_t key=eyeKey(sample.frame,sample.eye);
  uint64_t previous{};if(!readField(c.rcx+0x1d0,previous))return;
  c.r8=key;
  const bool paired=(previous>>63)&&((previous&~(uint64_t(1)<<63))>>1)==sample.frame&&previous!=key;
  if(paired){
   static std::array<std::atomic<unsigned>,2> reports{};
   if(reports[sample.eye].fetch_add(1)<8)
    logf("mesh eye cache renewed frame=%llu eye=%u mesh=%p previousEye=%u; native cached object upload, simulation unchanged",
     sample.frame,sample.eye,(void*)c.rcx,unsigned(previous&1));
  }
 }
 static void install(uintptr_t base){
  const std::array<unsigned char,25> expected{
   0x48,0x8b,0x81,0xd0,0x01,0,0,
   0xf0,0x4c,0x0f,0xb1,0x81,0xd0,0x01,0,0,
   0x49,0x3b,0xc0,0x0f,0x84,static_cast<unsigned char>(lostLegacy()?0x48:0x47),0x09,0,0};
  std::array<unsigned char,25> actual{};
  if(!readField(base+gameRva(0x178efd4,0x1885cc4),actual)||actual!=expected){
   logf("mesh eye cache hook refused: native atomic cache signature");return;
  }
  const std::array<unsigned char,7> resume{0x48,0x8b,0x87,static_cast<unsigned char>(lostLegacy()?0x10:0xb0),static_cast<unsigned char>(lostLegacy()?0x09:0x08),0x01,0};
  std::array<unsigned char,7> found{};
  if(!readField(base+gameRva(0x178efed,0x1885cdd),found)||found!=resume){
   logf("mesh eye cache hook refused: original-frame restore signature");return;
  }
  auto* restore=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x178efed,0x1885cdd)),restoreFrame));
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x178efd4,0x1885cc4)),cacheKey));
  const bool installed=bool(*restore)&&bool(*hook);
  if(!installed){hook->reset();restore->reset();}
  logf("mesh eye cache hook installed=%d; eye-qualified native update stamp, original motion frame retained",installed);
  if(!installed)return;
  // CMP [RBX+20],RAX / JE skip / MOV EAX,[RBX+4]. Attach at the JE,
  // after the comparison and before any path has consumed the flags.
  const std::array<unsigned char,13> gate{0x48,0x39,0x43,0x20,0x0f,0x84,0x74,0x01,0,0,0x8b,0x43,0x04};
  std::array<unsigned char,13> actualGate{};
  // Verify the mesh pointer consumed by the native branch as well as the gate.
  const std::array<unsigned char,7> modelLoad{0x48,0x8b,0x8b,static_cast<unsigned char>(lostLegacy()?0x20:0x10),0x06,0,0};
  std::array<unsigned char,7> actualLoad{};
  if(!readField(base+gameRva(0x19f3b52,0x1af0bb2),actualGate)||actualGate!=gate||
     !readField(base+gameRva(0x19f3b7e,0x1af0bde),actualLoad)||actualLoad!=modelLoad){
   logf("particle mesh eye gate unavailable: DrawEnvJob signature");return;
  }
  auto* particle=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x19f3b56,0x1af0bb6)),particleModelGate));
  logf("particle mesh eye gate installed=%d",bool(*particle));
 }
};
}
