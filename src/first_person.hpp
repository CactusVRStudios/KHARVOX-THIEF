#pragma once
#include "common/pose.hpp"
#include "gameplay_observer.hpp"
#include "controller_tracking.hpp"
#include "scene_state.hpp"
#include <Xinput.h>
#include <optional>
namespace thief {
enum class NativeHandMode;
// Camera/input adapter; native movement owns collision and translation.
bool applyFirstPersonCamera(const NativePlayerSample&,const SceneSample&,
 const circlevr::Pose& head,bool trackingValid,float (&nativePose)[8],std::optional<circlevr::Vec3>* groundTrackingOrigin=nullptr);
void recenterFirstPerson();
uint64_t firstPersonRecenterSerial();
void suspendFirstPerson();
bool firstPersonActive();
// Current validated native reach/steal ownership, latched once per stereo pair.
bool firstPersonNativeHandFocus();
// Active actor/traversal context, independent of render-pose freshness.
// Physical drop is in metres; NaN means no current height sample. A valid
// digital crouch button can still be held when that measurement is absent.
bool firstPersonCrouchContext(const NativePlayerSample&,float& drop);
bool firstPersonSelfView(const NativePlayerSample&);
void toggleBoatView();
// Center view used by gameplay queries; never an individual render eye.
bool firstPersonView(const NativePlayerSample&,circlevr::Pose&,bool movementBasis=false);
void setFirstPersonClimbInputReady(bool ready);
// Owned Edge/OverHeadSwing input: VR lateral/forward traversal in the center
// view frame; only the Flat comparison retains A/D as pole-look yaw.
bool firstPersonClimbInput(const NativePlayerSample&,float x,float y,circlevr::Vec3& direction,float& magnitude);
bool firstPersonClimbLateralSelection(const NativePlayerSample&,circlevr::Vec3 nativeInput,float magnitude,circlevr::Vec3& direction);
// Current held VR swing modifier, shared by native rope action and direction.
bool firstPersonRopeSwingActive(const NativePlayerSample&);
bool firstPersonRopePullActive(const NativePlayerSample&);
// Free-hanging rope: one level VR basis for the motor and its native facing.
void setFirstPersonRopeFacingReady(bool ready);
bool firstPersonRopeOrientation(const NativePlayerSample&,circlevr::Quat&);
// Deliberate forward + cover button at an offered corner uses the authored
// model direction. The native selector still owns clearance and transitions.
void firstPersonCoverCornerControls(const NativePlayerSample&,const hands::Snapshot&,XINPUT_GAMEPAD&,bool enabled);
bool firstPersonCoverCornerInput(const NativePlayerSample&,circlevr::Vec3& direction);
// Brief native jump-button request for look-up + forward at an owned attachment.
bool firstPersonPullUpButton(const NativePlayerSample&);
bool firstPersonWalkOwner(uintptr_t handle,uint32_t generation);
void setFirstPersonNativeWalkReady(bool ready);
bool firstPersonGroundOrientation(uintptr_t handle,uint32_t generation,circlevr::Quat& orientation);
// Shared grounded input basis for free walking and aimed walking. Body/view
// heading remains separate so offhand movement does not turn the user's head.
bool firstPersonMovementOrientation(uintptr_t handle,uint32_t generation,circlevr::Quat& orientation);
// Jump/Fall use the same single native world-vector conversion as walking.
// Also covers the first landing input before Camera::Commit sees Move.
// This grants input orientation only, never ground speed/body/roomscale control.
bool firstPersonFlightInputOrientation(const NativePlayerSample&,circlevr::Quat& orientation);
bool firstPersonStandingWalkOrientation(const NativePlayerSample&,circlevr::Quat& orientation);
// Once at the native post-poll input boundary, before world-vector conversion.
// Axes are already deadzone-processed (forward=-Y); collision acknowledges follow.
bool firstPersonRoomscaleInput(const NativePlayerSample&,float (&axes)[2],float dt);
// Current post-poll command is physical following (including zero after stop),
// not manual stick motion. Manual free-ground/stealth uses configured walk speed.
bool firstPersonRoomscaleMotorActive(const NativePlayerSample&);
bool firstPersonStandingUpperOrientation(const NativePlayerSample&,circlevr::Quat& orientation);
// Stable native posture frame before physical head lean. A nonzero epoch
// captures the actual native posture, not the standing reference skeleton.
bool firstPersonUpperFrame(const NativePlayerSample&,circlevr::Pose&,bool& headAnchored,uint64_t& postureEpoch,
 circlevr::Vec3* visualFloorOffset=nullptr);
void firstPersonFlatMouseLook(LONG dx,LONG dy);
void firstPersonFlatStickLook(float x,float y);
bool firstPersonHand(unsigned hand,bool aim,circlevr::Pose& pose);
// Mounted gun: bounded right-stick yaw rate and right-controller pitch.
// View follows actual mount yaw only; native muzzle remains the light/fire origin.
bool firstPersonTurretPose(const NativePlayerSample&,NativeObjectIdentity turret,
 const circlevr::Pose& nativeMuzzle,circlevr::Pose& aim,float dt,float nativeYawRateRadians);
bool firstPersonTurretAxis(const NativePlayerSample&,NativeObjectIdentity turret,float& axis);
bool firstPersonArmTargets(const NativePlayerSample&,circlevr::Pose (&poses)[2],bool (&tracked)[2],circlevr::Pose* carriedHead=nullptr);
// Stage the validated upright crouch height in this animation's controller
// targets; publish it only after BOTH arm solves and the body commit succeed.
struct CrouchEyeAdjustment {bool valid{};float depth{},physicalY{},baseHeight{};circlevr::Vec3 delta{};};
// Once the crouch entry has settled, step-dependent leg reach must not change
// the eye/upper-body height. Ground motion and physical HMD height stay live.
float firstPersonCrouchViewDepth(const NativePlayerSample&,float solvedDepth);
CrouchEyeAdjustment firstPersonCrouchTargets(const NativePlayerSample&,float depth,circlevr::Pose (&poses)[2],circlevr::Pose& carriedHead);
void commitFirstPersonCrouchEye(const NativePlayerSample&,const CrouchEyeAdjustment&);
void firstPersonMovement(const hands::Snapshot&,XINPUT_GAMEPAD& pad,bool manualNative,const NativePlayerSample* currentPlayer=nullptr,
 std::optional<NativeHandMode> polledHandMode=std::nullopt);
void installAlphaInput();
// Simulation-thread delivery when native Crouch skips ordinary select input.
bool processControllerWeaponChoice(const NativePlayerSample&);
NativeObjectIdentity holsteringWeaponForPlayer(const NativePlayerSample&);
void resetManualClimb();
bool firstPersonManualClimb(const NativePlayerSample&,const hands::Snapshot&,const std::array<bool,2>&,XINPUT_GAMEPAD&);
}
