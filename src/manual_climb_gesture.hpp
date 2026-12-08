#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace thief {
struct ManualClimbHand {
 float x{}, y{}; // horizontal wall axis and vertical tracking position, in metres
 bool tracked{}, squeeze{}, reachable{};
};
struct ManualClimbCommand { float x{}, y{}; bool launch{}, drop{}; };

class ManualClimbGesture {
 struct Hold {
  bool armed{}, held{}, boosted{};
  uint64_t gripAt{};
  float x{}, y{}, lastX{}, lastY{}, speedX{}, speedY{};
 };
 std::array<Hold, 2> holds{};
 uint64_t previousTick{}, impulseUntil{}, openSince{};
 bool gripUsed{}, dropSent{};
 ManualClimbCommand output{};
 ManualClimbCommand impulse{};
 static float axis(float displacement) {
  constexpr float deadzone=.030f, full=.22f;
  auto amount=std::clamp((std::abs(displacement)-deadzone)/(full-deadzone),0.f,1.f);
  return std::copysign(amount,displacement);
 }
public:
 void clear() { *this={}; }
 bool holding(unsigned hand) const { return holds[hand].held; }
 ManualClimbCommand update(const std::array<ManualClimbHand,2>& hands,uint64_t tick) {
  if(previousTick==tick) return output;
  if(previousTick&&(tick<previousTick||tick-previousTick>100)) clear();
  const auto dt=previousTick?float(tick-previousTick)*.001f:0.f;
  previousTick=tick;
  output={};
  if(tick<impulseUntil) return output=impulse;
  for(unsigned i=0;i<holds.size();++i) {
   auto& hold=holds[i]; const auto& hand=hands[i];
   if(!hand.tracked||!std::isfinite(hand.x)||!std::isfinite(hand.y)) {hold={};continue;}
   if(!hand.squeeze) {
    const float sideways=std::abs(hold.x-hand.x), upward=hold.y-hand.y;
    const bool upLaunch=upward>.20f&&hold.speedY>1.25f&&upward>1.8f*sideways;
    const bool sideLaunch=sideways>.14f&&std::abs(hold.speedX)>1.25f&&sideways>1.35f*std::abs(upward);
    if(hold.held&&dt>0&&!hands[1-i].squeeze&&(upLaunch||sideLaunch)) {
     impulse=upLaunch?ManualClimbCommand{0.f,1.f,true}:ManualClimbCommand{axis(hold.speedX*.25f),0.f,true};
     impulseUntil=tick+85;
     gripUsed=false;openSince=0;
     for(auto& contact:holds) contact={};
     return output=impulse;
    }
    hold={}; hold.armed=true; continue;
   }
   if(!hold.held) {
    if(hold.armed)hold.gripAt=tick;
    if(hold.gripAt&&tick-hold.gripAt<=180&&hand.reachable) {
     gripUsed=true; dropSent=false; openSince=0;
     hold.held=true; hold.x=hold.lastX=hand.x; hold.y=hold.lastY=hand.y;
    }
    hold.armed=false;
    continue;
   }
   const float dx=hold.lastX-hand.x,dy=hold.lastY-hand.y;
   if(std::hypot(dx,dy)>.24f) {
    // A tracking discontinuity is not a release. Rebase the gesture only.
    hold.x=hold.lastX=hand.x;
    hold.y=hold.lastY=hand.y;
    hold.speedX=hold.speedY=0.f;
    continue;
   }
   if(dt>0) {
    hold.speedX=hold.speedX*.45f+dx/dt*.55f;
    hold.speedY=hold.speedY*.45f+dy/dt*.55f;
   }
   hold.lastX=hand.x; hold.lastY=hand.y;
   // A stationary hand does not keep issuing climb movement.
   if(std::hypot(hold.speedX,hold.speedY)<.075f) continue;
   if(!hold.boosted&&hold.y-hand.y>.20f&&hold.speedY>.85f&&
      hold.y-hand.y>1.8f*std::abs(hold.x-hand.x)) {
    hold.boosted=true;
    impulse={0.f,1.f,true};
    impulseUntil=tick+85;
    return output=impulse;
   }
   const float lateral=hold.x-hand.x, vertical=hold.y-hand.y;
   ManualClimbCommand pull{0.f,axis(vertical),false};
   if(dt>0&&std::abs(dx)/dt>=.11f&&dx*lateral>0)pull.x=axis(lateral);
   if(vertical<-.045f&&std::abs(vertical)>1.35f*std::abs(lateral))pull.x=0.f;
   if(std::hypot(pull.x,pull.y)>std::hypot(output.x,output.y)) output=pull;
  }
  const bool noSupport=hands[0].tracked&&hands[1].tracked&&!holds[0].held&&!holds[1].held;
  if(!noSupport)openSince=0;
  else if(!openSince)openSince=tick;
  else if(!dropSent&&tick-openSince>=(gripUsed?200u:420u)) {
   dropSent=true;openSince=0;
   impulse={0.f,0.f,false,true};
   impulseUntil=tick+85;
   return output=impulse;
  }
  return output;
 }
};
}







