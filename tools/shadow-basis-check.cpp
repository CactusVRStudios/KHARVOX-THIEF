#include "shadow_basis.hpp"
#include <array>
#include <cstdio>
#include <limits>
#include <cstring>

int main(){
 auto expect=[](bool ok,const char* name){if(!ok)std::printf("FAIL %s\n",name);return ok;};
 bool ok=true;
 // Live fixture: params+109a0 has range8 and exactly(0,0,0,0) at+10.
 // The original rsqrt(0) poisoned the direction BEFORE the up-vector hook.
 float absent[]{0,0,0,0};
 ok&=expect(thief::repairMissingRainDirection(absent)&&absent[1]==-1.f,"zero native override uses downward fallback");
 const float nan=std::numeric_limits<float>::quiet_NaN();
 float rainOverride[]{nan,nan,nan,0},childOverride[]{nan,nan,nan,0};
 ok&=expect(thief::repairMissingRainDirection(rainOverride)&&thief::repairMissingRainDirection(childOverride)&&
  memcmp(rainOverride,absent,sizeof(absent))==0&&memcmp(childOverride,absent,sizeof(absent))==0,"captured rain override repaired at both consumers");
 float originalUp[]{0,1,0,0};
 ok&=expect(thief::repairParallelShadowUp(originalUp,absent)&&originalUp[0]==1.f,"complete zero-direction to finite-basis path");
 for(auto unchanged:std::array<std::array<float,4>,4>{{{{0,-1,0,0}},{{.6f,-.8f,0,0}},{{0,0,0,1}},{{1e-7f,0,0,0}}}}){
  const auto before=unchanged;ok&=expect(!thief::repairMissingRainDirection(unchanged.data())&&memcmp(before.data(),unchanged.data(),sizeof(before))==0,"valid/nonvector direction unchanged");
 }
 for(float invalid:{std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}){
  float bad[]{0,invalid,0,0};ok&=expect(!thief::repairMissingRainDirection(bad),"nonfinite rain input not hidden");
 }
 for(float sign:{-1.f,1.f}){
  float normal[]{0,sign,0,0},up[]{0,1,0,0},other[]{0,1,0,0};
  ok&=expect(thief::repairParallelShadowUp(up,normal),"vertical rain corrected");
  ok&=expect(thief::repairParallelShadowUp(other,normal)&&memcmp(up,other,sizeof(up))==0,"same basis in both eyes");
  float dot{};for(unsigned i=0;i<3;++i)dot+=up[i]*normal[i];
  ok&=expect(std::isfinite(dot)&&std::abs(dot)<1e-6f,"finite perpendicular basis");
 }
 float tilted[]{.6f,-.8f,0,0},normalUp[]{0,1,0,0},copy[4];memcpy(copy,normalUp,sizeof(copy));
 ok&=expect(!thief::repairParallelShadowUp(normalUp,tilted)&&memcmp(copy,normalUp,sizeof(copy))==0,"valid tilted rain unchanged");
 for(auto bad:std::array<std::array<float,4>,4>{{{{0,0,0,0}},{{0,2,0,0}},{{0,std::numeric_limits<float>::quiet_NaN(),0,0}},{{0,std::numeric_limits<float>::infinity(),0,0}}}}){
  float up[]{0,1,0,0};ok&=expect(!thief::repairParallelShadowUp(up,bad.data())&&up[1]==1,"invalid direction not hidden");
 }
 float almostVertical[]{0,-1,1e-6f,0},up[]{0,1,0,0};
 ok&=expect(thief::repairParallelShadowUp(up,almostVertical),"near-singular basis corrected");
 std::puts(ok?"shadow basis checks passed":"shadow basis checks failed");return ok?0:1;
}
