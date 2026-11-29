#pragma once
#include <openxr/openxr.h>
#include <cstdint>
namespace circlevr { struct Pose; struct Quat; }
namespace thief { struct NativePlayerSample; struct SceneSample; }
void installCameraHook();
void updateCameraTracking(const XrPosef& pose,bool valid);
void disableCameraTracking();
bool lostLegacyFirstPersonActive();
bool lostLegacyGameplayInput(const thief::SceneSample&);
bool lostLegacyView(const thief::NativePlayerSample&,circlevr::Pose&);
bool lostLegacyHand(const thief::NativePlayerSample&,unsigned hand,bool aim,circlevr::Pose&);
void pollCameraToggle();
// Pose actually used by the game camera, latched to the prepared render frame.
void latchPreparedCameraTracking(uintptr_t params,uintptr_t camera);
bool preparedCameraTracking(uintptr_t params,uint64_t frame,uintptr_t camera,const XrVector3f& latestHead,XrPosef& pose);
