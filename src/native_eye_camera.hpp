#pragma once
#include "stereo_bridge.hpp"
#include "common/pose.hpp"
#include <array>
namespace thief {
struct alignas(64) NativeCameraBlock { std::array<unsigned char,0x400> bytes{}; };
// Circle film optics: authored horizontal lens, native film aspect and fixed
// camera-local IPD. Only the spectator's view of the screen is head tracked.
bool configureNativeCinemaRig(const NativeCameraBlock&,StereoRig&);
// Builds private views only; applying them, culling and GPU history isolation
// remain responsibilities of the native render adapter.
bool buildNativeEyeCameras(const NativeCameraBlock& source,const StereoRig& rig,
 const XrPosef& reference,float unitsPerMetre,std::array<NativeCameraBlock,2>& out,bool dlssJitter=false);
void observeNativeEyeCameras(uintptr_t frameParams);
bool widenNativeVisibilityCamera(NativeCameraBlock& camera,const StereoRig& rig);
// Actual raster FOV, decoded from the captured native projection. It can exceed
// xrLocateViews' recommended FOV when rendering centered overscan for effects.
bool nativeEyeFov(const std::array<unsigned char,0x400>& camera,XrFovf& out);
// Rebase a CPU HUD projection on the center view; no shared camera writes.
bool buildNativeInteractionCamera(NativeCameraBlock&,const circlevr::Pose&);
// Resolved-image effects use this eye's unjittered projection and depth.
bool removeNativeCameraJitter(NativeCameraBlock&);
// Pair relative matrices with the origin used by their geometry producer.
// Native meshes use the actual eye; once-prepared particles use the center.
bool rebaseNativeCameraOrigin(NativeCameraBlock&,const float* origin);
}
