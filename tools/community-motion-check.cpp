// Includes Shaak4 community-vr-1.3 manual-climb-check (1eedf37). Keep tests active in Release.
#include "manual_climb_gesture.hpp"
#include "ground_arm_jump.hpp"
#include "community_motion.hpp"
#include "grass_cover.hpp"
#include "community_cinema.hpp"
#include "physical_rope_pull.hpp"
#include "physical_swimming.hpp"
#include "physical_bar_swing.hpp"
#include <cstdio>
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"Check failed on line %d: %s\n",__LINE__,#x);return 1;} } while(false)
using namespace thief;
int main() {
 ManualClimbGesture gesture;
 std::array<ManualClimbHand,2> hands{{{0,0,true,false,true},{0,0,true,false,true}}};
 CHECK(gesture.update(hands,100).y==0);
 hands[0].squeeze=true;
 CHECK(gesture.update(hands,110).y==0);
 hands[0].y=-.12f;
 const auto pull=gesture.update(hands,160);
 CHECK(pull.y>.2f&&!pull.launch);
 CHECK(gesture.update(hands,160).y==pull.y);
 hands[0].squeeze=false;
 CHECK(!gesture.update(hands,170).launch);
 CHECK(!gesture.update(hands,180).launch);
 CHECK(!gesture.update(hands,270).launch);
 hands[0]={0,0,true,true,false};
 gesture.update(hands,280);
 hands[0].reachable=true;hands[0].y=-.2f;
 CHECK(gesture.update(hands,290).y==0); // Acquiring contact starts at the current hand pose.
 hands[0]={0,0,true,false,true};gesture.update(hands,300);
 hands[0].squeeze=true;gesture.update(hands,310);
 hands[0].y=-.08f;CHECK(gesture.update(hands,360).y>0);
 for(uint64_t t=370;t<450;t+=10)gesture.update(hands,t);
 CHECK(gesture.update(hands,450).y==0);
 hands[0].tracked=false;
 CHECK(!gesture.update(hands,460).launch);
 gesture.clear();
 hands[0]={0,0,true,false,true};gesture.update(hands,500);
 hands[0].squeeze=true;gesture.update(hands,510);
 hands[0].y=-.12f;gesture.update(hands,550);
 hands[0].y=-.24f;CHECK(gesture.update(hands,590).launch);
 gesture.clear();
 hands[0]={0,0,true,false,true};hands[1]=hands[0];gesture.update(hands,700);
 hands[0].squeeze=true;gesture.update(hands,710);
 hands[0].y=.14f;
 const auto down=gesture.update(hands,750);
 CHECK(down.y<-.4f&&down.x==0&&!down.launch);
 hands[0].squeeze=false;CHECK(!gesture.update(hands,760).drop);
 CHECK(!gesture.update(hands,840).drop);
 CHECK(!gesture.update(hands,920).drop);
 CHECK(gesture.update(hands,960).drop);
 gesture.clear();
 hands[0]=hands[1];gesture.update(hands,1000);
 hands[0].squeeze=true;gesture.update(hands,1010);
 hands[0].x=-.17f;hands[0].y=-.13f;
 const auto lateral=gesture.update(hands,1060);
 CHECK(lateral.x>.5f&&!lateral.launch);
 CHECK(gesture.update(hands,1070).x==0);
 hands[0].x=.3f;
 CHECK(gesture.update(hands,1080).x==0&&gesture.holding(0));
 gesture.clear();
 hands[0]=hands[1];
 for(uint64_t t=1100;t<1520;t+=60)CHECK(!gesture.update(hands,t).drop);
 CHECK(gesture.update(hands,1520).drop);
 gesture.clear();
 hands[1].tracked=false;
 for(uint64_t t=1600;t<2200;t+=60)CHECK(!gesture.update(hands,t).drop);
 FreeHandClimbGesture free;
 hands={{{0,0,true,true,true},{0,0,true,false,true}}};
 free.update(hands,2300);
 hands[1].x=.12f;
 CHECK(free.update(hands,2350).x>0);
 CHECK(free.update(hands,2360).x>0);
 CHECK(free.update(hands,2445).x>0);
 hands[1].x=.04f;
 CHECK(free.update(hands,2448).x==0);
 hands[1].x=-.12f;
 CHECK(free.update(hands,2450).x<0);
 hands[1].squeeze=true;
 CHECK(free.update(hands,2452).x==0);
 hands[1].squeeze=false;hands[1].x=0;
 free.update(hands,2460);
 hands[1].x=0;hands[1].y=.07f;
 CHECK(!free.update(hands,2470).launch);
 hands[1].y=.11f;
 const auto preview=free.update(hands,2480);
 CHECK(preview.y>.12f&&preview.y<.35f&&!preview.launch);
 hands[1].y=.17f;
 CHECK(free.update(hands,2500).launch&&free.leadingHand()==1);
 free.clear();
 hands[0].squeeze=false;
 for(uint64_t t=2600;t<2860;t+=65)CHECK(!free.update(hands,t).drop);
 CHECK(free.update(hands,2860).drop);
 hands[0].squeeze=true;
 CHECK(!free.update(hands,2870).drop);
 GroundArmJump jump;
 CHECK(!jump.update(3000,{0,0}));
 CHECK(!jump.update(3020,{0,0}));
 for(unsigned i=1;i<=12;++i)
    CHECK(!jump.update(3020+i*20,{.008f*i,.008f*i}));
 jump.clear();jump.update(3400,{0,0});jump.update(3420,{0,0});
 for(unsigned i=1;i<=5;++i)
    CHECK(!jump.update(3420+i*20,{.03f*i,0}));
 jump.clear();jump.update(3600,{0,0});jump.update(3620,{0,0});
 CHECK(!jump.update(3640,{.035f,.030f}));
 CHECK(!jump.update(3660,{.070f,.065f}));
 CHECK(!jump.update(3680,{.105f,.100f}));
 CHECK(jump.update(3700,{.140f,.135f}));
 CHECK(!jump.update(3790,{.140f,.135f}));
 free.clear();
 hands={{{0,0,true,true,true},{0,0,true,true,true}}};
 CHECK(!free.update(hands,4000,true).launch);
 hands[0].y=-.08f;
 CHECK(!free.update(hands,4030,true).launch);
 hands[0].y=-.16f;
 CHECK(free.update(hands,4060,true).launch&&free.leadingHand()==2);
 free.clear();
 hands[0].y=0;free.update(hands,4200,false);
 hands[0].y=-.16f;
 CHECK(!free.update(hands,4240,false).launch);
 jump.clear();jump.update(4300,{0,0},true);jump.update(4320,{0,0},true);
 for(unsigned i=1;i<=12;++i)
    CHECK(!jump.update(4320+i*20,{.024f*i,.024f*i},true));
 jump.clear();jump.update(4700,{0,0},true);jump.update(4720,{0,0},true);
 for(unsigned i=1;i<5;++i)
    CHECK(!jump.update(4720+i*20,{.05f*i,.049f*i},true));
 CHECK(jump.update(4820,{.25f,.245f},true));
 free.clear();
 hands={{{0,0,true,true,true},{0,0,true,false,true}}};
 free.update(hands,4400);
 hands[1].x=.025f;CHECK(!free.update(hands,4440).launch);
 hands[1].x=.050f;CHECK(!free.update(hands,4480).launch);
 hands[1].x=.075f;CHECK(!free.update(hands,4520).launch);
 hands[1].x=.125f;
 const auto slowSide=free.update(hands,4580);
 CHECK(slowSide.x>0&&!slowSide.launch);
 CHECK(!free.update(hands,4610).launch);
 hands[1].x=.172f;CHECK(!free.update(hands,4630).launch);
 hands[1].x=.23f;
 const auto sideJump=free.update(hands,4650);
 CHECK(sideJump.launch&&sideJump.x>.8f&&sideJump.y==0&&free.leadingHand()==1);
 jump.clear();
 jump.update(4900,{0,0},true,true);
 for(unsigned i=1;i<=12;++i){
   const float swing=i%2?.055f:-.055f;
   CHECK(!jump.update(4900+i*20,{swing,-swing},true,true));
 }
 CHECK(!jump.update(5160,{.01f,.09f},true,true));
 CHECK(!jump.update(5180,{.06f,.135f},true,true));
 CHECK(!jump.update(5200,{.11f,.18f},true,true));
 CHECK(jump.update(5220,{.16f,.225f},true,true));
 free.clear();
 hands={{{0,0,true,true,true},{0,0,true,true,true}}};
 CHECK(!free.update(hands,5300,true).launch);
 hands[0].y=-.04f;hands[1].y=-.04f;
 CHECK(!free.update(hands,5370,true).launch);
 hands[0].y=-.09f;hands[1].y=-.09f;
 CHECK(free.update(hands,5450,true).launch&&free.leadingHand()==2);
 free.clear();
 hands={{{0,0,true,true,true},{0,0,true,false,true}}};
 free.update(hands,5500);
 hands[0].y=.06f;hands[1].y=.06f;
 CHECK(!free.update(hands,5530).launch);
 hands[0].y=.14f;hands[1].y=.14f;
 CHECK(!free.update(hands,5560).launch);
 hands[1].x=.025f;hands[1].y=.23f;
 CHECK(!free.update(hands,5600).launch);
 hands[1].x=.050f;hands[1].y=.28f;
 CHECK(free.update(hands,5640).launch);

 HandRopeClimb rope;
 CHECK(rope.update(100,{.2f,0},{true,false},false)==0);
 CHECK(rope.update(150,{.04f,0},{true,false},false)==1);
 CHECK(rope.update(160,{.04f,0},{true,false},true)==0);
 CHECK(rope.update(180,{.20f,0},{true,false},false)==0);
 CHECK(rope.update(200,{.04f,0},{true,false},false)==0);
 CHECK(rope.update(220,{0,-.2f},{false,true},false)==0);
 CHECK(rope.update(260,{0,-.04f},{false,true},false)==-1);
 CHECK(rope.update(280,{0,-.04f},{false,false},false)==0);
 PhysicalRopePull ground;
 CHECK(!ground.update(100,{.3f,0},{true,false}));
 CHECK(ground.update(150,{.15f,0},{true,false}));
 CHECK(!ground.update(160,{.15f,0},{false,false}));
 PhysicalBarSwing swing;
 CHECK(!swing.update(100,.3f,true,false).ready);
 CHECK(!swing.update(140,.2f,true,false).ready);
 CHECK(swing.update(180,.32f,true,false).ready);
 CHECK(swing.update(200,.32f,false,true).jump);
 CHECK(!swing.update(500,.32f,false,true).jump);
 PhysicalSwimming swim;
 auto stroke=[&](uint64_t t,float y,float z,bool grip){
  return swim.update(t,{{{-.2f,y,z},{.2f,y,z}}},grip);
 };
 using Swim=PhysicalSwimming::Motion;
 CHECK(stroke(100,0,0,false)==Swim::None);
 stroke(140,0,0,false);
 CHECK(stroke(180,0,.15f,false)==Swim::Forward);
 CHECK(stroke(400,0,0,true)==Swim::None);
 stroke(440,0,0,true);
 CHECK(stroke(490,.15f,0,true)==Swim::ReachForExit);

 thief::hands::Snapshot input{};
 input.session=2;input.bindingsEpoch=3;input.tick=100;input.headTracked=input.focused=true;
 for(auto& h:input.hands){h.tracked=true;h.grip.orientation.w=1;}
 input.hands[0].grip.position.x=-.2f;input.hands[1].grip.position.x=.2f;
 MotionWheel wheel;
 CHECK(wheel.update(input,{true,true},0)==0&&wheel.pair);
 input.hands[1].grip.position.y=-.3f;input.tick+=50;
 CHECK(wheel.update(input,{true,true},0)>.05f);
 input.tick+=30;
 CHECK(wheel.update(input,{true,true},-.5f)==-.5f&&wheel.stick&&!wheel.pair);
 for(int i=0;i<6;++i){input.tick+=50;CHECK(wheel.update(input,{true,false},0)==0);}
 CHECK(!wheel.stick&&wheel.grips[0].captured);
 input.hands[0].grip.orientation={0,0,-.4f,.916515f};input.tick+=50;
 CHECK(wheel.update(input,{true,false},0)>.1f);
 input.tick+=120;CHECK(wheel.update(input,{true,false},0)==0);
 input.hands[0].tracked=false;CHECK(wheel.update(input,{true,false},0)==0&&!wheel.grips[0].captured);
 MotionFrame frame{{{1,1},2},2,3,input.tick,true,false,false,{true,true}};
 publishMotion(frame);
 CHECK(motionFrame(input,input.tick).indicator());
 CHECK(!motionFrame(input,input.tick+101).indicator());
 ++input.bindingsEpoch;CHECK(!motionFrame(input,input.tick).indicator());
 --input.bindingsEpoch;input.focused=false;CHECK(!motionFrame(input,input.tick).indicator());

 XrCompositionLayerQuad quad[2]{};XrView eyes[2]{};
 const XrCompositionLayerBaseHeader* layers[2]{};
 for(int i=0;i<2;++i){
  quad[i].type=XR_TYPE_COMPOSITION_LAYER_QUAD;quad[i].pose.orientation.w=1;
  quad[i].eyeVisibility=i?XR_EYE_VISIBILITY_RIGHT:XR_EYE_VISIBILITY_LEFT;
  quad[i].size={3.f,1.6875f};quad[i].pose.position.z=-2;
  quad[i].subImage.imageArrayIndex=i;
  layers[i]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad[i]);
  eyes[i].pose.position.x=i?.032f:-.032f;
 }
 communityCinema::Film film;
 CHECK(film.prepare(layers,eyes)&&film.layer.viewCount==2&&film.views[1].subImage.imageArrayIndex==1);
 CHECK(film.views[0].fov.angleLeft<0&&film.views[0].fov.angleRight>film.views[1].fov.angleRight);
 eyes[1].pose.position.z=-3;CHECK(!film.prepare(layers,eyes));
 grass::Contact contact;
 NativeInputIdentity player{{1,2},1};
 float root[3]{};
 contact.sample(player,123,100,true,root);
 contact.observe(999,true,101);CHECK(!contact.covered(player.actor,101));
 contact.observe(123,true,105);CHECK(contact.covered(player.actor,106));
 CHECK(!contact.covered({1,3},106));
 contact.observe(123,false,150);CHECK(contact.covered(player.actor,150));
 contact.sample(player,123,170,false,root);CHECK(!contact.covered(player.actor,171));
 contact.sample(player,123,200,true,root);CHECK(!contact.covered(player.actor,205));
 contact.observe(123,true,210);CHECK(contact.covered(player.actor,215));
 root[0]=.03f;contact.sample(player,123,225,true,root);CHECK(!contact.covered(player.actor,225));
 contact.observe(123,true,226);CHECK(!contact.covered(player.actor,350));
 std::puts("Community motion, grass and cinema checks passed.");
}
