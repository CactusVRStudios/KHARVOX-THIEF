#pragma once
#include "transport.hpp"
#include <array>
#include <algorithm>
#include <mutex>
namespace thief {
inline int64_t performanceTick(){LARGE_INTEGER v{};QueryPerformanceCounter(&v);return v.QuadPart;}
inline double performanceMs(int64_t ticks){static const double scale=[] {LARGE_INTEGER f{};QueryPerformanceFrequency(&f);return 1000.0/f.QuadPart;}();return ticks*scale;}
struct RenderPerformance {double interval{},wrapper{},record{},retire{},submission{},gpuWait{},gpuBatches{};uint64_t updated{},gpuUpdated{};};
struct SharedRenderPerformance {std::mutex mutex;RenderPerformance value;};
inline SharedRenderPerformance& renderPerformanceState(){static SharedRenderPerformance s;return s;}
inline RenderPerformance renderPerformance(){auto& s=renderPerformanceState();std::lock_guard lock(s.mutex);return s.value;}
// Wall-clock stages, not GPU timestamps. Sample complete stereo pairs only;
// transitions are excluded from the interval estimate. One line per5seconds.
struct StereoTiming {
 int64_t start{performanceTick()},last{start};std::array<double,7> stages{};bool valid{};
 void mark(unsigned stage){auto now=performanceTick();stages[stage]=performanceMs(now-last);last=now;}
 ~StereoTiming(){
  if(!valid)return;mark(6);
  // Never discard an isolated multi-second stall between aggregate windows.
  const double elapsed=performanceMs(last-start);
  if(elapsed>=150)logf("STEREO STALL total=%.3f prepare=%.3f draw0=%.3f retire0=%.3f bind1=%.3f draw1=%.3f retire1=%.3f tail=%.3f ms",elapsed,stages[0],stages[1],stages[2],stages[3],stages[4],stages[5],stages[6]);
  struct Stats {int64_t since{},previous{},logged{};unsigned n{},intervals{};double interval{},total{},peak{};std::array<double,7> sum{};};
  static Stats s;static std::mutex mutex;std::lock_guard lock(mutex);
  if(!s.since)s.since=start;
  double interval=performanceMs(start-s.previous);if(s.previous&&interval<200){s.interval+=interval;++s.intervals;}s.previous=start;
  ++s.n;double total=performanceMs(last-start);s.total+=total;s.peak=std::max(s.peak,total);
  for(unsigned i=0;i<7;++i)s.sum[i]+=stages[i];
  if(performanceMs(last-s.since)<1000)return;
  {auto& out=renderPerformanceState();std::lock_guard guard(out.mutex);auto& v=out.value;
   v.interval=s.intervals?s.interval/s.intervals:0;v.wrapper=s.total/s.n;v.record=(s.sum[1]+s.sum[4])/s.n;v.retire=(s.sum[2]+s.sum[5])/s.n;v.updated=GetTickCount64();}
  if(performanceMs(last-s.logged)>=5000){
   logf("stereo CPU wall timing pairs=%u intervalMs=%.3f wrapperMs=%.3f peakMs=%.3f prepare=%.3f draw0=%.3f retire0=%.3f bind1=%.3f draw1=%.3f retire1=%.3f tail=%.3f; retire includes native flush and GPU wait",s.n,s.intervals?s.interval/s.intervals:0,s.total/s.n,s.peak,s.sum[0]/s.n,s.sum[1]/s.n,s.sum[2]/s.n,s.sum[3]/s.n,s.sum[4]/s.n,s.sum[5]/s.n,s.sum[6]/s.n);s.logged=last;
  }
  auto previous=s.previous,logged=s.logged;s={};s.previous=previous;s.since=last;s.logged=logged;
 }
};
}
