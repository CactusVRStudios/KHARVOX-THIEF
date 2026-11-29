#pragma once
#include <algorithm>
#include <cmath>

namespace thief {
// Redirect horizontal movement before collision. A negative commandSpeed keeps
// native speed for constrained posture; standing walking supplies its own speed
// so an animation's start/turn/stop phase cannot delay locomotion.
// Keep vertical/platform fall handling and the vector's fourth lane intact.
inline bool directWalkVelocity(float (&velocity)[4],const float (&direction)[4],float magnitude,float scale,float commandSpeed=-1.f) {
 for(float v:velocity)if(!std::isfinite(v))return false;
 for(float v:direction)if(!std::isfinite(v))return false;
 if(!std::isfinite(magnitude)||magnitude<0||magnitude>1.05f||!std::isfinite(scale)||scale<=0)return false;
 if(!std::isfinite(commandSpeed)||commandSpeed>6.f)return false;
 const float speed=std::hypot(velocity[0],velocity[2]);
 if(speed>8.f)return false; // Native speed bound; XR scale never changes the animation/physics units.
 if(magnitude<.001f){velocity[0]=velocity[2]=0;return true;}
 const float length=std::hypot(direction[0],direction[2]);
 if(length<.001f||length>1.05f||std::abs(direction[1])>1.05f)return false;
 const float requested=commandSpeed>=0?commandSpeed*std::min(magnitude,1.f):speed;
 velocity[0]=direction[0]*(requested/length);velocity[2]=direction[2]*(requested/length);return true;
}
void installAlphaDirectWalk();
}
