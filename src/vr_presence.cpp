#include "vr_presence.hpp"
#include "vr_presence_policy.hpp"
#include "alpha_settings.hpp"
#include "transport.hpp"
#include "controller_tracking.hpp"
#include "common/pose.hpp"
#include <mutex>
namespace thief {namespace {
std::mutex mutex;VrPresencePolicy policy;
circle::motor::hands::Snapshot visual;
circlevr::Pose headPose;
std::array<circlevr::Pose,2> relativeGrip{},relativeAim{};
bool handKnown[2]{};
circlevr::Pose pose(const XrPosef& p){return {{p.orientation.x,p.orientation.y,p.orientation.z,p.orientation.w},{p.position.x,p.position.y,p.position.z}};}
XrPosef xrPose(const circlevr::Pose& p){return {{p.orientation.x,p.orientation.y,p.orientation.z,p.orientation.w},{p.position.x,p.position.y,p.position.z}};}
void publish(){presenceState::blocked=policy.blocked();}
}
void beginVrPresence(){
 if(!alphaEnabled()||alphaFlatTestEnabled()||cinemaGame())return;
 std::lock_guard lock(mutex);policy={};visual={};headPose={};handKnown[0]=handKnown[1]=false;
 presenceState::headKnown=false;presenceState::blocked=true;presenceState::active=true;
}
void endVrPresence(){std::lock_guard lock(mutex);presenceState::active=false;presenceState::headKnown=false;presenceState::blocked=false;policy={};visual={};}
void updateVrPresence(bool focused,bool visible,bool headValid,const XrPosef& head,const circle::motor::hands::Snapshot& raw){
 if(!presenceState::active)return;
 std::lock_guard lock(mutex);const auto now=GetTickCount64();
 if(headValid){headPose=pose(head);presenceState::headKnown=true;}
 const bool handsReady=!alphaSettings().controllers||(raw.focused&&raw.hands[0].tracked&&raw.hands[1].tracked);
 const bool wasBlocked=policy.blocked();
 policy.tracking(focused&&visible&&headValid,now);
 if(raw.session&&visual.session&&raw.session!=visual.session){visual={};handKnown[0]=handKnown[1]=false;}
 visual.session=raw.session?raw.session:visual.session;visual.bindingsEpoch=raw.bindingsEpoch?raw.bindingsEpoch:visual.bindingsEpoch;
 visual.sequence=raw.sequence;visual.time=raw.time;visual.head=xrPose(headPose);visual.headTracked=presenceState::headKnown;
 for(unsigned h=0;h<2;++h){
  if(headValid&&raw.focused&&raw.hands[h].tracked){
   visual.hands[h]=raw.hands[h];relativeGrip[h]=circlevr::compose(circlevr::inverse(headPose),pose(raw.hands[h].grip));
   relativeAim[h]=raw.hands[h].aimTracked?circlevr::compose(circlevr::inverse(headPose),pose(raw.hands[h].aim)):relativeGrip[h];handKnown[h]=true;
  }else if(!handKnown[h]){
   relativeGrip[h]={{0,0,0,1},{h?.18f:-.18f,-.3f,-.4f}};relativeAim[h]=relativeGrip[h];
  }
  // Pose-only fallback: keep a lost hand quiet relative to the head. Never
  // publish cached trigger/stick/button values as gameplay input.
  visual.hands[h].grip=xrPose(circlevr::compose(headPose,relativeGrip[h]));
  visual.hands[h].aim=xrPose(circlevr::compose(headPose,relativeAim[h]));
  visual.hands[h].tracked=visual.hands[h].aimTracked=presenceState::headKnown;
  visual.hands[h].velocity={};visual.hands[h].velocityValid=false;
 }
 publish();if(wasBlocked!=policy.blocked())logf("VR presence inputs %s; focus=%d head=%d hands=%d, head recovery100ms; controller sleep never pauses or blocks the other hand",policy.blocked()?"held":"ready",focused,headValid,handsReady);
}
void applyVrPresenceInput(XINPUT_GAMEPAD& pad){
 if(!presenceState::active)return;
 std::lock_guard lock(mutex);policy.expire(GetTickCount64());publish();
 // Keep only an actual pause-button intent at this boundary. Never fabricate
 // START on loss/recovery or swallow a manual gamepad pause during recovery.
 if(policy.blocked()){const WORD manualPause=pad.wButtons&XINPUT_GAMEPAD_START;pad={};pad.wButtons=manualPause;}
}
circle::motor::hands::Snapshot visualControllerSnapshot(){
 if(!presenceState::active)return circle::motor::hands::latest();
 std::lock_guard lock(mutex);auto out=visual;out.tick=GetTickCount64();out.focused=presenceState::headKnown;return out;
}
namespace hands {
Snapshot latest(){auto raw=circle::motor::hands::latest();if(vrInputSuspended()){raw.focused=false;raw.hands={};raw.headTracked=false;}return raw;}
Snapshot atTime(XrTime time){return vrInputSuspended()?Snapshot{}:circle::motor::hands::atTime(time);}
Snapshot visualLatest(){return visualControllerSnapshot();}
}
}
