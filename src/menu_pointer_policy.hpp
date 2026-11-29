#pragma once
#include "input/menu_pointer_policy.hpp"
#include <cstdint>
#include <cmath>
#include "scene_state.hpp"
namespace thief {
inline bool menuPointerContext(const SceneSample& scene,bool cursorShown=false){
 if(scene.loading||scene.kind==NativeScene::GameplayCandidate)return false;
 if(scene.mainMenu)return true;
 // Pause owns input even when its frozen backdrop is an animated film.
 if(scene.kind==NativeScene::Paused)return true;
 if(scene.kind==NativeScene::Cutscene||strstr(scene.name,"Cinema")||strstr(scene.name,"Animated"))return false;
 return scene.kind==NativeScene::Unknown&&(cursorShown||!strcmp(scene.name,"CameraControlManual"));
}
inline bool sameMenuPointerScene(const SceneSample& a,const SceneSample& b){
 return a.kind==b.kind&&a.manager==b.manager&&a.generation==b.generation&&
  a.controller==b.controller&&a.controllerHandle==b.controllerHandle&&a.controllerGeneration==b.controllerGeneration&&
  a.mainMenu==b.mainMenu&&a.loading==b.loading&&a.document==b.document&&a.documentText==b.documentText&&
  a.nativeMovieOverlay==b.nativeMovieOverlay&&!strcmp(a.name,b.name);
}
// A displayed plane does not stop existing while the next eye pair renders.
// Retain only geometry, never stale hand input or a click across scene/recenter.
struct MenuPanelLease {
 SceneSample scene{};uint64_t placement{};bool valid{};
 void set(const SceneSample& s,uint64_t anchor){scene=s;placement=anchor;valid=true;}
 bool matches(const SceneSample& s,uint64_t anchor)const{return valid&&placement==anchor&&sameMenuPointerScene(scene,s);}
 void clear(){valid=false;}
};
// Circle's trigger latch, with THIEF session/profile/panel lifetime boundaries.
class MenuTrigger {
 circle::motor::MenuClick click;
 uint64_t session{},epoch{},panel{};
 bool initialized{};
public:
 int update(bool allowed,bool hit,float trigger,uint64_t newSession,uint64_t newEpoch,uint64_t newPanel){
  const bool changed=!initialized||session!=newSession||epoch!=newEpoch||panel!=newPanel;
  session=newSession;epoch=newEpoch;panel=newPanel;initialized=true;
  if(changed)return click.update(false,false,0);
  return click.update(allowed&&std::isfinite(trigger),hit,trigger);
 }
};
}
