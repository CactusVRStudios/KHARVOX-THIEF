#pragma once
#include "stereo_timing.hpp"
#include <atomic>

namespace thief {
// Sparse wall-clock events, not averages. No GPU readbacks, worker thread or
// native thread suspension. A native render may resume on a different worker;
// lane ownership follows the invocation, never thread_local state.
enum class StallLane : unsigned {Render,Present,XR,FrameGen,Camera,Count};
struct StallState {
 std::atomic<const char*> phase{"idle"};
 std::atomic<int64_t> since{},ended{};
 std::atomic<bool> previousActive{};
 std::atomic<unsigned> reports{};
};
inline StallState stallLanes[unsigned(StallLane::Count)];
inline constexpr const char* stallNames[]{"render","present","xr","framegen","camera"};
inline void reportStall(StallLane lane,const char* phase,int64_t start,int64_t end){
 const double ms=performanceMs(end-start);if(ms<150)return;
 auto& s=stallLanes[unsigned(lane)];if(s.reports.fetch_add(1)>=128)return;
 const char* phases[5];double ages[5];
 for(unsigned i=0;i<5;++i){auto at=stallLanes[i].since.load();phases[i]=stallLanes[i].phase.load();ages[i]=at?performanceMs(end-at):0;}
 logf("STALL lane=%s stage=%s wallMs=%.3f thread=%lu render=%s/%.1f present=%s/%.1f xr=%s/%.1f fg=%s/%.1f camera=%s/%.1f; wall times, concurrent lanes approximate",
  stallNames[unsigned(lane)],phase,ms,GetCurrentThreadId(),phases[0],ages[0],phases[1],ages[1],phases[2],ages[2],phases[3],ages[3],phases[4],ages[4]);
}
class StallScope {
 StallLane lane;const char* label;int64_t stamp;bool active;
public:
 StallScope(StallLane lane,const char* phase,bool active=true,bool gap=false):lane(lane),label(phase),stamp(performanceTick()),active(active){
  auto& s=stallLanes[unsigned(lane)];
  if(gap){const auto previous=s.ended.load();if(active&&s.previousActive.load()&&previous)reportStall(lane,"outside-hook",previous,stamp);s.previousActive=active;}
  if(active){s.phase=label;s.since=stamp;}
 }
 void phase(const char* next){if(!active)return;auto now=performanceTick();reportStall(lane,label,stamp,now);stamp=performanceTick();label=next;auto& s=stallLanes[unsigned(lane)];s.phase=label;s.since=stamp;}
 ~StallScope(){auto now=performanceTick();if(active)reportStall(lane,label,stamp,now);auto& s=stallLanes[unsigned(lane)];s.ended=now;if(active){s.since=0;s.phase="idle";}}
};
}
