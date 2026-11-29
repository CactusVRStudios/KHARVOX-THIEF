#include "native_hand_ray.hpp"
#include <cstdio>
#include <stdexcept>
#include <limits>
using namespace circlevr;
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(){try{
 // Measured R016: its flat reticle lifts the target ray while the camera
 // looks down. Correct the job and consumer from one native (+Z) view basis.
 Pose view{{.046618033f,.36781454f,-.018466273f,.92854631f},{-29.01265f,5.7941899f,-11.548531f}};
 float job[4]{.68455404f,.026106533f,.72849464f,.026106533f},target[4]{.68455404f,.026106533f,.72849464f,.026106533f};
 require(thief::nativeHandRayDirection(job,view)&&thief::nativeHandRayDirection(target,view),"measured frame must qualify");
 require(length(Vec3{job[0],job[1],job[2]}-Vec3{.68134391f,-.10015833f,.72507846f})<.00002f,"reticle offset must no longer aim above native camera");
 for(int i=0;i<4;++i)require(job[i]==target[i],"query producer and consumer must agree");
 require(job[3]==.026106533f,"fourth native lane retained exactly");
 for(float yaw:{-3.1f,-1.6f,0.f,1.6f,3.1f})for(float pitch:{-1.4f,-.3f,0.f,.6f,1.4f}){
  view.orientation=Quat::fromAxisAngle({0,1,0},yaw)*Quat::fromAxisAngle({1,0,0},pitch);
  require(thief::nativeHandRayDirection(job,view),"finite orientation accepted");
  const auto d=Vec3{job[0],job[1],job[2]};
  require(length(rotate(conjugate(view.orientation),d)-Vec3{0,0,1})<.00001f,"reach ray uses game forward, never inverted OpenXR forward");
  require(std::abs(length(d)-1)<.00001f,"native reach distance multiplier remains unscaled");
 }
 view.orientation.x=std::numeric_limits<float>::quiet_NaN();const auto saved=job[0];
 require(!thief::nativeHandRayDirection(job,view)&&job[0]==saved,"invalid view must leave native direction intact");
 puts("Native hand ray: measured reticle mismatch, matched producer/consumer, +Z yaw/pitch, unit reach, preserved fourth lane and invalid view passed.");return 0;
 }catch(const std::exception& e){fprintf(stderr,"FAILED: %s\n",e.what());return 1;}}
