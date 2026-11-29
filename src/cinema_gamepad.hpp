#pragma once
#include <windows.h>
#include <Xinput.h>
#include <openxr/openxr.h>
#include <algorithm>
#include <cmath>
#include <cstring>
namespace thief {
inline constexpr char frameControllerExtension[]="XR_VALVE_frame_controller_interaction";
inline constexpr char frameControllerProfile[]="/interaction_profiles/valve/frame_controller_valve";
// Raw standard gamepad values only: no poses, gestures, remapping or deadzones.
inline SHORT cinemaStick(float value){return std::isfinite(value)?SHORT(std::lround(std::clamp(value,-1.f,1.f)*(value<0?32768.f:32767.f))):0;}
inline BYTE cinemaTrigger(float value){return std::isfinite(value)?BYTE(std::lround(std::clamp(value,0.f,1.f)*255.f)):0;}
struct CinemaPadState {
 XINPUT_STATE value{};uint64_t at{};bool connected{};
 void update(XINPUT_GAMEPAD pad,bool present,bool focused,uint64_t now){
  if(!present||!focused)pad={};
  if(connected!=present||memcmp(&value.Gamepad,&pad,sizeof(pad)))++value.dwPacketNumber;
  connected=present;value.Gamepad=pad;at=now;
 }
 bool read(XINPUT_STATE& out,uint64_t now){
  if(!connected)return false;
  if(now<at||now-at>250)update({},true,false,now); // Never hold stale sticks/buttons.
  out=value;return true;
 }
};
struct CinemaTracking;
void enableCinemaXbox();
void updateHostedCinemaPad(const CinemaTracking&,bool);
bool attachCinemaGamepad(PFN_xrGetInstanceProcAddr,XrInstance,XrSession);
void syncCinemaGamepad(bool focused);
void detachCinemaGamepad();
}
