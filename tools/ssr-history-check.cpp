#include "ssr_history_policy.hpp"
#include <array>
#include <cstdio>
#include <stdexcept>
using namespace thief;
void require(bool v,const char* message){if(!v)throw std::runtime_error(message);}
int main(){try{
 // Both eyes deliberately share the game's HDR resource address. The eye
 // identity must still prevent a valid left stamp from feeding the right eye.
 SsrHistoryKey key{4,0x1000,1448,1559,26};
 std::array<SsrHistoryStamp,2> history{{{key,100,0,true},{key,100,1,true}}};
 for(unsigned eye=0;eye<2;++eye){
  require(history[eye].reusable(eye,101,key,true),"own previous eye reusable");
  require(!history[1-eye].reusable(eye,101,key,true),"shared native address cannot identify eye");
  require(!history[eye].reusable(eye,100,key,true),"same-frame image is not history");
  require(!history[eye].reusable(eye,102,key,true),"mono interleave/frame gap invalidates history");
  require(!history[eye].reusable(eye,101,key,false),"camera discontinuity invalidates history");
  for(unsigned field=0;field<5;++field){auto changed=key;
   if(field==0)++changed.epoch;if(field==1)++changed.source;if(field==2)++changed.width;
   if(field==3)++changed.height;if(field==4)++changed.format;
   require(!history[eye].reusable(eye,101,changed,true),"changed source/projection/size/format invalidates history");
  }
 }
 // Right-eye failure: even a recorded left image is untrusted until both
 // native jobs have completed and the pair was accepted.
 history[0]={key,101,0,false};history[1].verified=false;
 require(!history[0].reusable(0,102,key,true)&&!history[1].reusable(1,102,key,true),"failed pair cannot seed reflections");
 history={{{key,102,0,true},{key,102,1,true}}};
 require(history[0].reusable(0,103,key,true)&&history[1].reusable(1,103,key,true),"history recovers with next complete pair");
 history[0].frame=UINT64_MAX;
 require(!history[0].reusable(0,0,key,true),"frame overflow is discontinuity");
 require(!history[1].reusable(2,103,key,true),"invalid eye rejected");
 std::puts("PASS SSR history: eye ownership, previous frame, failed pair, resource/size/epoch changes and recovery");return 0;
 }catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}}
