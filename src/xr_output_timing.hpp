#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace thief {
// CPU submission intervals, not compositor scanout. XR thread only. Retain
// the previous output across reporting windows, but never across scene routes.
struct XrOutputTiming {
 struct Span {unsigned count{};double sum{},minimum{},maximum{};
  void add(double dt){if(!count)minimum=maximum=dt;else {minimum=std::min(minimum,dt);maximum=std::max(maximum,dt);}++count;sum+=dt;}
  double mean()const{return count?sum/count:0;}
 } real,generated;
 std::array<double,2048> intervals{};unsigned samples{},overflow{};
 double previous{};uint64_t epoch{};unsigned route{};bool have{};
 void add(double now,uint64_t nextEpoch,unsigned nextRoute,bool synthetic){
  if(have&&nextEpoch==epoch&&nextRoute==route&&std::isfinite(now)&&now>=previous){
   const double dt=now-previous;(synthetic?generated:real).add(dt);
   if(samples<intervals.size())intervals[samples++]=dt;else ++overflow;
  }
  have=std::isfinite(now);previous=now;epoch=nextEpoch;route=nextRoute;
 }
 void breakContinuity(){have=false;}
 // Called once per reporting window, never once per frame.
 std::array<double,3> percentiles(){
  if(!samples)return {};std::sort(intervals.begin(),intervals.begin()+samples);
  auto at=[&](double p){return intervals[std::min(samples-1,unsigned(std::ceil(samples*p))-1)];};
  return {at(.5),at(.95),at(.99)};
 }
 void clearWindow(){real={};generated={};samples=overflow=0;}
};
}
