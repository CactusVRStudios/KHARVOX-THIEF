#include "melee_pose.hpp"
#include "melee_pose_policy.hpp"
#include "first_person.hpp"
#include "alpha_settings.hpp"
#include <mutex>

namespace thief {namespace {
std::mutex poseMutex;PhysicalMeleePose pose;
bool fresh(const hands::Snapshot& s,uint64_t now){
 return s.focused&&s.headTracked&&s.tick&&now>=s.tick&&now-s.tick<=100&&
  s.hands[0].tracked&&s.hands[1].tracked&&!s.hands[0].menu&&!s.hands[1].menu;
}
}
bool equippedDuelSaber(const NativePlayerSample& p){
 const std::string_view state(p.state);
 if(state!=".?AVStrafeMelee@Player@@"&&state!=".?AVMelee@Player@@")return false;
 const auto owner=playerIdentity(p);
 const auto read=[](uintptr_t at,auto& value){return readField(at,value);};
 if(!p.player||!owner.valid()||resolveNativeIdentity(owner,read)!=p.player)return false;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 uintptr_t anim{},vt{},actor{};NativeObjectIdentity held{},parent{};uint32_t type{};
 if(!readField(p.player+0x1b90,anim)||!anim||!readField(anim,vt)||vt!=base+0x28f90f0||
    !readField(anim+0x10,actor)||actor!=p.player||!readField(anim+0x30,held.handle)||!readField(anim+0x38,held.generation))return false;
 const auto prop=resolveNativeIdentity(held,read);
 return prop&&readField(prop,vt)&&vt==base+0x2949130&&readField(prop+0x820,type)&&
  (type==0xcea16262||type==0x234037ee)&& // avery-saber / tew-saber
  readField(prop+0x4c0,parent.handle)&&readField(prop+0x4c8,parent.generation)&&parent==owner;
}
void updatePhysicalMeleePose(const NativePlayerSample& p,const hands::Snapshot& s,bool eligible,bool fired,uint64_t now){
 const auto identity=playerInputIdentity(p,firstPersonRecenterSerial());
 std::lock_guard lock(poseMutex);
 pose.update(identity,s.session,s.bindingsEpoch,p.state,eligible&&p.player&&fresh(s,now),fired,now);
}
bool physicalMeleePoseActive(const NativePlayerSample& p){
 if(!p.player||p.body!=BodyContext::Melee||alphaFlatTestEnabled()||!alphaSettings().physicalMelee)return false;
 const auto s=hands::latest();const auto now=GetTickCount64();if(!fresh(s,now))return false;
 const auto identity=playerInputIdentity(p,firstPersonRecenterSerial());
 std::lock_guard lock(poseMutex);
 return pose.allows(identity,s.session,s.bindingsEpoch,p.state,now);
}
}
