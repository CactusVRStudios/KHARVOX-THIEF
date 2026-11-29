#pragma once
#include "scene_state.hpp"
#include <string_view>

namespace thief {
inline bool retroGameScene(const SceneSample& scene,std::string_view state){
 if(!(scene.dt>0)||scene.loading||scene.mainMenu||scene.nativeMovieOverlay||scene.document||scene.puzzle||
    state!=".?AVScript@Player@@")return false;
 const std::string_view camera=scene.name;
 return (scene.kind==NativeScene::GameplayCandidate&&camera=="CameraControlFixed")||
        (scene.kind==NativeScene::Cutscene&&scene.filmImage&&camera=="CameraControlAnimated");
}
// Crash's native initialization (23ebc0) publishes a generation-checked
// handle at 3b7c1b0. Its movement update (243280) consumes controller zero's
// D-pad, including diagonals, while the ordinary actor remains seated.
// Resolve fresh on every use: this heap relocates objects without changing
// their identity. A loaded Script/Fixed camera alone is NOT a minigame.
template<class Read>
NativeObjectIdentity readRetroGame(uintptr_t base,NativeObjectIdentity player,uintptr_t expectedPlayer,bool film,Read&& read){
 NativeObjectIdentity nativePlayer{},crash{},again{};
 uintptr_t vt{},owner{};
 if(!base||!expectedPlayer||!player.valid()||
    !read(base+0x3d4c4e0,nativePlayer.handle)||!read(base+0x3d4c4e8,nativePlayer.generation)||nativePlayer!=player||
    resolveNativeIdentity(player,read)!=expectedPlayer||
    !read(base+0x3b7c1b0,crash.handle)||!read(base+0x3b7c1b8,crash.generation))return {};
 const auto object=resolveNativeIdentity(crash,read);
 if(!object||!read(object,vt)||vt!=base+0x27af390||
    !read(object+0xa8,owner)||owner!=crash.handle)return {};
 // The epilogue keeps its film camera. A spawned Crash can coexist with
 // other shots. Only its current Active state runs the native pad reader.
 // Active::Update (244010) obtains the Crash owner at state+8.
 uintptr_t machine{},state{};
 if(film&&(!read(object+0xc0,machine)||!machine||!read(machine,state)||!state||
    !read(state,vt)||vt!=base+0x27af140||!read(state+8,owner)||owner!=object))return {};
 if(!read(base+0x3b7c1b0,again.handle)||!read(base+0x3b7c1b8,again.generation)||again!=crash||
    resolveNativeIdentity(crash,read)!=object||resolveNativeIdentity(player,read)!=expectedPlayer||
    !read(base+0x3d4c4e0,again.handle)||!read(base+0x3d4c4e8,again.generation)||again!=player)return {};
 if(film){
  uintptr_t current{};
  if(!read(object+0xc0,current)||current!=machine||!read(machine,current)||current!=state)return {};
 }
 return crash;
}
}
