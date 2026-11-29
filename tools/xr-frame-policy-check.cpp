#include "xr_frame_policy.hpp"
#include "internal_graphics.hpp"
#include <thread>
#include "transport_hotkey.hpp"
#include "xr_output_timing.hpp"
#include "overlay_measurement.hpp"
#include "framegen/real_frame_submission.hpp"
#include "framegen/policy.hpp"
#include <cstdio>
#include <stdexcept>
#include <limits>
#include <cstring>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "room_bootstrap.hpp"
#include "diagnostic_input.hpp"
static int timerCheck(){
 LARGE_INTEGER frequency{};QueryPerformanceFrequency(&frequency);
 auto now=[&]{LARGE_INTEGER q{};QueryPerformanceCounter(&q);return q.QuadPart*1000./frequency.QuadPart;};
 HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
 if(!timer)throw std::runtime_error("high-resolution timer creation failed");
 struct Cleanup{HANDLE h;~Cleanup(){CloseHandle(h);}}cleanup{timer};
 for(double hz:{90.,72.})for(bool phased:{false,true}){
  thief::XrPhaseGuard clock;const double period=1000/hz;double previous=now(),first=previous,minimum=1000,maximum=0;
  constexpr unsigned count=180;
  for(unsigned frame=0;frame<count;++frame){
   const double ready=now();
   const double delay=phased?clock.delay(ready,previous,period,true):std::max(0.,previous+period-ready);
   if(delay>0){LARGE_INTEGER due{};due.QuadPart=-std::max<LONGLONG>(1,LONGLONG(delay*10000));
    if(!SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE)||WaitForSingleObject(timer,100)!=WAIT_OBJECT_0)throw std::runtime_error("native timer wait failed");}
   const double actual=now();minimum=std::min(minimum,actual-previous);maximum=std::max(maximum,actual-previous);previous=actual;
  }
  const double mean=(previous-first)/count;
  std::printf("native timer targetHz=%.0f policy=%s frames=%u meanMs=%.6f measuredHz=%.6f minMs=%.6f maxMs=%.6f; standalone CPU diagnostic, not headset display\n",hz,phased?"R072-phase":"R070-relative",count,mean,1000/mean,minimum,maximum);
 }
 return 0;
}
#endif

