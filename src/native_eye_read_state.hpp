#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <Windows.h>

namespace thief {
// Only used for the two 64-bit fields in a currently bound FrameParams.
// Recording workers own that block during the draw. Keep the native frame,
// camera and publication checks even when the draw temporarily swaps cameras.
inline bool readBoundEyeWord(uintptr_t address,void* out,size_t size) noexcept {
 if(!address||size!=sizeof(uint64_t))return false;
 __try {
  std::memcpy(out,reinterpret_cast<const void*>(address),sizeof(uint64_t));
  return true;
 } __except(GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION ||
            GetExceptionCode()==EXCEPTION_IN_PAGE_ERROR ?
            EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
  return false;
 }
}
struct NativeEyeReadSample {
 uint64_t version{},frame{},epoch{};
 uintptr_t params{},camera{};
 unsigned eye{};
 bool active{},baseline{},stream{},previousViewValid{},cinema{},nativeHandFocus{};
};
// Read-only identity, never GPU ownership. Writers are serialized by State::mutex.
// All fields are atomic and sequentially consistent: a reader cannot accept
// fields from different publications under one even version (no C++ data race,
// no reliance on x86 ordering or on render jobs staying on one OS thread).
class NativeEyeReadState {
 std::atomic<uint64_t> version{},frame{},epoch{};
 std::atomic<uintptr_t> params{},camera{};
 std::atomic<unsigned> eye{},flags{};
public:
 void publish(const NativeEyeReadSample& s){
  ++version;
  frame=s.frame;epoch=s.epoch;params=s.params;camera=s.camera;eye=s.eye;
  flags=unsigned(s.active)|(unsigned(s.baseline)<<1)|(unsigned(s.stream)<<2)|(unsigned(s.previousViewValid)<<3)|(unsigned(s.cinema)<<4)|(unsigned(s.nativeHandFocus)<<5);
  ++version;
 }
 bool read(NativeEyeReadSample& s)const{
  for(unsigned attempt=0;attempt<4;++attempt){
   const auto v=version.load();if(v&1)continue;
   NativeEyeReadSample candidate{};candidate.version=v;
   candidate.frame=frame.load();candidate.epoch=epoch.load();candidate.params=params.load();candidate.camera=camera.load();candidate.eye=eye.load();
   const auto f=flags.load();candidate.active=f&1;candidate.baseline=f&2;candidate.stream=f&4;candidate.previousViewValid=f&8;candidate.cinema=f&16;candidate.nativeHandFocus=f&32;
   if(current(v)){s=candidate;return true;}
  }
  return false; // A transition is never permission to use another eye's data.
 }
 bool current(uint64_t v)const{return !(v&1)&&version.load()==v;}
 template<class Reader> bool validated(uintptr_t p,NativeEyeReadSample& s,Reader&& readMemory,bool rejectBaseline=false,uintptr_t cameraOffset=0x108b0)const{
  NativeEyeReadSample candidate{};uint64_t actualFrame{};uintptr_t actualCamera{};
  if(!read(candidate)||!candidate.active||candidate.eye>1||p!=candidate.params||!p||
     (rejectBaseline&&candidate.baseline)||
     !readMemory(p,&actualFrame,sizeof(actualFrame))||actualFrame!=candidate.frame||
     !readMemory(p+cameraOffset,&actualCamera,sizeof(actualCamera))||actualCamera!=candidate.camera||
     !current(candidate.version))return false;
  s=candidate;return true;
 }
};
}
