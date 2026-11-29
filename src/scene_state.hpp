#pragma once
#include "exception_probe.hpp"
#include "game_binary.hpp"
#include "transport.hpp"
#include <cmath>
#include <cstring>
#include <cstdint>
#include <mutex>
#include "alpha_settings.hpp"
#include "gameplay_observer.hpp"
#include "document_view.hpp"
#include "puzzle_view.hpp"
#include "vr_presence.hpp"
#include "cinema_canvas.hpp"
namespace thief {
enum class NativeScene { Unknown, GameplayCandidate, Paused, Cutscene };
struct SceneSample {NativeScene kind{};uintptr_t manager{},component{},controller{},controllerHandle{};uint32_t generation{},controllerGeneration{},loadingPhase{5};float dt{};char name[40]{};bool filmImage{},nativeMovieOverlay{},mainMenu{},document{},documentText{},documentTransition{},loading{},puzzle{},documentPages{},journal{};NativeObjectIdentity lockpick{};bool entryPresentation{};};
struct EntryCameraHistory {
 NativeObjectIdentity actor{},camera{},manager{};
 uint64_t at{};
 void record(const SceneSample& s,NativeObjectIdentity player,bool applied,uint64_t now){
  if(s.entryPresentation&&applied)return;
  if(!applied||s.kind!=NativeScene::GameplayCandidate||s.loading||s.document||s.nativeMovieOverlay||
     strcmp(s.name,"CameraControlStrafe")||!player.valid()){*this={};return;}
  actor=player;camera={s.controllerHandle,s.controllerGeneration};manager={s.manager,s.generation};at=now;
 }
 bool continues(const SceneSample& s,NativeObjectIdentity player,uint64_t now)const{
  return at&&now>=at&&now-at<=900&&actor==player&&camera.matches(s.controllerHandle,s.controllerGeneration)&&
   manager.matches(s.manager,s.generation)&&!s.loading&&s.dt>0&&!strcmp(s.name,"CameraControlStrafe");
 }
};
inline EntryCameraHistory legacyEntryCamera;
inline std::mutex legacyEntryMutex;
inline void applyPuzzleScene(SceneSample& s,bool verified){
 if(verified&&s.dt>0&&s.kind==NativeScene::GameplayCandidate&&!s.document&&!s.mainMenu&&!s.nativeMovieOverlay){s.puzzle=true;s.kind=NativeScene::Cutscene;}
}
template<class Read> inline void observeLegacyLockpick(SceneSample& s,const NativePlayerSample& player,uintptr_t base,Read read){
 if(s.dt<=0||!player.rootValid||std::string_view(player.state)!=".?AVScript@Player@@")return;
 const bool animated=!strcmp(s.name,"CameraControlAnimated");
 if(!animated&&strcmp(s.name,"CameraControlStrafe"))return;
 s.lockpick=readLockpick(base,s.controller,playerIdentity(player),read);
 // Strafe renders the lock in the first-person world. The animated close-up
 // keeps its established stereo presentation. The same widget owns both inputs.
 if(s.lockpick.valid()&&animated){s.puzzle=true;s.kind=NativeScene::Cutscene;}
}
inline NativeScene classifyAlphaScene(float dt,std::string_view camera,bool livePlayer,bool rootValid,BodyContext body,std::string_view playerState={}){
 if(!std::isfinite(dt)||dt<0)return NativeScene::Unknown;
 if(dt==0)return NativeScene::Paused;
 if(cinematicCamera(camera)&&!(livePlayer&&rootValid&&animatedGameplayCamera(camera,playerState)))return NativeScene::Cutscene;
 // Camera names and specialized movement adapters are not gameplay allowlists.
 // A validated concrete actor can use Fixed, Manual, a vehicle camera or an
 // as-yet-unhandled gameplay controller without a third-person/cinema detour.
 if(livePlayer&&rootValid&&firstPersonBody(body)&&(camera.starts_with("CameraControl")||
    (camera=="CameraLookAround"&&heavyWeaponState(playerState))))return NativeScene::GameplayCandidate;
 return NativeScene::Unknown;
}
inline bool readMemory(uintptr_t p,void* out,size_t n){SIZE_T done{};return p&&ReadProcessMemory(GetCurrentProcess(),(void*)p,out,n,&done)&&done==n;}
template<class T> inline bool readField(uintptr_t p,T& out){return readMemory(p,&out,sizeof(out));}
inline NativeLoadingScreen nativeLoadingScreen(uintptr_t base){
 // LoadingScreen's request setter2ba7c0 and render/update2ba980 own these
 // flags. Read them even while the old player/camera is being dismantled.
 static const bool supported=[&]{
  const unsigned char expected[]{0x48,0x83,0xec,0x28,0x38,0x15,0x06,0x8d,0xc1,0x02};
  unsigned char actual[sizeof(expected)]{};
  const unsigned char legacy[]{0x48,0x83,0xec,0x28,0x38,0x15,0xe6,0x76,0xd7,0x02};
  return readMemory(base+gameRva(0x2ba7c0,0x2cfea0),actual,sizeof(actual))&&!memcmp(actual,lostLegacy()?legacy:expected,sizeof(actual));
 }();
 if(!supported)return {};
 unsigned char bytes[13]{};uint32_t phase{};
 if(!readMemory(base+gameRva(0x2ed34d0,0x3047590),bytes,sizeof(bytes)))return {};
 memcpy(&phase,bytes+4,sizeof(phase));return {bytes[0],bytes[12],phase};
}
inline void applyLoadingScene(SceneSample& s,const NativeLoadingScreen& loading){
 s.loadingPhase=loading.phase;
 const bool ready=s.dt>0&&(s.kind==NativeScene::GameplayCandidate||s.kind==NativeScene::Cutscene);
 s.loading=loading.active()&&!(loading.releasing()&&ready);
 if(s.loading){s.kind=NativeScene::Unknown;s.filmImage=s.mainMenu=s.document=s.documentText=s.documentTransition=s.puzzle=s.documentPages=false;s.lockpick={};}
}
inline bool controllerGuideScene(const SceneSample& s){
 return !cinemaGame()&&(s.loading||(s.kind==NativeScene::Paused&&!s.mainMenu&&!s.document));
}
inline bool nativeMainMenuActive(const SceneSample& scene){
 // Shared by stereo eligibility and the pointer: animated scenery alone must
 // never classify a film as an interactive menu. Caller verified no live actor.
 if(strcmp(scene.name,"CameraControlAnimated")&&strcmp(scene.name,"CameraControlFixed")&&strcmp(scene.name,"CameraControlManual"))return false;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 uintptr_t manager{},vt{},node{},controller{},stack{},page{};uint32_t generation{},actual{},count{},pages{},id{};
 if(!readField(base+gameRva(0x3649f38,0x37e5a70),manager)||!readField(manager,vt)||vt!=base+gameRva(0x285f2f0,0x29a7a60)||
    !readField(manager+0x288,node)||!readField(manager+0x290,generation)||!generation||
    !readField(node+8,controller)||!readField(controller+0xbc,actual)||actual!=generation||
    !readField(manager+0x400,count)||!count||count>6)return false;
 for(uint32_t i=0;i<count;++i){
  if(!readField(manager+0x3d0+i*8,stack)||!readField(stack,vt)||vt!=base+gameRva(0x2861430,0x29a9530)||
     !readField(stack+0x110,id)||id!=0x87f13bc2)continue; // PageStackMain, "main"
  if(!readField(stack+8,pages)||!pages||pages>32||!readField(stack+0x10,page)||
     !readField(page+0x78,id)||(id!=0x9f307864&&!(lostLegacy()&&id==0x11ea8956)))return false;
  uintptr_t sameManager{},sameStack{},samePage{};uint32_t sameGeneration{},samePages{};
  return readField(base+gameRva(0x3649f38,0x37e5a70),sameManager)&&sameManager==manager&&
   readField(manager+0x290,sameGeneration)&&sameGeneration==generation&&
   readField(controller+0xbc,actual)&&actual==generation&&
   readField(manager+0x3d0+i*8,sameStack)&&sameStack==stack&&
   readField(stack+8,samePages)&&samePages==pages&&readField(stack+0x10,samePage)&&samePage==page;
 }
 return false;
}
template<class Read> inline bool fullscreenMoviePlaying(uintptr_t base,Read read){
 // The native frame builder sets FrameParams+0x11248 from this MoviePlayer's
 // IsMoviePlaying(0). Render draws its Bink image after the world color pass.
 const uintptr_t movie=base+gameRva(0x357b100,0x3716400);
 uintptr_t vtable{};
 struct {uint32_t phase;uint8_t requested;} playback{};
 return read(movie,vtable)&&vtable==base+gameRva(0x2a02c58,0x2b58d40)&&read(movie+0x654,playback)&&
  (playback.phase!=0||playback.requested!=0);
}
inline bool nativeMovieOverlayActive(uintptr_t base){
 if(fullscreenMoviePlaying(base,[](uintptr_t at,auto& value){return readField(at,value);}))return true;
 // Exact IsMoviePlaying(INVALID_STRING_ID) predicates called by native
 // PostPostProcessingCS191eca0. These text/transition layers are composed
 // AFTER our eye color source, so an otherwise live actor cannot make them VR.
 uintptr_t vt{};uint32_t state{};
 const bool transition=readField(base+gameRva(0x357f000,0x371a340),vt)&&vt==base+gameRva(0x2a0cc68,0x2b63370)&&
  readField(base+gameRva(0x357f008,0x371a348),state)&&state==4;
 const bool title=readField(base+gameRva(0x3583440,0x371e840),vt)&&vt==base+gameRva(0x2a0e740,0x2b64e58)&&
  readField(base+gameRva(0x358345c,0x371e85c),state)&&state==4;
 return transition||title;
}
inline void applyMovieScene(SceneSample& s,bool active){
 s.nativeMovieOverlay=active;
 if(!active||s.dt<=0)return;
 s.kind=NativeScene::Cutscene;s.filmImage=true;
 s.document=s.documentText=s.documentTransition=s.documentPages=s.journal=s.puzzle=false;
 s.lockpick={};
}
inline SceneSample observeScene(){
 SceneSample s;const auto base=(uintptr_t)GetModuleHandleW(nullptr);uintptr_t node{},clock{},list{},entry{},activeNode{};uint32_t generation{},activeGeneration{},checkGeneration{};unsigned char enabled[2]{};
 const auto loading=nativeLoadingScreen(base);s.loading=loading.active();s.loadingPhase=loading.phase;
 // Preserve the loader when no valid camera/actor exists, but do not let its
 // fade-out flag bypass the live gameplay check after respawn/level loading.
 auto unavailable=[&]{SceneSample empty;empty.loading=s.loading;empty.loadingPhase=loading.phase;return empty;};
 if(!readField(base+gameRva(0x68af530,0x697ad50),node)||!readField(base+gameRva(0x68af538,0x697ad58),generation)||!generation||!readField(node+8,s.manager)||!readField(s.manager+0xbc,checkGeneration)||generation!=checkGeneration)return unavailable();
 s.generation=generation;
 if(!readField(s.manager+0xb0,s.component)||!readMemory(s.component+0x55,enabled,2)||!enabled[0]||!enabled[1]||!readField(base+gameRva(0x3e362a8,0x3fe1088),clock)||!readField(clock+0x80,s.dt)||!std::isfinite(s.dt)||s.dt<0)return unavailable();
 if(!readField(s.manager+0x100,list)||!readField(list+8,entry)||!readField(entry+0x10,activeNode)||!readField(entry+0x18,activeGeneration)||!activeGeneration||!readField(activeNode+8,s.controller)||!readField(s.controller+0xbc,checkGeneration)||activeGeneration!=checkGeneration||!readMemory(s.controller+8,s.name,39))return unavailable();
 uint32_t after{};if(!readField(base+gameRva(0x68af538,0x697ad58),after)||after!=generation)return unavailable();
 s.controllerHandle=activeNode;s.controllerGeneration=activeGeneration;
 if(alphaEnabled()){
  const auto player=observeNativePlayer(s.manager,false);
  if(player.body==BodyContext::Dead)markPlayerDeathForDump();
  s.kind=classifyAlphaScene(s.dt,s.name,player.player!=0,player.rootValid,player.body,player.state);
  // The state can change between two input polls. A running owned strafe camera
  // on Chloe stays in gameplay through that handoff. Loading and movies win below.
  if(lostLegacy()&&s.kind==NativeScene::Unknown&&s.dt>0&&player.rootValid&&player.player&&
     !player.state[0]&&!strcmp(s.name,"CameraControlStrafe"))s.kind=NativeScene::GameplayCandidate;
  if(lostLegacy()&&s.kind==NativeScene::Unknown&&player.rootValid&&player.player&&
     !strcmp(player.state,".?AVEntry@Player@@")){
   std::lock_guard lock(legacyEntryMutex);
   if(legacyEntryCamera.continues(s,playerIdentity(player),GetTickCount64())){
    s.kind=NativeScene::GameplayCandidate;s.entryPresentation=true;
   }
  }
  // Cinema gameplay has no first-person body allowlist: death, vehicles and
  // authored interactions keep the original camera and remain on the screen.
  if(cinemaGame()&&s.dt>0&&player.player&&player.rootValid&&
     std::string_view(s.name).starts_with("CameraControl")&&s.kind==NativeScene::Unknown)
   s.kind=NativeScene::GameplayCandidate;
  DocumentView doc=observeDocument(player);
  if(lostLegacy()&&std::string_view(player.state)==".?AVJournal@Player@@"&&s.dt>0&&alphaSettings().firstPerson&&!cinemaGame()&&!alphaFlatTestEnabled())
   doc=observeLegacyPhone(player,base,[](uintptr_t at,auto& value){return readField(at,value);});
  if(s.dt>0&&doc.active&&(alphaSettings().firstPerson||cinemaGame())){
   s.document=true;s.journal=doc.journal;s.documentText=doc.text;s.documentTransition=doc.transition;s.documentPages=doc.pages;
   s.kind=doc.text?NativeScene::Cutscene:NativeScene::GameplayCandidate;
  }
  if(!lostLegacy()&&s.dt>0&&s.kind==NativeScene::GameplayCandidate&&!s.document&&!strcmp(s.name,"CameraControlFixed")){
   const bool puzzle=readLightPuzzleCamera(base,{activeNode,activeGeneration},s.controller,
    playerIdentity(player),player.player,[](uintptr_t address,auto& value){return readField(address,value);});
   // The active stack may change during the read. A stale fixed camera must
   // not keep gameplay on the puzzle screen after releasing the wheel.
   uintptr_t currentList{},currentEntry{},currentNode{};uint32_t currentGeneration{};
   applyPuzzleScene(s,puzzle&&readField(s.manager+0x100,currentList)&&readField(currentList+8,currentEntry)&&
    readField(currentEntry+0x10,currentNode)&&currentNode==activeNode&&
    readField(currentEntry+0x18,currentGeneration)&&currentGeneration==activeGeneration);
  }
  if(lostLegacy()&&!cinemaGame()&&!alphaFlatTestEnabled())
   observeLegacyLockpick(s,player,base,[](uintptr_t address,auto& value){return readField(address,value);});
  s.filmImage=s.kind==NativeScene::Cutscene&&(cinemaGame()||(player.player&&player.rootValid));
  if(s.document)s.filmImage=false; // native readable text stays a flat panel
  s.mainMenu=!player.player&&nativeMainMenuActive(s);
 }else if(s.dt==0)s.kind=NativeScene::Paused;
 else if(cinematicCamera(s.name))s.kind=NativeScene::Cutscene;
 else if(!strcmp(s.name,"CameraControlStrafe"))s.kind=NativeScene::GameplayCandidate;
 applyMovieScene(s,nativeMovieOverlayActive(base));
 applyLoadingScene(s,loading);
 return s;
}
inline const char* sceneName(NativeScene s){switch(s){case NativeScene::GameplayCandidate:return "gameplay-candidate";case NativeScene::Paused:return "pause-or-stopped";case NativeScene::Cutscene:return "cutscene";default:return "unknown-cinema";}}
inline bool cinematicPlayerActions(const SceneSample& s,const NativePlayerSample& p){
 // Presentation is not input ownership: authored melee/escape sequences
 // retain the player's VR actions. Real menus, pause and video/title layers
 // keep menu controls even when there is a player allocated behind them.
 return s.kind==NativeScene::Cutscene&&s.dt>0&&!s.mainMenu&&!s.nativeMovieOverlay&&!s.puzzle&&
  p.player&&p.rootValid&&nativePlayerState(p.state)&&!nonGameplayPlayerState(p.state)&&p.body!=BodyContext::Dead;
}
inline bool stereoCinemaScene(const SceneSample& s){
 if(!alphaSettings().stereoscopicCinema||s.loading||s.nativeMovieOverlay||s.documentText)return false;
 // Both titles draw the animated menu world before Iggy draws the menu text.
 // A menu can own a manual camera during startup or retain its page on pause.
 if(s.mainMenu)return s.kind==NativeScene::Cutscene&&!strcmp(s.name,"CameraControlAnimated");
 return (cinemaGame()&&s.kind==NativeScene::GameplayCandidate)||
  (s.kind==NativeScene::Cutscene&&s.filmImage&&(cinematicCamera(s.name)||s.puzzle||cinemaGame()));
}
inline bool stereoScene(const SceneSample& s){return s.kind==NativeScene::GameplayCandidate||stereoCinemaScene(s);}
// Scene identity travels WITH the captured image. Unknown and menus never request projection.
struct SceneStamp {NativeScene kind{};uint64_t epoch{};bool movie{},documentText{};};
class SceneTransitions {
 NativeScene previous{};uintptr_t owner{};uint32_t generation{};uint64_t epoch{};char name[40]{};bool movie{};
public:
 SceneStamp update(const SceneSample& s){
  if(s.kind!=previous||s.manager!=owner||s.generation!=generation||movie!=s.nativeMovieOverlay||strcmp(name,s.name)){
   ++epoch;previous=s.kind;owner=s.manager;generation=s.generation;movie=s.nativeMovieOverlay;memcpy(name,s.name,sizeof(name));
   auto player=observeNativePlayer(s.manager,false);
   logf("scene epoch=%llu kind=%s camera=%s playerState=%s body=%s rootValid=%d loading=%d phase=%u movie=%d",epoch,sceneName(s.kind),s.name,player.state,bodyContextName(player.body),player.rootValid,s.loading,s.loadingPhase,movie);
  }
  return {s.kind,epoch,movie,s.documentText};
 }
};
}