static void require(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
static void overlayMeasurementCheck(){
 thief::OverlayMeasurement meter;
 uint64_t produced=0;
 meter.sample(0,1,produced,0,false);
 for(unsigned tick=1;tick<=64;++tick){
  const unsigned phase=(tick-1)%8;
  if(phase==0)++produced;
  const bool accepted=tick%2==1,generated=phase>=4;
  const uint64_t serial=2*produced+(generated?1:0);
  meter.sample(tick/64.,1,produced,accepted?serial:0,generated);
  if(tick<64)require(!meter.stats.rates.valid,"first stereo window needs a full second");
 }
 const auto rates=meter.stats.rates;
 require(rates.valid&&rates.fresh==8&&rates.produced==8&&rates.output==16&&rates.submissions==32&&rates.repeats==50,
  "waiting ticks preserve native, generated and repeated stereo counts");
 for(unsigned tick=65;tick<=128;++tick)meter.sample(tick/64.,1,produced,0,false);
 require(meter.stats.rates.valid&&meter.stats.rates.submissions==0&&meter.stats.rates.fresh==0&&meter.stats.rates.repeats==0,
  "a window with no accepted stereo image must publish zero rates");
 meter.sample(2.25,0,produced,0,false);
 require(!meter.stats.rates.valid,"leaving stereo clears previous rates");
 meter.sample(3,3,produced,17,false);
 meter.sample(4,3,produced,0,false);
 require(meter.stats.rates.valid&&meter.stats.rates.fresh==1&&meter.stats.rates.repeats==0,"stereo menu starts with independent image identity");
 meter.sample(4.25,2,produced,0,false);
 require(!meter.stats.rates.valid,"switching from stereo menu to stereo film starts a new window");
 puts("Performance overlay checks passed: missing pairs, real/FG output, repeated submissions, zero-rate windows and scene changes.");
}
// Model the OFXR admission rule observed in layer_wait_frame_impl and
// layer_begin_frame_impl: two Wait calls across unended application frames
// request a presenter handover that cannot complete until End arrives.
// This is a local regression fixture, not OFXR source or a GPU implementation.
struct BridgeAdmission {
 bool open{},waited{},promotion{};unsigned overlaps{},begins{},ends{};
 void wait(){if(open&&++overlaps>=2)promotion=true;waited=true;}
 int begin(){if(promotion)return -2;if(!waited)return -37;waited=false;open=true;++begins;return 0;}
 void end(){require(open,"End requires an admitted Begin");open=false;overlaps=0;++ends;}
};
static void bridgeCheck(){
 BridgeAdmission old;
 for(unsigned frame=0;frame<2;++frame){old.wait();require(old.begin()==0,"first two old frames begin");
  const auto plan=thief::xrFrameSubmissionPlan(true,true,false,0,1);if(plan.endFrame)old.end();}
 old.wait();require(old.begin()==-2,"reproduce OFXR runtime failure before first game image");
 for(auto runtime:{"SteamVR/OpenXR","VirtualDesktopXR","Oculus","unknown"}){
  require(thief::xrRuntimePacesCompletedFrames(runtime,true),"OFXR owns completed-frame timing on every runtime");
  for(bool cinema:{false,true}){
   BridgeAdmission bridge;circle::motor::RealFrameSubmission fresh;
   uint64_t held{};unsigned unique{},repeats{},empty{};
   for(unsigned frame=0;frame<1200;++frame){
    bridge.wait();require(bridge.begin()==0,"balanced OFXR loop must never promote an unfinished frame");
    const bool visible=frame>=3&&frame%100<98;
    const bool render=frame%120<115;
    // A slow-loading native producer, then irregular production plus gaps.
    if(frame>=200&&frame%5==0)held=frame;
    if(frame==600)held=0; // level/route invalidates retained imagery
    const bool newImage=fresh.fresh(held);const unsigned base=held?(cinema?2:1):0;
    const auto plan=thief::xrFrameSubmissionPlan(visible,render,newImage,base,base+2,true);
    require(plan.endFrame,"external route closes every frame, including loading and hidden state");
    require((visible&&render&&held)?plan.layerCount==base+2:plan.layerCount==0,"retain both cinema eyes or projection with overlays; no overlay-only startup");
    bridge.end();const bool delivered=plan.layerCount!=0;
    if(delivered&&newImage)++unique;else if(delivered)++repeats;else ++empty;
    fresh.accept(held,delivered&&newImage,true);
   }
   require(bridge.begins==bridge.ends&&unique&&repeats&&empty,"balanced admissions across startup, gaps and visibility changes");
   require(unique<200,"held images must not be counted as fresh native/FG frames");
  }
 }
}
static void hotkeyCheck(){
 thief::TransportStopHotkey key;
 for(unsigned press=0;press<20;++press){
  require(!key.update(false,true,false),"neutral does not stop VR");
  require(!key.update(false,true,true),"default-off F10 opens OFXR without stopping VR");
  require(!key.update(false,true,true),"held overlay key cannot stop VR");
 }
 require(!key.update(true,true,true),"enabling while held must not stop VR");
 key.update(true,false,false);
 require(!key.update(true,false,true),"background game ignores diagnostic F10");
 require(!key.update(true,true,true),"focus gain with held key must not stop VR");
 key.update(true,true,false);
 require(key.update(true,true,true),"fresh foreground F10 with Debug Hotkeys stops VR");
 require(!key.update(true,true,true),"held diagnostic key fires only once");
 key.update(false,true,false);
 require(!key.update(false,true,true),"disabled diagnostics remain harmless after prior use");
 puts("Transport hotkey checks passed: default-off F10, held keys, opt-in, background and focus recovery.");
}
int main(int argc,char** argv){try{
 overlayMeasurementCheck();
 {
  circle::fg::Cadence fg;circle::motor::RealFrameSubmission delivered;
  for(uint64_t source=1;source<=10000;++source){
   const uint64_t midpoint=source*2,endpoint=source*2+1;
   require(!fg.pending,"previous endpoint retired before next input");
   // A missed deadline or failed EndFrame must consume neither output.
   for(unsigned retry=0;retry<source%4;++retry){
    fg.accept(circle::fg::Output::Generated,source,false);
    delivered.accept(midpoint,true,false);
    require(!fg.pending&&delivered.fresh(midpoint),"midpoint survives deadline expiry/retry");
   }
   fg.accept(circle::fg::Output::Generated,source,true);delivered.accept(midpoint,true,true);
   require(fg.pending==source&&!delivered.fresh(midpoint),"accepted midpoint pins exact real endpoint");
   require(!fg.canGenerate(source+1),"new producer cannot replace owed endpoint");
   fg.accept(circle::fg::Output::Real,source+1,true);
   require(fg.pending==source,"wrong endpoint cannot clear obligation");
   fg.accept(circle::fg::Output::Real,source,false);delivered.accept(endpoint,true,false);
   require(fg.pending==source&&delivered.fresh(endpoint),"failed real submission remains pending");
   fg.accept(circle::fg::Output::Real,source,true);delivered.accept(endpoint,true,true);
   require(!fg.pending&&fg.lastReal==source&&!delivered.fresh(endpoint),"matching endpoint accepted once");
  }
  puts("FG deadline checks passed: 10,000 midpoint/endpoint pairs, expiry/retry, failed submission and producer-ahead ordering.");
 }
 require(thief::xrFreshWaitBudget(100,111,11.111,1.5,true)==9,"deadline reserves transfer/end time");
 require(thief::xrFreshWaitBudget(112,111,11.111,1.5,true)==0,"missed target never adds wait");
 require(thief::xrFreshWaitBudget(100,10000,11.111,1.5,true)<=11.111,"distant prediction cannot create long wait");
 require(thief::xrFreshWaitBudget(100,0,11.111,1.5,false)<6,"missing conversion uses bounded fallback");
 require(thief::xrFreshWaitBudget(100,111,0,1.5,true)==0,"invalid period declines wait");
 require(thief::xrFreshWaitBudget(100,111,11.111,8,true)<3,"expensive copy reduces waiting");
 require(thief::xrRetainRealPair(false,false,false,true,true),"complete native real pair may repeat");
 require(!thief::xrRetainRealPair(false,true,false,true,true)&&!thief::xrRetainRealPair(false,false,true,true,true),"no filler in generated sequence");
 require(!thief::xrRetainRealPair(false,false,false,false,true)&&!thief::xrRetainRealPair(false,false,false,true,false),"route/epoch invalidates retention");
 auto retained=thief::xrFrameSubmissionPlan(true,true,false,1,3,false,true);
 require(retained.endFrame&&retained.layerCount==3,"retained native image closes frame with original projection");
 thief::RoomBootstrapInfo placement;placement.anchorValid=1;placement.head[1]=1.6f;placement.screen[1]=2.84f;placement.screen[2]=-5;
 auto same=thief::rebaseRoomAnchor(placement,{0,1.6f,0,0});require(std::abs(same[1]-2.84f)<.0001f&&same[2]==-5,"room placement retained with unchanged tracking origin");
 auto moved=thief::rebaseRoomAnchor(placement,{10,2.6f,20,1.5707963268f});require(std::abs(moved[0]-5)<.0001f&&std::abs(moved[1]-3.84f)<.0001f&&std::abs(moved[2]-20)<.0001f,"room placement rebased across translated/rotated XR local origins");
 require(thief::roomYaw(.70710678f,0,0,.70710678f)==0,"vertical gaze uses stable yaw fallback");

 require(!thief::internalGraphicsWork(),"native thread not excluded by default");
 {thief::InternalGraphicsScope outer;require(thief::internalGraphicsWork(),"XR work excluded from native capture locks");
  {thief::InternalGraphicsScope inner;require(thief::internalGraphicsWork(),"nested preparation scope");}
  bool isolated=false;std::thread native([&]{isolated=!thief::internalGraphicsWork();});native.join();require(isolated,"native rendering on another thread remains captured");
 }
 require(!thief::internalGraphicsWork(),"internal graphics scope restored");

 for(unsigned frame=0;frame<900;++frame){
  const auto room=thief::xrFrameSubmissionPlan(true,true,false,1,1,false,true);
  require(room.endFrame&&room.layerCount==1,"room submits fresh tracked views for ten seconds without any new game image");
  const auto immersive=thief::xrFrameSubmissionPlan(true,true,false,1,1,false,false);
  require(!immersive.endFrame,"immersive native no-repeat policy unchanged");
 }
 require(thief::xrFrameSubmissionPlan(false,true,false,1,1,false,true).layerCount==0,"invisible room synchronization frames stay empty");
 require(thief::xrFrameSubmissionPlan(true,false,false,1,1,false,true).layerCount==0,"room honors shouldRender");
 require(thief::xrFrameSubmissionPlan(true,true,false,0,1,false,true).layerCount==0,"overlay alone cannot pose as an independent base frame");

#ifdef _WIN32
 if(argc==2&&!std::strcmp(argv[1],"--timers"))return timerCheck();
 if(argc==3&&!std::strcmp(argv[1],"--debug-hotkeys")){
  const bool expected=!std::strcmp(argv[2],"1");
  require(debugHotkeysEnabled()==expected,"launch-time debug hotkey opt-in");
  if(!expected)for(int key=VK_F1;key<=VK_F12;++key)require(!debugHotkeyDown(key),"disabled debug polls must ignore all keys");
  puts("Debug hotkey environment check passed.");return 0;
 }
#endif
 bridgeCheck();
 hotkeyCheck();
 require(thief::xrRuntimePacesCompletedFrames("Oculus"),"Meta must own successful frame pacing");
 for(auto runtime:{"VirtualDesktopXR","SteamVR/OpenXR","","unknown"})
  require(!thief::xrRuntimePacesCompletedFrames(runtime),"other and unknown runtime guards remain unchanged");
 const double period=1000.0/90;
 for(double hz:{72.,90.,120.,144.}){
  thief::XrPhaseGuard clock;double previous=1000000,first=previous,p=1000/hz;
  for(unsigned frame=0;frame<10000;++frame){
   // Variable CPU work plus measured-style Windows wake lateness. A clock
   // rebased on every ACTUAL wake loses ~2Hz here despite ample CPU/GPU budget.
   const double ready=previous+1+(frame%4)*.4;
   const double delay=clock.delay(ready,previous,p,true);
   const double actual=ready+delay+.20+(frame%5)*.04;
   require(delay>=0&&actual-previous>=p-std::min(1.,p*.1),"no tightly bunched catch-up frames");
   require(std::abs(actual-(first+(frame+1)*p))<.5,"small wake errors must not accumulate across ten thousand frames");
   previous=actual;
  }
  require(std::abs(10000*1000/(previous-first)-hz)<.001,"steady throughput retains the requested refresh");
  const double stalled=previous+250;
  require(clock.delay(stalled,previous,p,true)==0&&clock.rebased,"long work stall rebases immediately, no extra idle period");
  require(std::abs(clock.delay(stalled+2,stalled,p,true)-(p-2))<1e-6,"after a stall restart one cadence, never drain expired slots");
 }
 thief::XrPhaseGuard clock;
 require(clock.delay(2,0,period,false)==0&&!clock.active,"startup and completed Meta frames bypass pacing");
 require(std::abs(clock.delay(4,2,period,true)-(period-2))<1e-6,"VDXR and abandoned Meta frames retain retry guard");
 require(clock.delay(30,25,0,true)==0&&!clock.active,"unknown period resets the clock");
 require(clock.delay(30,35,period,true)==0,"backwards clock cannot wait");
 require(clock.delay(30,25,std::numeric_limits<double>::quiet_NaN(),true)==0,"invalid period rejected");
 clock={};clock.delay(2,0,period,true);
 const double overslept=period+5;
 require(clock.delay(overslept+.5,overslept,period,true)>period-1&&clock.rebased,"large timer wake delay cannot compress the next interval");
 require(std::abs(clock.delay(101,100,1000./72,true)-(1000./72-1))<1e-6,"refresh changes start a new phase");
 require(clock.delay(102,101,period,false)==0&&!clock.active,"Meta successful frame clears prior abandoned-frame phase");
 thief::XrOutputTiming output;
 output.add(0,1,2,false);output.add(10,1,2,true);output.add(22,1,2,false);
 require(output.generated.count==1&&output.generated.mean()==10&&output.real.mean()==12,"separate midpoint and endpoint intervals");
 auto q=output.percentiles();require(q[0]==10&&q[2]==12,"submission percentiles use individual successful intervals");
 output.clearWindow();output.add(32,1,2,true);require(output.generated.mean()==10,"report windows retain the preceding output");
 output.add(80,2,2,false);output.add(130,2,3,false);require(output.real.count==0,"epoch and route transitions do not contaminate intervals");
 output.breakContinuity();output.add(500,2,3,false);require(output.real.count==0,"hidden session resets continuity");
 for(unsigned i=1;i<=2100;++i)output.add(500+10*i,2,3,false);
 require(output.samples==2048&&output.overflow==53&&output.real.count==2100,"diagnostic is bounded even at unusually high refresh");
 thief::XrDisplayCadence cadence;
 require(cadence.observe(13888889)==13888889,"72 Hz runtime must not be overridden by a fixed 90 Hz value");
 require(cadence.observe(27777778)==13888889,"runtime half-rate throttle must not halve FG producer again");
 require(cadence.observe(55555556)==13888889,"quarter-rate throttle must not become new display refresh");
 require(cadence.observe(11111111)==11111111,"faster observed native cadence updates fallback");
 require(cadence.displayRate(120)&&cadence.observe(33333333)==8333333,"explicit display query takes precedence over throttling");
 require(cadence.displayRate(72)&&cadence.observe(11111111)==13888889,"explicit refresh reduction overrides older fastest observation");
 require(!cadence.displayRate(0)&&!cadence.displayRate(std::numeric_limits<float>::quiet_NaN()),"invalid refresh query rejected");
 require(cadence.observe(0)==13888889,"bad period cannot invalidate known display rate");
 cadence={};require(cadence.observe(16666667)==16666667,"new session discards stale rate estimate");
 circle::motor::RealFrameSubmission fresh;
 // Model a runtime which promotes READY -> SYNCHRONIZED -> VISIBLE only
 // after completed frames. A producer is unavailable until visibility.
 unsigned state=0;
 for(unsigned frame=0;frame<2;++frame){
  auto p=thief::xrFrameSubmissionPlan(state==2,true,fresh.fresh(0),0,1);
  require(p.endFrame&&!p.layerCount,"startup must finish empty despite shouldRender=true and an overlay");
  fresh.accept(0,p.layerCount!=0,p.endFrame);if(p.endFrame)++state;
 }
 require(state==2&&fresh.submitted==0,"startup must reach visibility without consuming an image");
 // Real pair, its generated midpoint, and next real pair each submit once.
 for(auto serial:{1ull,2ull,3ull}){
  auto p=thief::xrFrameSubmissionPlan(true,true,fresh.fresh(serial),1,3);
  require(p.endFrame&&p.layerCount==3,"fresh visible frame retains base and overlays");
  fresh.accept(serial,true,true);
  p=thief::xrFrameSubmissionPlan(true,true,fresh.fresh(serial),1,3);
  require(!p.endFrame&&!p.layerCount,"no repeated image or black filler after submission");
 }
 require(!thief::xrFrameSubmissionPlan(true,true,true,0,1).endFrame,"overlay alone must not replace missing game image");
 for(bool visible:{false,true})for(bool newImage:{false,true}){
  auto p=thief::xrFrameSubmissionPlan(visible,false,newImage,1,3);
  require(p.endFrame&&!p.layerCount,"shouldRender=false completes with zero layers even if stale imagery exists");
 }
 auto p=thief::xrFrameSubmissionPlan(false,true,true,1,3);
 require(p.endFrame&&!p.layerCount,"lost visibility returns to empty synchronization, not stale display");
 fresh.accept(4,p.layerCount!=0,p.endFrame);
 require(fresh.fresh(4),"hidden frame must not consume pending real/FG serial");
 p=thief::xrFrameSubmissionPlan(true,true,fresh.fresh(4),1,3);
 require(p.endFrame&&p.layerCount==3,"fresh rendering resumes after visibility returns");
 puts("XR frame checks passed: reproduced old OFXR Begin failure; 9,600 balanced external frames, startup/gaps/retained imagery, cinema/projection and four runtime policies; 40,000 native paced frames, real/FG ordering and visibility recovery. No live OFXR/GPU/headset test.");return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAILED: %s\n",e.what());return 1;}}
