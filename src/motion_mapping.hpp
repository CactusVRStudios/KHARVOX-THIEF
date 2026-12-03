#include "portrait_inspection.hpp"
#pragma once
#include "controller_tracking.hpp"
#include "native_identity.hpp"
#include "sword_duel.hpp"
#include <windows.h>
#include <Xinput.h>
#include <algorithm>
#include <cmath>

namespace thief {
enum class InputRoute { Cinema, Gameplay, Combat, Vehicle, Boat, CinematicActions, Document, DocumentText, RetroGame, Puzzle, JournalPages, ScreenGame, Lockpick, Phone };
inline bool puzzleInputRoute(InputRoute route){return route==InputRoute::Puzzle||route==InputRoute::Lockpick;}
constexpr bool meleeButtonRoute(InputRoute route){return route==InputRoute::Combat||route==InputRoute::CinematicActions;}
inline bool documentInputRoute(InputRoute r){return r==InputRoute::Document||r==InputRoute::DocumentText||r==InputRoute::JournalPages||r==InputRoute::Phone;}
// After the VR look/movement adapter, restore only the document's raw native
// axis. A journal page must not depend on head yaw or on a movement remap.
inline void finishDocumentAxes(XINPUT_GAMEPAD& pad,InputRoute route,SHORT pageX,SHORT scrollY,SHORT journalX=0,SHORT journalY=0){
 if(!documentInputRoute(route)||route==InputRoute::Phone)return;
 pad.sThumbLX=route==InputRoute::JournalPages?pageX:route==InputRoute::Document?journalX:0;
 pad.sThumbLY=route==InputRoute::DocumentText?scrollY:route==InputRoute::Document?journalY:0;
 pad.sThumbRX=route==InputRoute::JournalPages?journalX:0;pad.sThumbRY=0;
}
struct MotionMappingOptions {float deadzone{.18f},gripPress{.65f},indexForce{.2f};WORD leftGrip{XINPUT_GAMEPAD_LEFT_SHOULDER},rightGrip{XINPUT_GAMEPAD_RIGHT_SHOULDER};bool physicalMelee{true};};
struct MappedMotion {XINPUT_GAMEPAD pad{};std::array<bool,2> handsReady{},axesReady{},grips{};bool valid{},dpadLayer{},nextWeapon{},meleeArmed{},meleeChord{},contextInteract{},ropeTrigger{},ropePull{},focusDown{},unarmedTrigger{};};
// Combat routing also covers unarmed Move/Crouch. Do not erase native LT
// interactions there merely because weapon ADS is driven by support grip.
inline BYTE combatLeftTrigger(const MappedMotion& mapped,bool firearm,bool supportAim){
 if(firearm)return !mapped.meleeChord&&supportAim?255:0;
 return mapped.unarmedTrigger?mapped.pad.bLeftTrigger:0;
}
inline bool focusStickRoute(InputRoute route){return route==InputRoute::Gameplay||route==InputRoute::Combat;}
// Independent of grip/aim handoff. A neutral stick is required after loss or
// another input layer, and release hysteresis prevents repeated L3 edges.
class FocusStick {
 bool armed{},held{};
 uint64_t session{},epoch{};
public:
 bool update(const hands::Snapshot& sample,InputRoute route,uint64_t now){
  const auto& right=sample.hands[1];
  if(session!=sample.session||epoch!=sample.bindingsEpoch){armed=held=false;session=sample.session;epoch=sample.bindingsEpoch;}
  if(!focusStickRoute(route)||!sample.focused||!sample.tick||now<sample.tick||now-sample.tick>100||!right.tracked||
     !std::isfinite(right.stick.x)||!std::isfinite(right.stick.y)||!std::isfinite(right.trigger)||
     !std::isfinite(right.squeeze)||!std::isfinite(right.squeezeForce)||!std::isfinite(right.trackpadForce)||
     right.click||sample.hands[0].upper){armed=held=false;return false;}
  if(std::hypot(right.stick.x,right.stick.y)<.25f){armed=true;held=false;}
  else if(held){if(right.stick.y>-.35f||std::abs(right.stick.x)>.65f)held=false;}
  else if(armed&&right.stick.y<-.65f&&std::abs(right.stick.x)<.45f){held=true;armed=false;}
  return held;
 }
};
inline XrVector2f motionDeadzone(XrVector2f v,float deadzone){
 if(!std::isfinite(v.x)||!std::isfinite(v.y))return {};
 const float n=std::hypot(v.x,v.y);if(n<=deadzone)return {};
 const float gain=(std::min(n,1.f)-deadzone)/((1-deadzone)*n);return {v.x*gain,v.y*gain};
}
inline WORD motionDpad(XrVector2f v,float threshold){
 if(!std::isfinite(v.x)||!std::isfinite(v.y)||std::max(std::abs(v.x),std::abs(v.y))<threshold)return 0;
 return std::abs(v.x)>std::abs(v.y)?(v.x>0?XINPUT_GAMEPAD_DPAD_RIGHT:XINPUT_GAMEPAD_DPAD_LEFT):(v.y>0?XINPUT_GAMEPAD_DPAD_UP:XINPUT_GAMEPAD_DPAD_DOWN);
}
inline WORD retroGameDpad(XrVector2f v){
 if(!std::isfinite(v.x)||!std::isfinite(v.y))return 0;
 // The TV game accepts simultaneous horizontal/vertical D-pad bits. Menu
 // navigation intentionally keeps its separate dominant-axis rule.
 return WORD((v.x>.35f?XINPUT_GAMEPAD_DPAD_RIGHT:v.x<-.35f?XINPUT_GAMEPAD_DPAD_LEFT:0)|
             (v.y>.35f?XINPUT_GAMEPAD_DPAD_UP:v.y<-.35f?XINPUT_GAMEPAD_DPAD_DOWN:0));
}
class MotionMapper {
 FocusStick focusStick;
 NativeObjectIdentity inputOwner;bool previousNativeHands{},previousCutscene{},previousDuel{};
 uint64_t session{},epoch{};InputRoute route{};bool initialized{},rightAwaitNeutral{},weaponUpArmed{},weaponUpHeld{},jumpArmed{},interactArmed{},cancelArmed{},qteMeleeArmed{},qteTriggerArmed{},qteTriggerDown{},qteRightArmed{},qteRightDown{};
 std::array<bool,2> armed{},axesArmed{},grip{},padPress{},triggerPress{};
 uint64_t interactSince{},interactUntil{};bool rightWasDown{},interactConsumed{},fireNeedsRelease{},triggerMark{},triggerUnarmed{},triggerReservedForInteraction{};
 bool firearmTriggerArmed{};
 WORD heldLeftFace{};
public:
 // Consume only the grip-generated interaction after a real velocity strike.
 // The held support grip and independent face-button interactions are intact.
 // Require right-grip release before another reload, not a new Y edge when
 // the short melee pulse ends.
 void consumeGripInteraction(){interactConsumed=true;interactUntil=0;}
 MappedMotion update(const hands::Snapshot& sample,InputRoute next,const MotionMappingOptions& o,uint64_t now,bool firearm=false,bool ropeAttached=false,bool groundRope=false,bool confirmedUnarmed=false,bool nativeHands=false,NativeObjectIdentity nextOwner={},bool ledgeAction=false,WORD promptedLeftFace=0,bool cutscene=false,bool carryingHeavy=false,DuelPhase duelPhase=DuelPhase::Inactive,bool exclusiveInteraction=false){
  MappedMotion result;
  const bool scriptX=next==InputRoute::Gameplay&&promptedLeftFace==XINPUT_GAMEPAD_X;
  const bool faceMelee=meleeButtonRoute(next)&&!nativeHands&&!groundRope;
  const bool swordDuel=duelPhase!=DuelPhase::Inactive&&faceMelee;
  const bool continuousDuel=swordDuel&&previousDuel&&inputOwner==nextOwner&&session==sample.session&&epoch==sample.bindingsEpoch;
  if(previousDuel!=swordDuel){
   heldLeftFace=0;interactArmed=qteMeleeArmed=false;previousDuel=swordDuel;
  }
  nativeHands=nativeHands&&confirmedUnarmed&&!firearm&&!groundRope&&!ropeAttached;
  const bool focusDown=focusStick.update(sample,nativeHands?InputRoute::Cinema:next,now);
  if(!initialized||inputOwner!=nextOwner||session!=sample.session||epoch!=sample.bindingsEpoch||route!=next){
   firearmTriggerArmed=false;
   const auto onFoot=[](InputRoute r){return r==InputRoute::Gameplay||r==InputRoute::Combat;};
   // A held direction survives walk/aim <-> climb/rope/swim. Buttons still
   // need a neutral handoff so e.g. held aim cannot turn into rope/drop.
   // Actual input/session loss, menus and vehicles retain neutral gating.
   if(!initialized||inputOwner!=nextOwner||session!=sample.session||epoch!=sample.bindingsEpoch||!onFoot(route)||!onFoot(next))axesArmed={};
   if(previousCutscene&&onFoot(next)&&session==sample.session&&epoch==sample.bindingsEpoch)axesArmed[0]=true;
   if(!initialized||inputOwner!=nextOwner||session!=sample.session||epoch!=sample.bindingsEpoch||
      route==InputRoute::CinematicActions||next==InputRoute::CinematicActions||route==InputRoute::RetroGame||next==InputRoute::RetroGame||
      puzzleInputRoute(route)||puzzleInputRoute(next)||
      documentInputRoute(route)||documentInputRoute(next)||
      (route==InputRoute::Cinema)!=(next==InputRoute::Cinema))weaponUpArmed=weaponUpHeld=false;
   // Acquiring the native drag animation changes Combat(Move) to Gameplay
   // (DragRope). Keep the same held pull across that on-foot transition only.
   const bool keepPull=initialized&&inputOwner==nextOwner&&groundRope&&session==sample.session&&epoch==sample.bindingsEpoch&&onFoot(route)&&onFoot(next);
   // Preserve only the already held native LT through the measured
   // GunMove <-> Script handoff. Do not carry unrelated grips/buttons.
   const bool keepLT=initialized&&inputOwner==nextOwner&&nextOwner.valid()&&
    session==sample.session&&epoch==sample.bindingsEpoch&&onFoot(route)&&onFoot(next)&&
    (nativeHands||previousNativeHands)&&confirmedUnarmed&&!firearm&&!ropeAttached&&!groundRope&&
    armed[0]&&triggerPress[0]&&triggerUnarmed&&!triggerMark;
   if(!keepPull){
    armed={};grip={};padPress={};triggerPress={};qteTriggerArmed=qteTriggerDown=qteRightArmed=qteRightDown=false;
    if(!continuousDuel)jumpArmed=interactArmed=cancelArmed=qteMeleeArmed=false;
    rightAwaitNeutral=false;interactSince=interactUntil=0;rightWasDown=interactConsumed=fireNeedsRelease=false;
   }
   if(keepLT){armed[0]=true;triggerPress[0]=true;}
   else if(!keepPull)triggerUnarmed=triggerMark=false;
   inputOwner=nextOwner;session=sample.session;epoch=sample.bindingsEpoch;route=next;initialized=true;
  }
  if(nativeHands){weaponUpArmed=weaponUpHeld=false;}
  previousNativeHands=nativeHands;
  previousCutscene=false;
  if(!sample.focused||!sample.tick||now<sample.tick||now-sample.tick>100){armed={};axesArmed={};grip={};padPress={};triggerPress={};weaponUpArmed=weaponUpHeld=jumpArmed=interactArmed=cancelArmed=qteMeleeArmed=qteTriggerArmed=qteTriggerDown=qteRightArmed=qteRightDown=false;interactSince=interactUntil=0;rightWasDown=interactConsumed=false;fireNeedsRelease=true;triggerUnarmed=triggerMark=false;firearmTriggerArmed=false;return result;}
  if(route!=InputRoute::Combat||!firearm)firearmTriggerArmed=false;
  const bool document=documentInputRoute(route);
  const bool retro=route==InputRoute::RetroGame;
  const bool puzzle=puzzleInputRoute(route);
  const bool lockpick=route==InputRoute::Lockpick;
  const bool screenGame=route==InputRoute::ScreenGame;
  const bool cinematicActions=route==InputRoute::CinematicActions||document||retro||puzzle||screenGame;
  const bool combatButtons=route==InputRoute::Combat||route==InputRoute::CinematicActions;
  for(unsigned h=0;h<2;++h){const auto& hand=sample.hands[h];
   if(!hand.tracked){armed[h]=axesArmed[h]=grip[h]=padPress[h]=triggerPress[h]=false;if(h){weaponUpArmed=weaponUpHeld=jumpArmed=cancelArmed=false;firearmTriggerArmed=qteRightArmed=qteRightDown=false;}else interactArmed=qteMeleeArmed=qteTriggerArmed=qteTriggerDown=false;continue;}
   const bool index=hand.profile==hands::Profile::Index;
   const float squeeze=index?hand.squeezeForce:hand.squeeze,press=index?o.indexForce:o.gripPress;
   if(!std::isfinite(squeeze)||!std::isfinite(hand.trigger)||!std::isfinite(hand.trackpadForce)||!std::isfinite(hand.stick.x)||!std::isfinite(hand.stick.y)){armed[h]=axesArmed[h]=grip[h]=padPress[h]=triggerPress[h]=false;if(h){jumpArmed=cancelArmed=false;firearmTriggerArmed=qteRightArmed=qteRightDown=false;}else interactArmed=qteMeleeArmed=qteTriggerArmed=qteTriggerDown=false;continue;}
   // Returning from traversal/melee clears the whole-hand neutral gate.
   // A weapon-holding grip must not also lock a NEW firing-trigger press.
   // Re-arm RT alone; never revive preheld grip/reload/menu actions or fire
   // a trigger carried through draw, route, actor, session or tracking loss.
   if(h==1&&route==InputRoute::Combat&&firearm){
    if(hand.trigger<.1f)firearmTriggerArmed=true;
    result.pad.bRightTrigger=firearmTriggerArmed?BYTE(std::clamp(hand.trigger,0.f,1.f)*255):0;
    result.valid=true;
   }
   // Left X / Index left A retains E/Y and also carries the native square/X
   // button in combat and playable cinematics, including its hold and release.
   // A held melee grip cannot block a NEW face-button press after handoff.
   // Only the button itself must first be released; no synthetic auto-repeat.
   const bool independentInteract=route!=InputRoute::Cinema;
   if(h==0&&independentInteract){
    if(!hand.lower){interactArmed=true;heldLeftFace=0;}
    else if(interactArmed){
     if(!heldLeftFace){
      heldLeftFace=XINPUT_GAMEPAD_Y;
      if(swordDuel)heldLeftFace=duelPhase==DuelPhase::Guard?XINPUT_GAMEPAD_Y:XINPUT_GAMEPAD_X;
      else if(scriptX)heldLeftFace=XINPUT_GAMEPAD_X;
      else if(faceMelee)heldLeftFace=promptedLeftFace?promptedLeftFace:WORD(XINPUT_GAMEPAD_X|XINPUT_GAMEPAD_Y);
     }
     // A changing hint cannot turn a held strike into a fresh interact.
     if(!faceMelee&&!scriptX)heldLeftFace&=~XINPUT_GAMEPAD_X;
     if(!heldLeftFace)interactArmed=false;
     result.pad.wButtons|=heldLeftFace;
     result.contextInteract=bool(heldLeftFace&XINPUT_GAMEPAD_Y);
     result.valid=true;
    }
   }
   // Authored QTEs need all four native face buttons, not the gameplay
   // hint modifier. Quest Y / Index left B remains the dedicated native X.
   if(h==1&&route==InputRoute::CinematicActions){
    if(hand.trigger<.1f)qteRightArmed=true;
    qteRightDown=qteRightArmed&&hand.trigger>=(qteRightDown?.35f:.55f);
    if(qteRightArmed){
     result.pad.bRightTrigger=BYTE(std::clamp(hand.trigger,0.f,1.f)*255);
     if(qteRightDown)result.pad.wButtons|=XINPUT_GAMEPAD_RIGHT_SHOULDER;
     result.valid=true;
    }
   }
   if(h==0&&route==InputRoute::CinematicActions){
    if(hand.trigger<.1f)qteTriggerArmed=true;
    qteTriggerDown=qteTriggerArmed&&hand.trigger>=(qteTriggerDown?.35f:.55f);
    if(qteTriggerDown){result.pad.wButtons|=XINPUT_GAMEPAD_LEFT_SHOULDER;result.valid=true;}
   }
   if(h==0&&!cinematicActions&&!ledgeAction&&!swordDuel)qteMeleeArmed=false;
   if(h==0&&(cinematicActions||ledgeAction||swordDuel)){
    if(!hand.upper)qteMeleeArmed=true;
    if(qteMeleeArmed&&hand.upper){
     result.pad.wButtons|=XINPUT_GAMEPAD_X;
     result.valid=true;
    }
   }
   // A NEW B press must not wait for an unrelated held grip/trigger after
   // entering a ledge. Still require B itself released after route/focus loss;
   // an already held jump never becomes a second press on attachment.
   const bool independentJump=route==InputRoute::Gameplay||route==InputRoute::Combat||cinematicActions;
   if(h==1&&independentJump){
    if(!hand.upper)jumpArmed=true;
    if(jumpArmed&&hand.upper){result.pad.wButtons|=XINPUT_GAMEPAD_A;result.valid=true;}
   }
   // Right A is native cancel/drop outside menus, not only in QTEs. A fresh
   // press must work on a ledge/rope even if a grip or trigger stayed held
   // across the route change. A preheld A still needs release at handoff.
   const bool independentCancel=route!=InputRoute::Cinema;
   if(h==1&&independentCancel){
    if(!hand.lower)cancelArmed=true;
    if(cancelArmed&&hand.lower){result.pad.wButtons|=XINPUT_GAMEPAD_B;result.valid=true;}
   }
   // Weapon choice has its own stick-neutral gate, independent of grip,
   // aim, reload and the route's button-neutral handoff. One pulse per push.
   if(h==1&&!nativeHands&&route!=InputRoute::Cinema&&!cinematicActions){
    if(hand.click||sample.hands[0].upper){weaponUpArmed=false;weaponUpHeld=false;}
    else if(std::hypot(hand.stick.x,hand.stick.y)<.25f){weaponUpArmed=true;weaponUpHeld=false;}
    else if(weaponUpArmed&&hand.stick.y>.65f&&std::abs(hand.stick.x)<.45f){result.nextWeapon=true;result.valid=true;weaponUpArmed=false;weaponUpHeld=true;}
   }
   const bool buttonsNeutral=hand.trigger<.1f&&squeeze<press*.65f&&hand.trackpadForce<.3f&&!hand.lower&&!hand.upper&&!hand.click&&!hand.menu;
   const bool neutral=(lockpick||buttonsNeutral)&&std::hypot(hand.stick.x,hand.stick.y)<=o.deadzone;
   if(h==0&&cutscene)previousCutscene=true;
   if(neutral)axesArmed[h]=true;
   // Lockpick queries the configured native pad action, including its own
   // deadzone. Preserve both analog axes and the original angular response.
   const auto stick=lockpick?hand.stick:motionDeadzone(hand.stick,o.deadzone);
   auto axis=[](float f){return SHORT(std::clamp(f,-1.f,1.f)*32767);};
   auto& p=result.pad;
   if(axesArmed[h]){
    result.axesReady[h]=true;result.valid=true;
    if(h==0){p.sThumbLX=axis(stick.x);p.sThumbLY=axis(stick.y);}
    else if(!(route!=InputRoute::Cinema&&weaponUpHeld)&&!rightAwaitNeutral){p.sThumbRX=axis(stick.x);p.sThumbRY=axis(stick.y);}
   }
   if(!armed[h]){if(buttonsNeutral&&axesArmed[h])armed[h]=true;else continue;}
   result.handsReady[h]=true;result.valid=true;
   grip[h]=squeeze>=(grip[h]?press*.65f:press);
   result.grips[h]=grip[h];
   const bool previousTrigger=triggerPress[h];
   triggerPress[h]=hand.trigger>=(triggerPress[h]?.35f:.55f);
   padPress[h]=index&&hand.trackpadTouch&&hand.trackpadForce>=(padPress[h]?.3f:.55f);
   auto trigger=[](float f){return BYTE(std::clamp(f,0.f,1.f)*255);};
   if(h==0){p.sThumbLX=axis(stick.x);p.sThumbLY=axis(stick.y);
    if((route==InputRoute::Combat||route==InputRoute::Gameplay)&&!ropeAttached){
     // Latch intent until release: changing Y while LT is held must never
     // turn marking into an accidental rope throw (or vice versa).
     if(triggerPress[h]&&!previousTrigger){
      // Leaving a painting or the ballroom mid-hold must not deploy the rope.
      triggerReservedForInteraction=exclusiveInteraction;
      triggerMark=route==InputRoute::Combat&&hand.upper&&!swordDuel;
      triggerUnarmed=confirmedUnarmed&&!firearm&&!groundRope&&!triggerMark;
     }
     if(!confirmedUnarmed||firearm||groundRope)triggerUnarmed=false;
     if(triggerPress[h]){if(triggerMark)p.wButtons|=XINPUT_GAMEPAD_LEFT_THUMB;
      else if(!nativeHands&&!triggerReservedForInteraction){p.wButtons|=XINPUT_GAMEPAD_LEFT_SHOULDER;result.ropeTrigger=true;}}
     // Preserve the established rope LB alias; native attachment/availability
     // checks still choose whether a rope action exists. Also deliver original
     // LT for authored unarmed interactions (e.g. pickpocket/steal). No melee
     // bit, scripted success, animation or inventory mutation is synthesized.
     // Losing empty-hand evidence/picking up a weapon stops LT immediately;
     // holstering during a held trigger cannot start a new LT action.
     if(triggerPress[h]&&triggerUnarmed&&confirmedUnarmed&&!firearm&&!groundRope&&!triggerMark){
      p.bLeftTrigger=trigger(hand.trigger);result.unarmedTrigger=true;
     }
    }else p.bLeftTrigger=trigger(hand.trigger);
    if(hand.lower&&route==InputRoute::Cinema)p.wButtons|=XINPUT_GAMEPAD_X;
    if(hand.upper&&!independentInteract)p.wButtons|=XINPUT_GAMEPAD_Y;
    if(hand.click&&(route==InputRoute::Cinema||puzzle||screenGame||route==InputRoute::Phone))p.wButtons|=XINPUT_GAMEPAD_LEFT_THUMB;
   }else{p.sThumbRX=axis(stick.x);p.sThumbRY=axis(stick.y);if(route!=InputRoute::Combat||!firearm)p.bRightTrigger=trigger(hand.trigger);
    // Quest/Index right B jumps (native A); right A crouches/covers/rolls
    // (native B). Keep the conventional confirm/back order in menus.
    if(hand.lower&&!independentCancel)p.wButtons|=XINPUT_GAMEPAD_A;
    if(hand.upper&&!independentJump)p.wButtons|=route==InputRoute::Cinema?XINPUT_GAMEPAD_B:XINPUT_GAMEPAD_A;
    if(hand.click&&(route==InputRoute::Cinema||route==InputRoute::Vehicle||route==InputRoute::Boat||puzzle||screenGame||route==InputRoute::Phone)){
     if(route!=InputRoute::Cinema)p.wButtons|=XINPUT_GAMEPAD_RIGHT_THUMB;
     else{result.dpadLayer=true;rightAwaitNeutral=true;p.wButtons|=motionDpad(stick,.45f);p.sThumbRX=p.sThumbRY=0;}
    }
    if(!hand.click&&rightAwaitNeutral){p.sThumbRX=p.sThumbRY=0;if(stick.x==0&&stick.y==0)rightAwaitNeutral=false;}
    if(route!=InputRoute::Cinema&&weaponUpHeld)p.sThumbRX=p.sThumbRY=0;
   }
   // Combat aim is supplied only by an acquired native two-hand grip.
   // The freed right grip requests native Y (interact/reload), never LT.
   if(h==1&&combatButtons){} // Arbitrated after both grip states are known.
   else if(!swordDuel&&!nativeHands&&grip[h]&&(h||(route!=InputRoute::Combat&&route!=InputRoute::Gameplay)))p.wButtons|=h?o.rightGrip:o.leftGrip;
   if(hand.menu)p.wButtons|=XINPUT_GAMEPAD_START;
   // Index system button belongs to SteamVR. Pressure on its pad is available
   // to applications: left centre pauses, right centre requests native Back.
   if(padPress[h]){auto d=motionDpad(hand.trackpad,.45f);p.wButtons|=d?d:(h?XINPUT_GAMEPAD_BACK:XINPUT_GAMEPAD_START);}
  }
  const bool pullContext=groundRope&&!ropeAttached&&(route==InputRoute::Combat||route==InputRoute::Gameplay);
  result.ropePull=pullContext&&((result.handsReady[0]&&grip[0])||(result.handsReady[1]&&grip[1]));
  if(combatButtons){
   const bool right=result.handsReady[1]&&grip[1];
   // Both grips merely arm velocity detection, including with a firearm.
   // Only empty hands reserve the buttons as an exclusive melee chord;
   // armed support/reload/fire stay available until an actual swing occurs.
   result.meleeArmed=!nativeHands&&!pullContext&&o.physicalMelee&&right&&result.handsReady[0]&&grip[0];
   // A deliberate guard or escape press also cancels a pending gesture pulse.
   if(swordDuel&&(result.pad.wButtons&(XINPUT_GAMEPAD_Y|XINPUT_GAMEPAD_B)))result.meleeArmed=false;
   result.meleeChord=result.meleeArmed&&!firearm;
   if(!result.handsReady[1]){interactSince=interactUntil=0;rightWasDown=interactConsumed=false;}
   else if(pullContext||nativeHands||carryingHeavy||swordDuel){interactConsumed=right;interactUntil=0;}
   else if(firearm){
    if(!right)interactConsumed=false;
    // RT has priority over a simultaneous grip, including any pending tap.
    // A grip used while firing must be released before it can reload later.
    if(result.pad.bRightTrigger>25){interactConsumed=right;interactUntil=0;}
    else if(right&&!interactConsumed)result.pad.wButtons|=XINPUT_GAMEPAD_Y;
    interactUntil=0;
   }
   else if(result.meleeChord){interactConsumed=true;interactUntil=0;}
   else if(right){
    if(!rightWasDown){interactSince=now;interactConsumed=false;}
    if(!interactConsumed&&now-interactSince>=150)result.pad.wButtons|=XINPUT_GAMEPAD_Y;
   }else{
    if(rightWasDown&&!interactConsumed&&now-interactSince<150)interactUntil=now+90;
    interactConsumed=false;
   }
   if(now<interactUntil)result.pad.wButtons|=XINPUT_GAMEPAD_Y;
   rightWasDown=right;
   if(result.meleeChord){result.pad.bLeftTrigger=result.pad.bRightTrigger=0;fireNeedsRelease=true;}
   if(sample.hands[1].trigger<.1f)fireNeedsRelease=false;
   if(fireNeedsRelease)result.pad.bRightTrigger=0;
  }
  if(pullContext){
   // Either physical grip supplies the native LB/Q HOLD; never synthesize
   // jump, a force/impulse, or a repeated button edge. Preserve analog stick
   // direction, deliberate face-button interaction and the firing trigger.
   if(result.handsReady[1]&&grip[1])consumeGripInteraction();
   result.pad.wButtons&=~(o.leftGrip|o.rightGrip);
   if(result.contextInteract)result.pad.wButtons|=XINPUT_GAMEPAD_Y;
   else result.pad.wButtons&=~XINPUT_GAMEPAD_Y;
   if(result.ropePull||result.ropeTrigger)result.pad.wButtons|=XINPUT_GAMEPAD_LEFT_SHOULDER;
  }
  // Y accesses native D-pad hints (left B on Index), matching Circle's layout.
  // and selection without consuming the newly assigned grenade click.
  if(!swordDuel&&!ledgeAction&&route!=InputRoute::Cinema&&!cinematicActions&&route!=InputRoute::Boat&&route!=InputRoute::Vehicle&&result.handsReady[0]&&result.handsReady[1]&&sample.hands[0].upper){
   result.dpadLayer=true;rightAwaitNeutral=true;result.nextWeapon=false;
   result.pad.wButtons|=motionDpad(sample.hands[1].stick,.45f);result.pad.sThumbRX=result.pad.sThumbRY=0;
  }
  if(route==InputRoute::Cinema){
   result.pad.wButtons|=motionDpad({result.pad.sThumbLX/32767.f,result.pad.sThumbLY/32767.f},.45f);
   result.pad.sThumbLX=result.pad.sThumbLY=result.pad.sThumbRX=result.pad.sThumbRY=0;
  }
  if(document){
   // Y is native X (Read); A is native B (close). Verified journal pages use
   // native LX for page turns (the keyboard A/D equivalent). Other document
   // phases cannot rotate a prop with LX. Text scroll comes from the RIGHT
   // stick; in-world RX remains available to VR turning.
   result.nextWeapon=result.meleeArmed=result.meleeChord=false;
   if(route!=InputRoute::Phone){
    if(route!=InputRoute::JournalPages)result.pad.sThumbLX=0;
    result.pad.sThumbLY=0;
   }
   if(route==InputRoute::DocumentText){
    result.pad.sThumbLY=result.pad.sThumbRY;
    result.pad.sThumbRX=result.pad.sThumbRY=0;
   }
  }
  if(retro){
   // No modifier and no head-relative movement. B/right upper jumps;
   // Y/left upper spins, using the same face order as gameplay QTEs.
   // Right stick, triggers and grips must not drive the seated actor,
   // switch weapons, throw a rope or arm gesture melee.
   result.pad.wButtons&=XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_B|XINPUT_GAMEPAD_X|XINPUT_GAMEPAD_Y|XINPUT_GAMEPAD_START|XINPUT_GAMEPAD_BACK;
   result.pad.wButtons|=retroGameDpad({result.pad.sThumbLX/32767.f,result.pad.sThumbLY/32767.f});
   result.pad.sThumbLX=result.pad.sThumbLY=result.pad.sThumbRX=result.pad.sThumbRY=0;
   result.pad.bLeftTrigger=result.pad.bRightTrigger=0;
   result.nextWeapon=result.meleeArmed=result.meleeChord=result.ropeTrigger=result.ropePull=false;
  }
  // Boat propulsion is carried by accelerate/brake actions, not left Y.
  // Keep analog steering independent: no head-relative vector or D-pad layer.
  if(route==InputRoute::Boat)result.pad.sThumbLY=0;
  if(focusDown&&!result.dpadLayer){
   result.focusDown=result.valid=true;result.pad.wButtons|=XINPUT_GAMEPAD_LEFT_THUMB;
   result.pad.sThumbRX=result.pad.sThumbRY=0;
  }
  return result;
 }
};
}