// Native-animation variant: a closed hand supports; the opposite hand leads.
namespace thief {
class FreeHandClimbGesture {
 std::array<ManualClimbHand,2> previous{};
 uint64_t last{},openSince{},pulseUntil{},retryAfter{};
 unsigned guide=2;
 float originX{},originY{},sideSpeed{},flickOrigin{};
 uint64_t riseAt{};
 uint64_t flickAt{},sideRearm{};
 int side{};
 bool raised{};
 unsigned mantleHand=2;
 std::array<float,2> mantleHeight{},mantleX{};
 std::array<bool,2> mantleArmed{};
 unsigned impulseHand=2;
 ManualClimbCommand output{},pulse{};
public:
 void clear(){*this={};}
 bool holding(unsigned i) const{return previous[i].tracked&&previous[i].squeeze;}
 unsigned leadingHand() const{return impulseHand;}
 ManualClimbCommand update(const std::array<ManualClimbHand,2>& hands,uint64_t tick,bool topIntent=false,bool piton=false){
  if(tick==last)return output;
  if(last&&(tick<last||tick-last>100))clear();
  const float dt=last?float(tick-last)*.001f:0.f;
  const auto before=previous;
  previous=hands;last=tick;output={};
  if(!hands[0].tracked||!hands[1].tracked){openSince=0;guide=2;side=0;sideSpeed=0;flickAt=sideRearm=0;return output;}
  const bool left=hands[0].squeeze,right=hands[1].squeeze;
  if(left||right){
   openSince=0;
   if(pulse.drop){pulse={};pulseUntil=0;}
  }
  if(tick<pulseUntil)return output=pulse;
  if(!left&&!right){
   mantleHand=2;mantleArmed={};sideSpeed=0;flickAt=sideRearm=0;
   guide=2;side=0;
   if(!openSince)openSince=tick;
   if(tick-openSince>=260&&tick>=retryAfter){
    retryAfter=tick+450;pulseUntil=tick+110;
    return output=pulse={0,0,false,true};
   }
   return output;
  }
  for(unsigned i=0;i<2;++i){
   const auto& hand=hands[i];
   if(!hand.squeeze||!topIntent){mantleArmed[i]=false;if(mantleHand==i)mantleHand=2;continue;}
   if(!mantleArmed[i]){
    mantleArmed[i]=true;mantleHeight[i]=hand.y;mantleX[i]=hand.x;
    continue;
   }
   if(hand.y>mantleHeight[i]){mantleHeight[i]=hand.y;mantleX[i]=hand.x;}
   const float down=before[i].y-hand.y;
   const float drop=mantleHeight[i]-hand.y;
   if(mantleHand==i&&drop<.045f)mantleHand=2;
   const bool both=left&&right;
   const float minSpeed=both?.52f:.65f,minDrop=both?.085f:.105f;
   if(mantleHand==2&&dt>0&&down/dt>minSpeed&&drop>minDrop&&
      drop>1.45f*std::abs(hand.x-mantleX[i])&&down<.20f){
    mantleHand=i;impulseHand=2;pulseUntil=tick+120;
    return output=pulse={0,1,true,false};
   }
  }
  if(left&&right){guide=2;side=0;sideSpeed=0;flickAt=sideRearm=0;return output;}
  const unsigned free=left?1u:0u;
  const auto& hand=hands[free];
  const float relativeY=hand.y-hands[1-free].y;
  if(guide!=free){guide=free;originX=hand.x;originY=relativeY;riseAt=0;raised=false;side=0;sideSpeed=0;flickAt=sideRearm=0;return output;}
  if(dt<=0)return output;
  const float dx=hand.x-before[free].x,dy=hand.y-before[free].y;
  const float riseStep=relativeY-(before[free].y-before[1-free].y);
  const float travelY=relativeY-originY;
  if(std::hypot(dx,dy)>.24f){guide=2;return output;}
  if(travelY<.055f){raised=false;riseAt=0;}
  if(dy/dt>.62f&&riseStep/dt>.78f&&riseStep>1.15f*std::abs(dx))riseAt=tick;
  const bool upperIntent=travelY>.09f&&travelY>1.15f*std::abs(hand.x-originX);
  if(!raised&&upperIntent&&travelY>.125f&&riseAt&&tick-riseAt<=135&&riseStep>-.008f){
   raised=true;impulseHand=free;pulseUntil=tick+115;
   return output=pulse={0,1,true,false};
  }
  const float nextSideSpeed=dx/dt*.65f+sideSpeed*.35f;
  const float acceleration=(nextSideSpeed-sideSpeed)/dt;
  sideSpeed=nextSideSpeed;
  if(flickAt&&tick-flickAt>125)flickAt=0;
  const float horizontalDominance=piton?1.05f:1.65f;
  if(tick>=sideRearm&&std::abs(sideSpeed)>.85f&&
     acceleration*sideSpeed>0&&std::abs(acceleration)>6.f&&std::abs(dx)>horizontalDominance*std::abs(dy)&&!flickAt){
   flickAt=tick;flickOrigin=before[free].x;
  }
  const float flick=hand.x-flickOrigin;
  if(flickAt&&std::abs(flick)>.09f&&std::abs(sideSpeed)>1.30f&&flick*sideSpeed>0&&
     std::abs(dx)>horizontalDominance*std::abs(dy)){
   flickAt=0;sideRearm=tick+320;impulseHand=free;pulseUntil=tick+85;
   const float height=piton&&std::abs(dy)>.006f?std::clamp(dy/std::abs(dx),-.68f,.68f):0.f;
   return output=pulse={std::copysign(.95f,flick),height,true,false};
  }
  const float lateral=hand.x-originX;
  if(side&&lateral*side<.05f)side=0;
  if(!side&&std::abs(lateral)>.10f&&std::abs(lateral)>.8f*std::abs(travelY))
   side=lateral>0.f?1:-1;
  if(side){
   output.x=.76f*float(side);
  }else if(upperIntent){
   // Offer upward intent below the native automatic jump threshold.
   output.y=.28f;
  }else if(dy/dt<-.25f&&travelY<-.07f&&-dy>1.5f*std::abs(dx)){
   output.y=-std::clamp((-travelY-.04f)/.16f,0.f,1.f);
  }
  return output;
 }
};
}
