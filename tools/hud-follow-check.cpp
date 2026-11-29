#include "hud_follow.hpp"
#include <cstdio>
#include <stdexcept>
using namespace circlevr;
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
bool near(Vec3 a,Vec3 b,float epsilon=.0001f){return length(a-b)<epsilon;}
Pose head(float yaw,float pitch=0,float roll=0,Vec3 p={0,1.6f,0}){
 return {Quat::fromAxisAngle({0,1,0},yaw)*Quat::fromAxisAngle({1,0,0},pitch)*Quat::fromAxisAngle({0,0,1},roll),p};
}
int main(){try{
 thief::HudFollow follow;
 auto a=follow.update(head(0),10,1);
 require(near(a.position,{0,1.6f,-2}),"initial placement remains two metres ahead");
 auto b=follow.update(head(.1f,-.4f, .5f,{.3f,1.8f,0}),10,1);
 require(near(a.position,b.position)&&a.orientation==b.orientation,"duplicate timestamps must not snap to the head (old regression)");
 b=follow.update(head(.1f,-.4f, .5f,{.3f,1.8f,0}),10.01,1);
 auto forward=rotate(b.orientation,{0,0,-1}),right=rotate(b.orientation,{1,0,0});
 require(forward.x<0&&forward.x>-.1f&&forward.y<0&&forward.y>-.4f,"small yaw below ten degrees and downward pitch both follow smoothly");
 require(std::abs(right.y)<.00001f,"head roll cannot tilt HUD lettering");
 auto anchor=b.position-forward*2;
 require(anchor.x>0&&anchor.x<.3f&&anchor.y>1.6f&&anchor.y<1.8f,"physical translation and height are smoothed too");
 Pose reference{};
 for(int hz:{30,45,72,90,120,144}){
  thief::HudFollow f;f.update(head(0),0,1);Pose p;
  for(int i=1;i<=hz;++i)p=f.update(head(.7f,-.9f,.6f,{.4f,1.9f,0}),double(i)/hz,1);
  if(hz==30)reference=p;
  require(near(p.position,reference.position,.00003f)&&near(rotate(p.orientation,{0,0,-1}),rotate(reference.orientation,{0,0,-1}),.00003f),"rate-independent convergence with real and generated frame rates");
  require(rotate(p.orientation,{0,0,-1}).y<-.7f,"HUD remains visible while looking down at the card");
 }
 follow.reset();follow.update(head(3.13f),20,1);
 b=follow.update(head(-3.13f),20.01,1);
 require(rotate(b.orientation,{0,0,-1}).z>.999f,"yaw wrap takes shortest path, not full rotation");
 b=follow.update(head(.8f),20.02,2);
 require(near(rotate(b.orientation,{0,0,-1}),rotate(head(.8f).orientation,{0,0,-1})),"recenter discards old reference immediately");
 b=follow.update(head(-.5f),21,2);
 require(near(rotate(b.orientation,{0,0,-1}),rotate(head(-.5f).orientation,{0,0,-1})),"tracking gap does not replay a stale HUD path");
 follow.reset();b=follow.update(head(.2f,.5f),21.001,2);
 require(near(rotate(b.orientation,{0,0,-1}),rotate(head(.2f,.5f).orientation,{0,0,-1})),"cinema/menu reset starts from current head pose");
 for(int i=1;i<40;++i){b=follow.update(head(.2f,1.5707963f),21.001+i*.01,2);
  require(std::isfinite(b.position.x)&&std::abs(rotate(b.orientation,{1,0,0}).y)<.00001f,"vertical gaze cannot roll or invalidate the HUD");}
 puts("HUD follow: smooth yaw/pitch/translation, no roll, timestamp regression, 30-144 Hz parity, wrap/recenter/gaps/poles passed.");return 0;
 }catch(const std::exception& e){fprintf(stderr,"FAILED: %s\n",e.what());return 1;}}
