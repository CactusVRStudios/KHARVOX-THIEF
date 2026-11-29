#pragma once
#include "performance/performance_stats.hpp"

namespace thief {
struct OverlayMeasurement {
 unsigned presentation{};
 circle::motor::PerformanceStats stats;

 // The scene selects the measurement window. A missed or rejected XR frame
 // advances the clock without supplying a stereo image.
 void sample(double now,unsigned scenePresentation,uint64_t produced,uint64_t submittedPair,bool generated){
  if(presentation!=scenePresentation){
   presentation=scenePresentation;
   stats.reset(now,produced);
  }
  if(presentation)stats.sample(now,produced,submittedPair!=0,true,submittedPair,generated);
 }
};
}
