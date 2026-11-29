#pragma once
#include "gameplay_observer.hpp"
namespace thief {
// Keep an established owned-head policy through a missed tracking/camera
// sample; explicit third-person, pause/cinema or disarm still clears it.
void updateAlphaSelfVisibility(const NativePlayerSample&,bool enabled,bool preserveOnMiss=false);
void installAlphaSelfVisibility();
// Native jobs may migrate threads; the pass token is process-wide. Ending an
// overlapping/nested scope only invalidates its own token, never a newer one.
class AlphaSelfVisibilityPass {
 uint64_t token{};
public:
 AlphaSelfVisibilityPass();
 ~AlphaSelfVisibilityPass();
 void next();
 AlphaSelfVisibilityPass(const AlphaSelfVisibilityPass&)=delete;
 AlphaSelfVisibilityPass& operator=(const AlphaSelfVisibilityPass&)=delete;
};
}
