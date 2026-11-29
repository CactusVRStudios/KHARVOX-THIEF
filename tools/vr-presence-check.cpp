#include "vr_presence_policy.hpp"
#include "vr_presence.hpp"
#include "controller_tracking.hpp"
#include "common/pose.hpp"
#include <stdexcept>
#include <cstdio>
#include <cmath>
namespace circle::motor::hands {
Snapshot fixture;
Snapshot latest(){return fixture;}
Snapshot atTime(XrTime){return fixture;}
}
void logf(const char*,...){}
void require(bool v,const char* message){if(!v)throw std::runtime_error(message);}
int main(){try{
 thief::VrPresencePolicy p;
 p.tracking(true,1000);p.tracking(true,1099);require(p.blocked(),"head recovery waits briefly");
 p.tracking(true,1100);require(!p.blocked(),"head input available after100ms");
 p.expire(1351);require(p.blocked(),"stalled XR worker cannot replay input");
 p.tracking(true,1400);p.tracking(true,1500);require(!p.blocked(),"input recovers without a pause handshake");
 p.expire(1499);require(p.blocked(),"clock discontinuity clears availability");

 // Exercise the actual provider/neutral-input adapter with tracked poses.
 SetEnvironmentVariableA("THIEF_ALPHA","1");SetEnvironmentVariableA("THIEF_ALPHA_FLAT_TEST","0");
 auto& raw=circle::motor::hands::fixture;
 raw.focused=true;raw.session=7;raw.bindingsEpoch=3;raw.tick=GetTickCount64();
 XrPosef head{{0,0,0,1},{0,1.7f,0}};
 for(unsigned h=0;h<2;++h){auto& hand=raw.hands[h];hand.tracked=hand.aimTracked=true;
  hand.grip=hand.aim={{0,0,0,1},{h?.2f:-.2f,1.4f,-.4f}};hand.squeeze=.8f;hand.trigger=1;hand.stick={.5f,1};}
 thief::beginVrPresence();thief::updateVrPresence(true,true,true,head,raw);
 Sleep(110);raw.tick=GetTickCount64();thief::updateVrPresence(true,true,true,head,raw);
 require(!thief::vrInputSuspended()&&thief::hands::latest().hands[1].trigger==1,"tracked live input passes after stability");
 const auto before=thief::hands::visualLatest();
 // A sleeping hand cannot globally disable the other hand or request pause.
 for(unsigned missing=0;missing<2;++missing){
  for(unsigned h=0;h<2;++h)raw.hands[h]=before.hands[h];
  raw.hands[missing]={};raw.tick=GetTickCount64();thief::updateVrPresence(true,true,true,head,raw);
  require(!thief::vrInputSuspended()&&thief::hands::latest().hands[1-missing].tracked&&!thief::hands::latest().hands[missing].tracked,"sleep is per hand");
  XINPUT_GAMEPAD pad{};pad.wButtons=XINPUT_GAMEPAD_Y;thief::applyVrPresenceInput(pad);
  require(pad.wButtons==XINPUT_GAMEPAD_Y,"sleep preserves QTE input without generating pause");
  pad.wButtons=XINPUT_GAMEPAD_START;thief::applyVrPresenceInput(pad);
  require(pad.wButtons==XINPUT_GAMEPAD_START,"manual pause survives other hand sleep");
 }
 raw.hands={};
 for(unsigned i=0;i<25;++i){
  raw.tick=GetTickCount64();thief::updateVrPresence(true,true,true,head,raw);
  XINPUT_GAMEPAD pad{};thief::applyVrPresenceInput(pad);
  require(!pad.wButtons&&!thief::vrInputSuspended(),"both hands asleep never pause films/gameplay or block head tracking");Sleep(10);
 }
 raw.focused=false;thief::updateVrPresence(false,false,false,{},raw);
 const auto lost=thief::hands::latest(),held=thief::hands::visualLatest();
 require(thief::retainVrPresentation()&&!lost.focused&&!lost.hands[1].tracked&&!lost.hands[1].trigger,"head loss retains VR without stale actions");
 require(held.focused&&held.hands[0].tracked&&held.hands[1].tracked,"visual poses survive tracking loss");
 for(unsigned i=0;i<120;++i){
  XINPUT_GAMEPAD pad{};pad.bRightTrigger=255;pad.sThumbLY=32767;pad.wButtons=XINPUT_GAMEPAD_Y;
  thief::applyVrPresenceInput(pad);
  require(!pad.wButtons&&!pad.bRightTrigger&&!pad.sThumbLY,"loss neutralizes actions without injecting pause at any duration");
  if(i==0){pad.wButtons=XINPUT_GAMEPAD_START;thief::applyVrPresenceInput(pad);require(pad.wButtons==XINPUT_GAMEPAD_START,"manual gamepad pause survives recovery");}Sleep(10);
 }
 head.position.x=.3f;raw.focused=true;thief::updateVrPresence(true,true,true,head,raw);
 const auto shifted=thief::hands::visualLatest();
 require(std::abs(shifted.hands[0].grip.position.x-before.hands[0].grip.position.x-.3f)<.0001f,"lost controllers stay quiet relative to returning head");
 Sleep(110);raw.tick=GetTickCount64();thief::updateVrPresence(true,true,true,head,raw);
 XINPUT_GAMEPAD pad{};thief::applyVrPresenceInput(pad);
 require(!pad.wButtons&&!thief::vrInputSuspended(),"recovery never automatically resumes a manual pause");
 for(unsigned h=0;h<2;++h)raw.hands[h]=before.hands[h];
 raw.tick=GetTickCount64();thief::updateVrPresence(true,true,true,head,raw);
 require(thief::hands::latest().hands[1].tracked,"returning hands reach per-control release gates immediately");
 thief::endVrPresence();require(!thief::retainVrPresentation()&&!thief::vrInputSuspended(),"explicit shutdown clears retained presentation");
 puts("VR presence: no synthetic pause/resume, per-hand sleep, manual pause, stale input, retained poses and recovery passed.");
 return 0;
 }catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
