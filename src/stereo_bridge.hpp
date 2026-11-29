#pragma once
#include "scene_state.hpp"
#include "cinema_continuity.hpp"
#include "laser_sight.hpp"
#include "manual_reload_visual.hpp"
#include <openxr/openxr.h>
#include <wrl/client.h>
#include <array>
#include <memory>

namespace thief {
struct FrameGenerationInput;
// One located rig is latched for BOTH native renders; never locate each eye separately.
struct StereoRig {
 std::array<XrView,2> views{};
 XrPosef head{};
 XrTime displayTime{};
 uint64_t serial{}, epoch{}, locatedAt{};
 uintptr_t cameraOwner{};
 uintptr_t cinemaController{};
 uint32_t generation{};
 bool valid{};
 bool cinema{};
 unsigned presentation{}; // 1 gameplay, 2 film, 3 main menu, 4 puzzle
 float cinemaAspect{16.f/9.f};
 float cinemaScreenWidth{3.2f}; // actual XR quad, including room initialization fallback
};
inline unsigned stereoPresentation(const SceneSample& s){
 if(!stereoScene(s))return 0;
 return !stereoCinemaScene(s)?1:s.mainMenu?3:s.puzzle?4:2;
}
inline StereoRouteIdentity stereoRoute(const SceneSample& s){return {s.manager,s.generation,stereoPresentation(s)};}
inline StereoRouteIdentity stereoRoute(const StereoRig& r){return {r.cameraOwner,r.generation,r.presentation};}
inline bool stereoRigMatches(const StereoRig& r,const SceneSample& s){return r.valid&&r.presentation&&stereoRoute(r)==stereoRoute(s);}
inline bool sameDeathCameraAfterWait(const SceneSample& before,const SceneSample& now,const StereoRig& rig){
 return stereoRigMatches(rig,now)&&now.kind==before.kind&&!now.loading&&
  now.controller==before.controller&&now.controllerHandle==before.controllerHandle&&
  now.controllerGeneration==before.controllerGeneration&&!strcmp(now.name,before.name);
}
void updateStereoRig(const XrView* views, const XrPosef& head, XrTime time, bool valid,float cinemaScreenWidth);
StereoRig stereoRig();
// The adapter supplies dedicated immutable color copies, in COMMON state. It must
// not reuse their storage while the pair is held by this bridge or the presenter.
// Ownership is accepted only once readyValue has completed on the source fence.
// A pooled texture's lease travels with every capture/pair consumer. Consumers
// retain it until their GPU fence retires, not merely until commands are queued.
struct StereoColorStorage { Microsoft::WRL::ComPtr<ID3D12Resource> color; };
struct StereoEye {
 Microsoft::WRL::ComPtr<ID3D12Resource> color;
 std::shared_ptr<StereoColorStorage> storage;
 Microsoft::WRL::ComPtr<ID3D12Fence> fence;
 uint64_t readyValue{}, renderFrame{}, historyIdentity{};
 DXGI_COLOR_SPACE_TYPE colorSpace{DXGI_COLOR_SPACE_CUSTOM};
 StereoRig rig;
 LaserSightRay laser,worldLaser,shotVisual;
 NpcLasers npcLasers;
 uint64_t weaponRecenter{};
 ManualReloadVisual ammo;
 XrPosef depthPose{}; // original input eye, preserved during FrameGen interpolation
 // FOV represented by the texture, not necessarily the runtime recommendation.
 XrFovf renderedFov{};
 unsigned eye{};
 bool nativeViewApplied{}, frozenStateVerified{};
 // Explicit prototype policy: native TAA reset for each eye, no persistent
 // accumulation. Never masquerade as independent temporal history identities.
 bool historyReset{}, linearHdr{},tonemappedLinear{};
 // Source is the current eye's read-only input to TAA, not its accumulated output.
 bool beforeTemporal{};
 // Resolved DLSS image; native input extent is distinct from output/XR size.
 bool dlss{};uint32_t inputWidth{},inputHeight{};
 std::shared_ptr<FrameGenerationInput> frameGeneration;
};
struct StereoPair { std::array<StereoEye,2> eyes; uint64_t serial{}, createdAt{}; bool generated{};uint64_t sourceSerial{}; };
bool publishStereoEye(StereoEye eye);
std::shared_ptr<const StereoPair> completedStereoPair();
uint64_t stereoPairsProduced();
void clearStereoBridge();
}
