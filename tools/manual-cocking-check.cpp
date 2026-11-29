#include "manual_cocking_policy.hpp"
#include "motion_mapping.hpp"
#include "shoulder_grab.hpp"
#include "two_hand.hpp"
#include "manual_reload_policy.hpp"
#include <cstdio>
#include <stdexcept>
#include <limits>
using namespace thief;
unsigned checks{};
void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}
int main(){try{
 {
  CockingButtons buttons;CockingStroke motion;
  buttons.update(true,true,false,0,false,1,false,true);
  bool tab=sideTabOwnsStroke(false,true,true,buttons.leftArmed,.16f,0,.031f);
  check(tab,"fresh support trigger reaches F90 tab with support grip held");
  buttons.update(true,true,false,.16f,false,2,false,!tab);
  buttons.update(true,true,false,.8f,false,3,false,!tab);
  check(buttons.capture,"support does not swallow charging trigger");
  buttons.capture=false;buttons.held=true;
  check(motion.commit(1)==(motion.Back|motion.Eject),"one completed rearward stroke");
  tab=sideTabOwnsStroke(tab,true,false,false,.8f,0,.08f);
  buttons.update(true,true,false,.8f,false,4,false,!tab);
  check(tab&&buttons.held,"charging hand stays attached past chamber event");
  tab=sideTabOwnsStroke(tab,true,false,false,0,0,.08f);
  buttons.update(true,true,false,0,false,5,false,!tab);
  check(!tab&&buttons.returning&&motion.commit(0)==motion.Close,"release returns charging part and permits support");
  check(!sideTabOwnsStroke(false,true,true,true,.8f,0,.12f)&&!sideTabOwnsStroke(false,true,true,true,.8f,1,.01f),"distant hand and firing cannot claim charging tab");
 }
 CockingStroke stroke;
 check(!stroke.commit(.10f),"partial tug no audio/ejection");check(stroke.commit(.2f)==stroke.Back,"back sound once");
 for(int i=0;i<200;++i)check(!stroke.commit(.91f),"partial tug never ejects");
 check(stroke.commit(.95f)==stroke.Eject,"rear stop ejects once");
 for(int i=0;i<200;++i)check(!stroke.commit(i%2?.93f:1.f),"rear jitter does not duplicate ejection");
 check(!stroke.commit(.3f),"return cannot eject");check(stroke.commit(0)==stroke.Close,"closed sound once");
 check(stroke.commit(1)==(stroke.Back|stroke.Eject),"second complete cycle");
 check(!stroke.commit(std::numeric_limits<float>::quiet_NaN()),"NaN cannot eject/reset");check(stroke.commit(0)==stroke.Close,"spring closes");
 // Right grip retains its ordinary interaction timing, but has no control
 // over trigger selection, acquisition or release of the moving part.
 CockingButtons b;b.update(true,false,false,0,false,1);
 auto r=b.update(true,false,true,0,false,2);check(r.suppressGrip&&!r.interact&&!r.suppressLeft,"plain right grip does not reserve LT");
 r=b.update(true,false,false,0,false,3);check(r.interact,"plain right grip still interacts on release");
 check(!b.update(true,false,false,0,false,4).interact,"one interaction only");
 r=b.update(true,true,false,.2f,false,5);check(r.suppressLeft&&!b.capture,"nearby analog ramp reserves rope before its threshold");
 r=b.update(true,true,false,1,false,6);check(b.capture&&r.suppressFire,"nearby LT captures with right grip released");
 b.capture=false;b.held=true;b.update(true,false,true,1,false,7);
 r=b.update(true,false,false,1,false,8);check(b.held&&!r.interact&&r.suppressLeft,"releasing right grip cannot drop the bolt or reload");
 r=b.update(true,false,false,0,true,9);check(b.returning&&!b.held&&r.suppressFire,"LT release alone starts spring and fire tail");
 b.returning=false;r=b.update(true,false,false,0,true,10);check(r.suppressFire,"held firing trigger cannot leak a shot after closure");
 check(!b.update(true,false,false,0,false,11).suppressFire,"neutral RT clears tail");
 // A held outside press is always rope, even when brought to the bolt later.
 b.update(true,false,false,.2f,false,12);r=b.update(true,true,true,1,false,13);
 check(b.route==CockingButtons::TriggerRoute::Rope&&!b.capture&&!r.suppressLeft,"held rope press never turns into bolt when nearby/right grip changes");
 b.update(true,false,false,0,false,14);b.update(true,true,false,1,false,15);check(b.capture,"fresh nearby press selects bolt");
 b.suspendAttachment(true);b.update(true,false,false,1,false,1000);check(b.capture,"brief rig unavailability retains an already selected bolt request");
 b.suspendAttachment();r=b.update(true,false,false,1,true,1001);check(!b.capture&&r.suppressLeft&&r.suppressFire,"IK cancellation preserves blocked trigger tails");
 b.update(false,false,false,1,true,1002);r=b.update(true,true,false,1,true,1003);
 check(!b.capture&&r.suppressLeft&&r.suppressFire,"held controls after focus loss cannot acquire/fire/rope");
 b.update(true,true,false,0,false,1004);r=b.update(true,true,false,1,true,1005);
 check(!b.capture&&r.suppressLeft&&!r.suppressFire,"active firing wins over nearby bolt acquisition");
 b.update(true,true,false,0,false,1006);r=b.update(true,true,false,1,false,1007,false,true);
 check(!b.capture&&r.suppressLeft&&r.leftTrigger(255,255)==255,"support wins near-weapon trigger and generated aim survives");
 b.update(true,true,false,1,false,1008,false,false);check(!b.capture,"releasing support during same LT hold cannot acquire unexpectedly");
 // Run through the actual mapper and final suppression for every controller,
 // both gameplay routes and BOTH right-grip states. Proximity is the only
 // varying action selector; far presses preserve the normal rope behavior.
 for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index})
 for(auto route:{InputRoute::Gameplay,InputRoute::Combat})for(bool rightHeld:{false,true})for(bool initiallyNearby:{false,true}){
  MotionMapper mapper;MotionMappingOptions options;CockingButtons cock;hands::Snapshot input;
  input.focused=input.headTracked=true;input.session=input.bindingsEpoch=1;uint64_t now=100;
  for(auto& h:input.hands){h.profile=profile;h.tracked=true;}
  auto step=[&](bool nearby){input.tick=++now;auto m=mapper.update(input,route,options,now,true);
   const auto result=cock.update(m.valid,nearby,m.grips[1],input.hands[0].trigger,input.hands[1].trigger>.1f,now,false,m.grips[0]);
   if(result.suppressGrip){mapper.consumeGripInteraction();if(!m.contextInteract)m.pad.wButtons&=~XINPUT_GAMEPAD_Y;}
   if(result.interact)m.pad.wButtons|=XINPUT_GAMEPAD_Y;
   if(result.suppressLeft)m.pad.wButtons&=~XINPUT_GAMEPAD_LEFT_SHOULDER;
   m.pad.bLeftTrigger=result.leftTrigger(m.pad.bLeftTrigger,0);
   if(result.suppressFire)m.pad.bRightTrigger=0;
   return m;
  };
  step(false);input.hands[1].squeeze=input.hands[1].squeezeForce=rightHeld?1.f:0.f;step(false);
  for(float pressure:{.1f,.2f,.54f,.55f,.8f,1.f}){
   input.hands[0].trigger=pressure;const auto m=step(initiallyNearby);
   check(bool(m.pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER)==(!initiallyNearby&&pressure>=.55f),"proximity selects bolt versus rope before native activation for Quest/Index and either right grip state");
  }
  check(cock.capture==initiallyNearby,"only near-weapon press requests acquisition");
  const auto moved=step(!initiallyNearby);
  check(bool(moved.pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER)==!initiallyNearby,"crossing region with LT held preserves selected action");
  if(initiallyNearby){cock.capture=false;cock.held=true;input.hands[1].squeeze=input.hands[1].squeezeForce=rightHeld?0.f:1.f;
   check(!(step(false).pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER)&&cock.held,"pull and right-grip changes keep original part held without rope");}
  for(float pressure:{.5f,.36f,.34f,.1f}){input.hands[0].trigger=pressure;
   const auto m=step(!initiallyNearby);if(initiallyNearby)check(!(m.pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER),"bolt release tail cannot throw rope");}
  input.hands[0].trigger=0;step(false);cock.returning=false;step(false);
  input.hands[0].trigger=1;check(step(false).pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER,"fresh far LT still requests rope after bolt use");
 }
 // Insertion consumes its grip until release; deliberate fresh support
 // remains immediate, with no mandatory right grip and LEFT GRIP priority.
 for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index})for(bool rightHeld:{false,true}){
  const float threshold=profile==hands::Profile::Index?.2f:.65f;
  MotionMapper mapper;MotionMappingOptions options;hands::Snapshot input;input.focused=input.headTracked=true;input.session=input.bindingsEpoch=1;
  for(auto& h:input.hands){h.profile=profile;h.tracked=true;}
  CockingButtons cock;twohand::Grab support;ManualReloadPolicy reload;ManualReloadKey key{{{1,2},0},{3,4},1,1};uint64_t tick=100;
  auto step=[&](bool nearby,bool shoulder=false){
   input.tick=++tick;const auto mapped=mapper.update(input,InputRoute::Combat,options,tick,true);
   reload.controls(key,true,mapped.grips[0],shoulder,true,tick);
   const bool supportPress=mapped.grips[0]&&!reload.blocksSupport();
   const auto result=cock.update(true,nearby,mapped.grips[1],input.hands[0].trigger,input.hands[1].trigger>.1f,tick,false,supportPress||reload.reserved());
   const auto& left=input.hands[0];const float pressure=profile==hands::Profile::Index?left.squeezeForce:left.squeeze;
   if(supportPress)cock.yieldToSupport();
   const bool held=support.update(true,pressure,threshold,nearby,reload.blocksSupport()||cock.reserved());
   const auto aim=combatLeftTrigger(mapped,true,held);const auto filtered=result.leftTrigger(255,held?aim:0);
   if(held)check(filtered==255,"near-bolt veto preserves generated support aim");
   return held;
  };
  step(false);input.hands[1].squeeze=input.hands[1].squeezeForce=rightHeld?1.f:0.f;step(false);
  input.hands[0].squeeze=input.hands[0].squeezeForce=1;check(!step(false)&&step(true),"early held support attaches first nearby frame");
  input.hands[0].trigger=1;check(step(true)&&!cock.capture,"support wins simultaneous LT at weapon");
  input.hands[0].trigger=0;input.hands[0].squeeze=input.hands[0].squeezeForce=0;step(false);
  input.hands[0].squeeze=input.hands[0].squeezeForce=1;check(!step(false,true)&&reload.visible(),"shoulder magazine temporarily owns hand");
  reload.contact(false,tick);reload.contact(true,++tick);for(int i=0;i<20;++i){tick+=100;reload.controls(key,true,true,false,true,tick);reload.contact(true,tick);check(!reload.dispatch(tick,true,true),"held trigger delays insertion");}check(reload.dispatch(tick,false,true),"insertion dispatch");reload.accepted(true);cock.suspendAttachment();
  check(!step(true)&&!reload.visible()&&!reload.reserved()&&reload.blocksSupport(),"inserted magazine disappears from hand without reusing its grip for support");
  for(unsigned n=0;n<20;++n)check(!step(true),"held insertion grip cannot snap to weapon");
  input.hands[0].trigger=1;check(!step(true)&&cock.capture,"held insertion grip still permits nearby LT to chamber");
  cock.capture=false;cock.held=true;check(!step(true)&&cock.held,"consumed magazine grip cannot preempt cocking");
  input.hands[0].trigger=0;check(!step(true)&&cock.returning,"LT releases bolt independently of consumed grip");
  cock.returning=false;check(!step(true),"finishing stroke does not unexpectedly attach support");
  input.hands[0].squeeze=input.hands[0].squeezeForce=0;step(true);
  input.hands[0].squeeze=input.hands[0].squeezeForce=1;check(step(true),"fresh second grip immediately acquires support after insertion");
  input.hands[0].squeeze=input.hands[0].squeezeForce=0;step(true);input.hands[0].trigger=1;step(true);
  check(cock.capture,"nearby LT chambers after magazine regardless of right grip");cock.capture=false;cock.held=true;
  input.hands[0].squeeze=input.hands[0].squeezeForce=1;
  check(step(true)&&!cock.reserved()&&cock.returning,"left grip immediately preempts bolt while spring returns");
  check(step(true)&&!cock.capture,"held LT cannot steal support back");
 }
 // Shoulder draw does not acquire the bolt until the weapon is present and
 // the hand is nearby. Releasing its consumed right grip cannot also reload.
 CockingShoulderTransfer transfer;NativeInputIdentity owner{{123,7},0};CockingButtons draw;
 draw.update(true,false,false,0,false,1);transfer.update(owner,1,1,true,true,true);
 draw.update(true,false,true,0,false,2,transfer.active);draw.cancel();draw.update(true,false,true,0,false,3,transfer.active);
 draw.update(true,true,true,0,false,4,transfer.active);draw.update(true,true,true,1,false,5,transfer.active);
 check(draw.capture,"fresh near trigger after shoulder draw grabs");draw.capture=false;draw.held=true;
 r=draw.update(true,true,false,1,false,6);check(draw.held&&!r.interact,"shoulder grip release leaves independent bolt grip intact");
 check(!transfer.update(owner,1,2,true,true,false),"binding change invalidates shoulder transfer");
 CockingClosure equip;equip.adoptEquipped(7,true,false);check(equip.closed&&!equip.equipPending,"loaded ready pistol adopts closed rest on draw");
 equip.nativeShot();equip.adoptEquipped(6,true,false);check(!equip.closed,"adoption never runs again after a shot; recoil remains native");
 for(int clip:{0,7})for(bool nativeReady:{false,true})for(bool chamber:{false,true}){
  CockingClosure draw;draw.adoptEquipped(clip,nativeReady,chamber);
  check(draw.closed==(clip>0&&nativeReady&&!chamber),"empty, unready and manual chamber-required states never close on equip");
 }
 CockingClosure pending;pending.rear();pending.adoptEquipped(7,true,false);check(!pending.closed&&pending.pending,"interrupted manual stroke cannot be bypassed by equip adoption");
 CockingClosure closure;closure.rear();check(closure.pending&&!closure.closed,"rear awaits closure");closure.finish(true);
 check(closure.closed&&!closure.pending,"loaded slide stays closed after completed stroke");closure.nativeShot();check(!closure.closed&&!closure.pending,"native shot releases recoil and lock-back");
 closure.rear();closure.finish(false);check(!closure.closed,"dry stroke preserves native empty pose");
 check(cockingCaptureMetres==twohand::gripReachMetres,"shared support and slide reach");
 CockingButtons approach;approach.update(true,false,false,0,false,1);
 auto waiting=approach.update(true,false,false,1,false,2,false,false,true);
 check(waiting.suppressLeft&&!approach.capture,"far held LT waits without starting rope");
 approach.update(true,true,false,1,false,3,false,false,true);
 check(approach.capture,"approaching slide with held LT acquires");
 for(bool pistol:{false,true}){check(magazineInsertionContact(.095f,pistol),"confirmed magazine clearance retained");check(!magazineInsertionContact(.12f,pistol)&&!magazineInsertionContact(NAN,pistol),"distant/invalid insertion rejected");}
 check(magazineInsertionContact(.105f,true)&&!magazineInsertionContact(.105f,false),"pistol extra clearance retained");
 printf("Manual cocking: %u stroke/proximity-routing/handoff checks passed.\n",checks);return 0;
}catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
