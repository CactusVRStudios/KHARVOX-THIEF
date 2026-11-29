#pragma once
#include <cstdint>
#include <cmath>
#include <string_view>
#include <algorithm>

namespace thief {
// Times here are milliseconds in the SAME monotonic QPC domain. A missing
// OpenXR time-conversion extension gets a short conservative fallback, never
// a guessed subtraction of XrTime and Windows ticks.
inline double xrFreshWaitBudget(double now,double display,double period,double tail,bool converted){
 if(!std::isfinite(period)||period<=0)return 0;
 period=std::clamp(period,4.0,50.0);
 const double reserve=std::clamp(std::isfinite(tail)?tail+0.5:2.0,1.0,period*.75);
 if(!converted)return std::max(0.0,std::min(8.0,period*.5)-reserve);
 if(!std::isfinite(now)||!std::isfinite(display))return 0;
 return std::clamp(display-now-reserve,0.0,std::min(period,20.0));
}
constexpr bool xrRetainRealPair(bool external,bool requestedFrameGeneration,bool generated,
 bool validRoute,bool sameEpoch){
 return !external&&!requestedFrameGeneration&&!generated&&validRoute&&sameEpoch;
}
// Oculus already schedules successful frames in xrWaitFrame. Adding a full
// wall-clock period before entering that call can miss its next wakeup and
// encourage half-rate pacing. Retain the established VDXR/unknown-runtime
// guard, including fresh/discard alternation, and guard abandoned Meta frames.
constexpr bool xrRuntimePacesCompletedFrames(std::string_view runtime,bool externalFrameLoop=false) {
 return externalFrameLoop||runtime=="Oculus";
}
// The guard protects runtimes which return immediately after a discarded
// frame. Advance its intended phase, not the last (slightly late) timer wake:
// rebasing every wake silently caps 90Hz around87Hz on Windows. Correct only
// small lateness; long work/timer stalls rebase without catch-up bursts.
struct XrPhaseGuard {
 double deadline{},period{},lastPrevious{};bool active{},rebased{};
 double delay(double now,double previous,double nextPeriod,bool required){
  if(!required||!std::isfinite(now)||!std::isfinite(previous)||
     !std::isfinite(nextPeriod)||nextPeriod<=0||now<previous){*this={};return 0;}
  rebased=false;
  if(!active||period!=nextPeriod||previous<lastPrevious){deadline=previous;period=nextPeriod;active=true;}
  lastPrevious=previous;deadline+=period;
  // At most1ms/10% phase correction in one interval. An expired clock must
  // never produce a tight burst of Begin/End calls or advance poses unboundedly.
  if(deadline<previous+period-std::min(1.0,period*.1)){deadline=previous+period;rebased=true;}
  if(deadline<now){deadline=now;rebased=true;}
  return deadline-now;
 }
 double lateness(double actual)const{return active&&std::isfinite(actual)?std::max(0.0,actual-deadline):0;}
};
// predictedDisplayPeriod is the runtime's APPLICATION cadence, which can be
// throttled to a multiple of the panel refresh. Feeding that back into a 2x FG
// producer cap halves the already throttled rate again. Prefer the runtime's
// explicit display rate; otherwise keep the fastest observed period this session.
// The fallback is an estimate, not a hardware refresh query. Only an explicit
// refresh-rate notification (or new session) can reliably lower that estimate.
struct XrDisplayCadence {
 int64_t reportedPeriod{},fastestObserved{};
 bool displayRate(float hz){
  if(!std::isfinite(hz)||hz<10||hz>1000)return false;
  reportedPeriod=static_cast<int64_t>(std::llround(1e9/double(hz)));return true;
 }
 int64_t observe(int64_t predicted){
  if(predicted>=1000000&&predicted<=100000000&&(!fastestObserved||predicted<fastestObserved))fastestObserved=predicted;
  return reportedPeriod?reportedPeriod:fastestObserved?fastestObserved:predicted;
 }
};
struct XrFrameSubmissionPlan {
 bool endFrame{};
 uint32_t layerCount{};
};

// A running session must complete frames before it can become visible. In
// particular SteamVR remains READY if every initial BeginFrame is discarded.
// These empty synchronization frames are not repeated game images. Once visible,
// preserve the fresh-image-only path: missing producer frames must not clear the
// current display or consume a real/FrameGen pair. Focus controls input, not this
// rendering policy: VISIBLE sessions must render even without input focus.
// closeEveryFrame selects the external OFXR contract described below.
constexpr XrFrameSubmissionPlan xrFrameSubmissionPlan(bool visible,bool shouldRender,
 bool freshImage,uint32_t baseLayers,uint32_t totalLayers,bool closeEveryFrame=false,bool independentBaseFrame=false) {
 if(!visible||!shouldRender)return {true,0};
 if(baseLayers&&(freshImage||closeEveryFrame||independentBaseFrame))return {true,totalLayers};
 // OFXR interprets another Wait before End as a pipelined producer. After
 // two such waits it expects the old frame's End to start its presenter,
 // and rejects our next Begin. Finish every admitted frame on that route.
 // A retained, already released base image may remain visible, but overlay
 // layers alone must never replace a missing base image during startup.
 return {closeEveryFrame,0};
}
}
