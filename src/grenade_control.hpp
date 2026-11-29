#pragma once
#include "native_identity.hpp"
#include "common/pose.hpp"
namespace thief {
struct NativePlayerSample;
// A held aim has a real release, or a cancellation. Never reinterpret a
// recenter, lost controller, menu or recycled player as a deliberate throw.
class GrenadeButton {
 NativeInputIdentity owner;uint64_t session{},epoch{},tick{};bool armed{},held{},blocked{};
public:
 struct Result {bool down{},released{},cancel{};NativeObjectIdentity cancelOwner;};
 Result update(NativeInputIdentity id,uint64_t xrSession,uint64_t bindings,bool eligible,bool ready,
               bool left,bool right,uint64_t now){
  Result result;
  const bool reset=id!=owner||xrSession!=session||bindings!=epoch||!eligible||!ready||
   (tick&&(now<tick||now-tick>250));
  if(reset){result.cancel=held;result.cancelOwner=owner.actor;armed=held=blocked=false;}
  owner=id;session=xrSession;epoch=bindings;tick=now;
  if(!eligible||!ready||!id.actor.valid())return result;
  if(left&&right){result.cancel|=held;result.cancelOwner=id.actor;held=false;blocked=true;}
  if(blocked){if(!left&&!right){blocked=false;armed=true;}return result;}
  if(!right){result.released=held;held=false;armed=true;}
  else if(armed)held=true;
  result.down=held;return result;
 }
};
bool grenadeControlReady();
bool grenadeControls(const NativePlayerSample&,NativeInputIdentity,uint64_t session,uint64_t epoch,
 bool eligible,bool ready,bool leftClick,bool rightClick,uint64_t now);
bool grenadeAiming(const NativePlayerSample&);
bool grenadeAimView(const NativePlayerSample&,circlevr::Pose&);
void setGrenadeQueryReady(bool);
void installGrenadeControl();
}
