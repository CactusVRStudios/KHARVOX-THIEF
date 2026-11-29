#pragma once
#include "manual_reload_visual.hpp"
#include "gameplay_observer.hpp"
#include "controller_tracking.hpp"
namespace thief {
void installManualReload();
void manualReloadRendererReady(bool);
void manualReloadNativeRendererReady(bool);
float manualReloadGripCurl(const NativePlayerSample&);
void manualReloadControls(const NativePlayerSample&,const hands::Snapshot&,bool valid,bool down,bool shoulder,uint64_t now);
bool manualReloadReserved(const NativePlayerSample&);
bool manualReloadBlocksSupport(const NativePlayerSample&);
bool manualReloadCarrying(const NativePlayerSample&);
bool manualReloadUsesShells(const NativePlayerSample&);
// Only the owned WeaponControl simulation update may call native reload.
bool processManualReload(const NativePlayerSample&);
void cancelManualReloadForWeaponSwitch(const NativePlayerSample&);
void manualReloadPose(const NativePlayerSample&,const circlevr::Pose& left,const circlevr::Pose& right,const circlevr::Pose& rightToWeapon,bool valid,float weaponContactDistance);
ManualReloadVisual manualReloadWorldVisual();
void updateSniperVisual(const NativePlayerSample&,const circlevr::Pose& weaponWorld,bool valid);
}
