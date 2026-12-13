#pragma once
#include <string_view>

namespace thief {
// Body state and camera presentation are independent. Cover+Zoom and
// Melee+Strafe both occur in the recorded flat gameplay. This classification
// selects specialized adapters. Missing adapters must not force gameplay out
// of first person: valid concrete Player states use a generic view policy.
enum class BodyContext { Unknown, OnFoot, GunMove, Cover, Climbing, Melee,
                         Vehicle, MountedWeapon, ScriptedAction, Dead, Evade, Rope, Swimming, Sliding, GenericGameplay, PushPull };
constexpr bool nativePlayerState(std::string_view state){
 if(state.size()<=13||!(state.starts_with(".?AV")||state.starts_with(".?AU"))||!state.ends_with("@Player@@"))return false;
 const auto name=state.substr(4,state.size()-13);
 for(char c:name)if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'))return false;
 return true;
}
constexpr bool nonGameplayPlayerState(std::string_view state){
 // FrontEnd is the title/menu state; Entry and Active are initialization/base
 // states, not evidence of a concrete playable action. Empty/invalid RTTI is
 // handled separately, never inferred from an allocated player component.
 return state==".?AVFrontEnd@Player@@"||state==".?AVEntry@Player@@"||state==".?AVActive@Player@@";
}
constexpr BodyContext classifyNativeBody(std::string_view state) {
 // FallingGrab is the observed airborne catch between Jump/Fall and Edge,
 // still under CameraControlStrafe. It is gameplay, never a cinematic cut.
 if(state==".?AVMove@Player@@" || state==".?AVJump@Player@@" || state==".?AVFall@Player@@" || state==".?AVFallingGrab@Player@@") return BodyContext::OnFoot;
 if(state==".?AVGunMove@Player@@") return BodyContext::GunMove;
 if(state==".?AVSwim@Player@@") return BodyContext::Swimming;
 if(state==".?AVPushPull@Player@@") return BodyContext::PushPull;
 if(state==".?AVEvade@Player@@") return BodyContext::Evade;
 // Observed live with CameraControlStrafe, including young Nathan. The native
 // slide owns physics and actor heading, but is still interactive gameplay.
 if(state==".?AVSlide@Player@@") return BodyContext::Sliding;
 if(state==".?AVCover@Player@@") return BodyContext::Cover;
 if(state==".?AVEdge@Player@@" || state==".?AVLedgeDrop@Player@@" || state==".?AVEdgeClimbUp@Player@@") return BodyContext::Climbing;
 // Exact active Player RTTI, never merely allocated rope components. WallRope
 // + CameraControlSpline was observed live; Grapple is the attachment action.
 if(state==".?AVGrapple@Player@@" || state==".?AVGunMoveGrapple@Player@@" || state==".?AVFreeRope@Player@@" ||
    state==".?AVWallRope@Player@@" || state==".?AVOverHeadSwing@Player@@" || state==".?AVDragRope@Player@@")return BodyContext::Rope;
 if(state==".?AVMelee@Player@@") return BodyContext::Melee;
 if(state==".?AVScript@Player@@") return BodyContext::ScriptedAction;
 if(state==".?AVDeath@Player@@") return BodyContext::Dead;
 // BoatDriving + CameraControlVehicle observed2026-11-06. Other vehicle
 // profiles remain unvalidated. Allocated controllers never imply activity.
 if(state==".?AVDrive@Player@@" || state==".?AVBoatDriving@Player@@" || state==".?AVBoatStanding@Player@@" || state==".?AVRideHorse@Player@@")return BodyContext::Vehicle;
 if(state==".?AVTurretControl@Player@@")return BodyContext::MountedWeapon;
 if(nativePlayerState(state)&&!nonGameplayPlayerState(state))return BodyContext::GenericGameplay;
 return BodyContext::Unknown;
}
constexpr const char* bodyContextName(BodyContext body) {
 switch(body) {
 case BodyContext::OnFoot:return "on-foot";
 case BodyContext::GunMove:return "gun-move";
 case BodyContext::Evade:return "evade";
 case BodyContext::Cover:return "cover";
 case BodyContext::Climbing:return "climbing";
 case BodyContext::Rope:return "rope";
 case BodyContext::Swimming:return "swimming";
 case BodyContext::Sliding:return "sliding";
 case BodyContext::PushPull:return "push-pull";
 case BodyContext::Melee:return "melee";
 case BodyContext::Vehicle:return "vehicle";
 case BodyContext::MountedWeapon:return "mounted-weapon";
 case BodyContext::ScriptedAction:return "scripted-action";
 case BodyContext::Dead:return "dead";
 case BodyContext::GenericGameplay:return "generic-gameplay";
 default:return "unknown";
 }
}
constexpr bool firstPersonBody(BodyContext b){return b!=BodyContext::Unknown;}
// StrafeMelee is the freely moving boxing stance observed between native
// Melee actions. It needs ground input/roomscale, not the generic animated
// head camera. Keep classification separate: Melee itself owns paired motion.
constexpr bool freeGroundPlayerState(std::string_view state){
 return state==".?AVMove@Player@@"||state==".?AVGunMove@Player@@"||state==".?AVStrafeMelee@Player@@";
}
constexpr bool heavyWeaponState(std::string_view state){
 return state==".?AVMoveHeavyWeapon@Player@@"||state==".?AVGunMoveHeavyWeapon@Player@@";
}
constexpr bool armedLedgeState(std::string_view state){
 return state==".?AVEdgeAimNew@Player@@"||state==".?AVPeekOver@Player@@";
}
constexpr bool ledgeWeaponContext(std::string_view state){
 return state==".?AVEdge@Player@@"||armedLedgeState(state);
}
constexpr bool combatInputState(BodyContext body,std::string_view state){
 return armedLedgeState(state)||heavyWeaponState(state)||body==BodyContext::OnFoot||body==BodyContext::GunMove||body==BodyContext::Cover||
  body==BodyContext::Evade||body==BodyContext::Melee||state==".?AVCrouch@Player@@"||state==".?AVStrafeMelee@Player@@";
}
// Crouch has its own native state (classified GenericGameplay). Weapon
// poses, muzzle rays and aim assistance must use the same admission rule,
// rather than dropping the firearm while free arm IK continues to run.
constexpr bool controllerWeaponState(BodyContext body,std::string_view state){
 return armedLedgeState(state)||heavyWeaponState(state)||body==BodyContext::OnFoot||body==BodyContext::GunMove||body==BodyContext::Cover||state==".?AVCrouch@Player@@";
}
// Visual controller ownership is independent of the locomotion adapter.
// Contact traversal owns the hands on the ledge/rope. Free controller IK
// must not overwrite those contacts; first-person camera ownership is separate.
constexpr bool trackedFirstPersonArms(BodyContext b){return firstPersonBody(b)&&b!=BodyContext::Dead&&b!=BodyContext::Climbing&&b!=BodyContext::Rope&&b!=BodyContext::PushPull&&b!=BodyContext::MountedWeapon;}
constexpr bool genericTraversalState(std::string_view state){
 // View-only presets from the native state inventory. These do not activate
 // walking, rope-input or contact-IK hooks for unvalidated action variants.
 return state==".?AVZipline@Player@@"||state==".?AVWallShimmy@Player@@"||state==".?AVChimneySlide@Player@@"||
  state==".?AVStiffVine@Player@@"||state==".?AVDragEdge@Player@@"||state==".?AVPerch@Player@@"||state==".?AVEdgeAimNew@Player@@";
}
constexpr bool trackedFirstPersonArms(BodyContext b,std::string_view state){
 return trackedFirstPersonArms(b)&&state!=".?AVDrive@Player@@"&&state!=".?AVFallingGrab@Player@@"&&!genericTraversalState(state);
}
constexpr bool cinematicCamera(std::string_view name){
 return name.find("Cinema")!=std::string_view::npos||name.find("Animated")!=std::string_view::npos;
}
constexpr bool animatedGameplayCamera(std::string_view name,std::string_view state){
 // Boat chase inserts a brief authored look while the live actor stays in
 // BoatDriving (observed250/251s transition traces,2026-11-06). Keep the
 // driver rig and stereo. Actual Script cinematics and title backdrops do
 // not qualify merely because a player or vehicle component is allocated.
 return name=="CameraControlAnimated"&&state==".?AVBoatDriving@Player@@";
}
constexpr bool swimGameplayCamera(std::string_view name){
 // The engine abbreviates names longer than 31 characters in the entity.
 return name=="CameraControlStrafeSurfaceSwim"||name=="CameraControlStrafeSwimUnderwater"||
  name=="CameraControlS...SwimUnderwater"||name=="CameraControlStrafeSwimBase";
}
constexpr bool fixedJumpGameplayCamera(std::string_view name,std::string_view state){
 // Repeated live Edge -> Jump/Edge -> Jump/Fixed -> Edge transitions.
 // Fixed alone also occurs in menus/authored views; admit only the observed
 // active Player::Jump, under the scene observer's valid-owner/root checks.
 return name=="CameraControlFixed"&&state==".?AVJump@Player@@";
}
constexpr bool interactiveGameplayCamera(std::string_view name){
 // Spline persists through observed Move -> Fall -> WallRope -> FreeRope ->
 // Edge -> Jump, not just while a rope state itself is active.
 return name=="CameraControlStrafe"||name=="CameraControlZoom"||name=="CameraControlCover"||
  name=="CameraControlEdge"||name=="CameraControlStrafeMelee"||name=="CameraControlSpline"||name=="CameraControlFreeRope";
}
}
