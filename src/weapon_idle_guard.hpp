#pragma once
#include "alpha_settings.hpp"
#include "first_person.hpp"
#include "combat_control.hpp"
#include "manual_reload.hpp"
#include "manual_cocking.hpp"
#include "native_hand_action.hpp"
#include <safetyhook.hpp>
#include <array>
#include <cmath>
#include <limits>
#include <mutex>

namespace thief {
// Only WeaponControl's idle-timeout check, never its general holster API.
struct WeaponIdleGuard {
 static void idle(safetyhook::Context& c){
  if(!alphaSettings().controllers||cinemaGame()||alphaFlatTestEnabled()||!firstPersonActive()||vrInputSuspended())return;
  const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return;
  const auto p=observeNativePlayer(scene.manager);
  if(!p.player||c.rcx!=p.player||c.rdi!=p.weapon||nativeHandAction(p))return;
  const auto input=hands::latest();const auto now=GetTickCount64();
  if(!input.focused||!input.tick||now<input.tick||now-input.tick>100)return;
  const auto& right=input.hands[1];
  static const float threshold=alphaNumber("THIEF_GRIP_THRESHOLD",.65f,.3f,.95f);
  static const float force=alphaNumber("THIEF_INDEX_GRIP_FORCE",.2f,.05f,.8f);
  const bool held=right.tracked&&(right.profile==hands::Profile::Index?
   right.squeezeForce>=force*.65f:right.squeeze>=threshold*.65f);
  if(!held&&!manualReloadReserved(p)&&!manualCockingReserved(p)&&!manualCockingNeedsChamber(p))return;
  if(!controllerWeaponStartup(p).equipped())return;
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  uintptr_t clock{};int64_t tick{},deadline{};float period{};
  if(!readField(p.player+0xe0,clock)||!readField(clock+0x10,tick)||
     !readField(p.weapon+gameRva(0x390,0x450),deadline)||!readField(base+gameRva(0x2a90f64,0x2be9ef4),period)||
     !std::isfinite(period)||period<1||period>1e15f||tick<0||
     tick>std::numeric_limits<int64_t>::max()-int64_t(period))return;
  // Refresh the native idle deadline with its own clock and timeout, so
  // finishing an insertion/rack does not immediately trigger an expired timer.
  const auto refreshed=std::max(deadline,tick+int64_t(period));
  memcpy(reinterpret_cast<void*>(p.weapon+gameRva(0x390,0x450)),&refreshed,sizeof(refreshed));
  // Original early-out before RBP is saved. No queued action or state mutation.
  c.rip=base+gameRva(0x1024752,0x10b0322);
 }
 static void install(){
  if(!alphaEnabled()||cinemaGame()||alphaFlatTestEnabled()||!alphaSettings().controllers)return;
  static std::once_flag once;std::call_once(once,[]{
   const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
   const auto expected=lostLegacy()?std::array<unsigned char,7>{0x48,0x8b,0x87,0x50,0x4,0x0,0x0}:std::array<unsigned char,7>{0x48,0x8b,0x87,0x90,0x03,0,0};
   const std::array<unsigned char,5> tail{0x48,0x8b,0x5c,0x24,0x50};
   std::array<unsigned char,7> actual{};std::array<unsigned char,5> exit{};
   if(!readField(base+gameRva(0x102469c,0x10b026c),actual)||actual!=expected||!readField(base+gameRva(0x1024752,0x10b0322),exit)||exit!=tail){
    logf("weapon idle guard refused: native timeout signature");return;
   }
   auto hook=safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x102469c,0x10b026c)),idle);
   if(!hook){logf("weapon idle guard refused: hook creation");return;}
   new safetyhook::MidHook(std::move(hook));
   logf("weapon idle guard installed; right grip/manual reload/rack refresh native timeout, explicit holster unchanged");
  });
 }
};
}
