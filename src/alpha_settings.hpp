#pragma once
#include <windows.h>
#include <cmath>
#include <algorithm>
#include <cstdlib>
#include "body_visibility_policy.hpp"
#include "game_mode.hpp"
#include "game_binary.hpp"
#include "gameplay_context.hpp"
namespace thief {
inline bool cinemaGame(){static const bool value=[] {char name[32]{};GetEnvironmentVariableA("THIEF_GAME_MODE",name,sizeof(name));return gameModeFromName(name)==GameMode::CinemaGame;}();return value;}
inline bool alphaEnabled(){static const bool v=[] {char b[8]{};GetEnvironmentVariableA("THIEF_ALPHA",b,8);return b[0]=='1';}();return v;}
inline bool alphaFlag(const char* key,bool fallback){char b[8]{};if(!GetEnvironmentVariableA(key,b,8))return fallback;return b[0]=='1';}
inline bool alphaFlatTestEnabled(){static const bool v=alphaEnabled()&&alphaFlag("THIEF_ALPHA_FLAT_TEST",false);return v;}
inline float alphaNumber(const char* key,float fallback,float low,float high){char b[64]{};if(!GetEnvironmentVariableA(key,b,64))return fallback;char* end{};float v=strtof(b,&end);return end!=b&&!*end&&std::isfinite(v)?std::clamp(v,low,high):fallback;}
inline constexpr float recenterLiftMetres=.05f;
inline constexpr float neckClearanceMetres=.08f+recenterLiftMetres;
struct AlphaSettings {
 BodyVisibility bodyVisibility{BodyVisibility::FullBody};
 bool firstPerson{true},roomscale{true},blockMouse{true},controllers{true},independentAim{true},physicalMelee{},snapTurn{true},directWalking{true},menuPointer{true},armIK{true},stableUpperBody{true};
 enum class LeftLayout { Off, Full, Sticks, StandardSticks };
 LeftLayout leftLayout{LeftLayout::Off};
 bool offhandMovement{},gestureTraversal{};
 bool virtualGunstock{};
 bool manualReload{};
 bool fastWeaponSwitch{true};
 bool originalGunAccuracy{};
 bool forcedCover{};
 bool crouchToggle{};
 bool forcedCoverCamera{true};
 bool stereoscopicCinema{true};
 bool cinemaRoom{};
 float eyeHeight{1.65f},eyeForward{.12f},avatarEyeHeight{1.65f},avatarEyeForward{.12f},nearMetres{.05f},scale{1},snapAngle{30},smoothSpeed{90},screenDistance{2.5f},screenWidth{3.2f},handPitchDegrees{25},directWalkSpeed{4};
};
inline AlphaSettings::LeftLayout leftLayoutForGame(GameBinary game,bool fullVR,std::string_view layout){
 if(fullVR&&(game==GameBinary::ThiefsEnd||game==GameBinary::LostLegacy)){
  if(layout=="full")return AlphaSettings::LeftLayout::Full;
  if(layout=="sticks")return AlphaSettings::LeftLayout::Sticks;
  if(layout=="standard-sticks")return AlphaSettings::LeftLayout::StandardSticks;
 }
 return AlphaSettings::LeftLayout::Off;
}
inline const AlphaSettings& alphaSettings(){static const AlphaSettings s=[] {
 char bodyMode[32]{};GetEnvironmentVariableA("THIEF_BODY_VISIBILITY",bodyMode,sizeof(bodyMode));
 AlphaSettings s;s.firstPerson=alphaFlag("THIEF_FIRST_PERSON",true);s.roomscale=alphaFlag("THIEF_ROOMSCALE",true);s.directWalking=alphaFlag("THIEF_DIRECT_WALKING",true);
 s.bodyVisibility=bodyVisibilityMode(bodyMode);
 s.blockMouse=alphaFlag("THIEF_BLOCK_MOUSE",true);s.controllers=alphaFlag("THIEF_CONTROLLER_TRACKING",true);
 s.menuPointer=alphaFlag("THIEF_MENU_POINTER",true);
 s.armIK=alphaFlag("THIEF_ARM_IK",true);
 s.stableUpperBody=alphaFlag("THIEF_STABLE_UPPER_BODY",true);
 s.directWalkSpeed=alphaNumber("THIEF_DIRECT_WALK_SPEED",4,.5f,6);
 s.gestureTraversal=s.firstPerson&&s.controllers&&!cinemaGame()&&!alphaFlatTestEnabled()&&alphaFlag("THIEF_EXPERIMENTAL_HAND_CLIMB",false);
 s.offhandMovement=alphaFlag("THIEF_OFFHAND_MOVEMENT",false);
 s.virtualGunstock=alphaFlag("THIEF_VIRTUAL_GUNSTOCK",false);
 char layout[24]{};GetEnvironmentVariableA("THIEF_LEFT_HAND_MODE",layout,sizeof(layout));
 s.leftLayout=leftLayoutForGame(gameBinary(),!cinemaGame()&&s.firstPerson&&s.controllers&&!alphaFlatTestEnabled(),layout);
 s.manualReload=alphaFlag("THIEF_MANUAL_RELOAD",false);
 s.fastWeaponSwitch=alphaFlag("THIEF_FAST_WEAPON_SWITCH",true);
 s.originalGunAccuracy=alphaFlag("THIEF_ORIGINAL_GUN_ACCURACY",false);
 s.forcedCover=alphaFlag("THIEF_FORCED_COVER",false);
 s.crouchToggle=alphaFlag("THIEF_CROUCH_TOGGLE",false);
 s.forcedCoverCamera=alphaFlag("THIEF_FORCED_COVER_CAMERA",true);
 s.stereoscopicCinema=alphaFlag("THIEF_STEREOSCOPIC_CINEMA",true);
 s.cinemaRoom=cinemaGame()&&alphaFlag("THIEF_3D_ROOM",true);
 s.handPitchDegrees=alphaNumber("THIEF_HAND_PITCH_DOWN",25,-45,60);
 s.independentAim=alphaFlag("THIEF_CONTROLLER_AIM",true);s.physicalMelee=alphaFlag("THIEF_PHYSICAL_MELEE",true);s.snapTurn=alphaFlag("THIEF_SNAP_TURN",true);
 s.eyeHeight=alphaNumber("THIEF_EYE_HEIGHT_METRES",1.65f,.8f,2.2f);s.eyeForward=alphaNumber("THIEF_EYE_FORWARD",.12f,0,.35f);
 s.scale=alphaNumber("THIEF_WORLD_SCALE",1,.25f,2);
 s.nearMetres=alphaNumber("THIEF_VR_NEAR_METRES",.05f,.02f,.15f);
 // Native avatar dimensions do not change when the XR metre conversion is
 // calibrated. Preserve older profiles' former camera anchor on migration.
 s.avatarEyeHeight=alphaNumber("THIEF_AVATAR_EYE_HEIGHT",s.eyeHeight*s.scale,.4f,4.4f);
 s.avatarEyeForward=alphaNumber("THIEF_AVATAR_EYE_FORWARD",s.eyeForward*s.scale,0,.7f);
 s.snapAngle=alphaNumber("THIEF_SNAP_ANGLE",30,15,90);s.smoothSpeed=alphaNumber("THIEF_SMOOTH_SPEED",90,15,240);
 s.screenDistance=alphaNumber("THIEF_SCREEN_DISTANCE",2.5f,1,6);s.screenWidth=alphaNumber("THIEF_SCREEN_WIDTH",3.2f,1,6);
 // Session policy, never persisted over the user's Full VR preferences.
 if(cinemaGame()){
  s.firstPerson=s.roomscale=s.blockMouse=s.controllers=s.independentAim=false;
  s.physicalMelee=s.snapTurn=s.directWalking=s.menuPointer=s.armIK=s.stableUpperBody=false;
  s.virtualGunstock=s.manualReload=s.fastWeaponSwitch=s.forcedCoverCamera=false;
  s.originalGunAccuracy=s.forcedCover=s.stereoscopicCinema=true;
  s.bodyVisibility=BodyVisibility::FullBody;s.scale=1;
 }
 return s;}();return s;}
inline unsigned weaponHand(){return alphaSettings().leftLayout==AlphaSettings::LeftLayout::Off?1u:0u;}
inline unsigned weaponHand(BodyContext body){return body==BodyContext::Vehicle||body==BodyContext::MountedWeapon?1u:weaponHand();}
inline unsigned supportHand(){return 1u-weaponHand();}
}
