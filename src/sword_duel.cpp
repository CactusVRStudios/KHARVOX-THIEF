#include "sword_duel.hpp"
#include "scene_state.hpp"
#include <safetyhook.hpp>
#include <mutex>

namespace thief {namespace {
std::mutex windowMutex;
SwordDuelWindow window;

void onBroadcast(safetyhook::Context& c){
 const auto id=uint32_t(c.rbx);
 const auto event=swordDuelEvent(id);
 if(event==DuelEvent::Other)return;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 NativeObjectIdentity camera{};
 if(!readField(base+0x68af530,camera))return;
 const auto manager=resolveNativeIdentity(camera,[](uintptr_t at,auto& value){return readField(at,value);});
 const auto actor=playerIdentity(observeNativePlayer(manager,false));
 if(!actor.valid())return;
 std::lock_guard lock(windowMutex);
 window.observe(actor,event);
 logf("ALPHA duel event=%08x phase=%u actor=%p generation=%u",id,unsigned(window.phase),reinterpret_cast<void*>(actor.handle),actor.generation);
}
}
DuelPhase swordDuelPhase(NativeObjectIdentity actor,bool equipped,bool suspended){
 std::lock_guard lock(windowMutex);
 if((!equipped&&!suspended)||(actor.valid()&&actor!=window.owner))window={};
 if(!equipped)return DuelPhase::Inactive;
 return actor.valid()&&actor==window.owner?window.phase:DuelPhase::Guard;
}
void installSwordDuelEvents(){
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 // broadcast-event has decoded its first argument into EBX and filled the
 // event record at [rbp-80h]. Observe immediately before native dispatch.
 constexpr unsigned char expected[]{0x4c,0x8d,0x45,0x80,0x33,0xd2,0xe8,0x12,0xb3,0x37,0x00};
 unsigned char actual[sizeof(expected)]{};
 if(!readMemory(base+0x180c9a3,actual,sizeof(actual))||memcmp(actual,expected,sizeof(actual))){
  logf("ALPHA duel event observer signature mismatch");return;
 }
 static auto hook=safetyhook::create_mid(reinterpret_cast<void*>(base+0x180c9a3),onBroadcast);
 logf("ALPHA duel event observer installed=%d",bool(hook));
}
}
