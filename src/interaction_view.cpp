#include "portrait_inspection.hpp"
#include "native_hand_action.hpp"
#include "native_hand_ray.hpp"
#include "scripted_interaction_view.hpp"
#include "interaction_view.hpp"
#include "first_person.hpp"
#include "camera_hook.hpp"
#include "native_eye_camera.hpp"
#include "grenade_control.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <mutex>
#include <vector>

namespace thief { namespace {
uintptr_t image(){return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}
bool view(NativePlayerSample& player,circlevr::Pose& pose){
 const auto scene=observeScene();
 if(scene.kind!=NativeScene::GameplayCandidate)return false;
 player=observeNativePlayer(scene.manager);
 uint32_t screen=~0u;
 return player.player&&readField(player.player+gameRva(0x3db0,0x4010),screen)&&screen==0&&
  (lostLegacy()?lostLegacyView(player,pose):firstPersonView(player,pose));
}
bool ownedNativeAim(const NativePlayerSample& player,uintptr_t controller){
 uintptr_t owner{};
 return controller&&controller==player.aim&&readField(controller+0x108,owner)&&owner==player.player&&
  (nativeHandAction(player)||grenadeAiming(player));
}
void queryPose(safetyhook::Context& c,bool grapple,bool nativeAim=false,uintptr_t controller=0){
 NativePlayerSample player;circlevr::Pose pose;if(!view(player,pose))return;
 if(nativeAim){if(!ownedNativeAim(player,controller))return;
  if(grenadeAiming(player)&&!grenadeAimView(player,pose))return;}
 else if(grapple){
  if(lostLegacy()){
   // TLL resolves all three queries on a screen-indexed job. Its camera
   // getter returns the local result at rsp+b0. Never edit a shared camera.
   uint32_t screen=~0u;
   if(c.rax!=c.rsp+0xb0||!readField(c.rdi+0xb0,screen)||screen!=0)return;
  }else{uintptr_t owner{};if(!readField(c.r14+0x108,owner)||owner!=player.player)return;}
 }
 else{uint32_t screen=~0u;if(!readField(c.rdi,screen)||screen!=0)return;}
 // These sites consume the returned local 32-byte pose, not a shared
 // camera. Retain the native fourth position lane and all reach/collision rules.
 float data[8]{};if(!readMemory(c.rax,data,sizeof(data)))return;
 const float dx=data[0]-pose.position.x,dy=data[1]-pose.position.y,dz=data[2]-pose.position.z;
 memcpy(data,&pose.position,12);memcpy(data+4,&pose.orientation,16);
 SIZE_T done{};if(!WriteProcessMemory(GetCurrentProcess(),(void*)c.rax,data,sizeof(data),&done)||done!=sizeof(data))return;
 static std::atomic<unsigned> count{};
 if(count.fetch_add(1)<8)logf("ALPHA interaction view query=%s owner=%p oldEyeDistance=%.3f; center FP pose, native reach retained",nativeAim?"unarmed-aim":grapple?"grapple":"action",(void*)player.player,std::sqrt(dx*dx+dy*dy+dz*dz));
}
void actionPose(safetyhook::Context& c){queryPose(c,false);}
bool scriptedView(uintptr_t owner,circlevr::Pose& pose){
 uint8_t cameraMode{};
 if(alphaFlatTestEnabled()||cinemaGame()||!readField(image()+gameRva(0x2f00459,0x3ecf1b9),cameraMode)||!cameraMode)return false;
 uintptr_t clock{};uint64_t frame{};
 if(!readField(image()+gameRva(0x3e362a8,0x3fe1088),clock)||!clock||!readField(clock+0x48,frame))return false;
 // All items in a native update compete using one sampled head pose.
 struct FrameView{uintptr_t clock{},actor{};uint64_t frame{};circlevr::Pose pose;};
 static thread_local FrameView cached;
 if(cached.clock!=clock||cached.frame!=frame){
  cached={clock,0,frame,{}};
  const auto scene=observeScene();
  if(scene.kind==NativeScene::GameplayCandidate){
   const auto player=observeNativePlayer(scene.manager);
   uint32_t screen=~0u;
   if(player.player&&scriptedInteractionScene(scene,player)&&readField(player.player+gameRva(0x3db0,0x4010),screen)&&screen==0&&
      (lostLegacy()?lostLegacyView(player,cached.pose):firstPersonView(player,cached.pose)))cached.actor=player.player;
  }
 }
 if(!cached.actor||(owner&&owner!=cached.actor))return false;
 pose=cached.pose;return true;
}
void interactionCone(safetyhook::Context& c,uintptr_t directionBuffer,uintptr_t screen,uintptr_t owner,const char* stage){
 // 1522c0 returned the caller's local float4 in RAX. XMM6 still holds the
 // separately fetched camera position. Native code consumes both immediately.
 if(screen||c.rax!=directionBuffer)return;
 circlevr::Pose pose;
 if(!scriptedView(owner,pose))return;
 auto& direction=*reinterpret_cast<float(*)[4]>(directionBuffer);
 if(!scriptedInteractionRay(c.xmm6.f32,direction,pose))return;
 static std::atomic<unsigned> reports{};
 if(reports.fetch_add(1)<20)logf("ALPHA scripted interaction %s eye=(%.3f %.3f %.3f) forward=(%.3f %.3f %.3f)",stage,
  pose.position.x,pose.position.y,pose.position.z,direction[0],direction[1],direction[2]);
}
void pieceActiveCone(safetyhook::Context& c){interactionCone(c,c.rbp+0x30,c.r14,c.rbx,"piece-active");}
void pieceRankCone(safetyhook::Context& c){interactionCone(c,c.rsp+0x50,c.rbp,c.rsi,"piece-rank");}
void availableCone(safetyhook::Context& c){interactionCone(c,c.rsp+0x40,c.rdi,0,"availability");}
void markerFadeCone(safetyhook::Context& c){interactionCone(c,c.rsp+0x50,c.rbp,c.rbx,"marker-fade");}
void radiusCamera(safetyhook::Context& c){
 // Only the optional look cone inside IsWithinInteractionRadius. Its earlier
 // volume, physical distance and height tests still use the player's locator.
 if(!c.r14||c.rax!=c.rbp-gameRva(0x49,0x59))return;
 circlevr::Pose pose;if(!scriptedView(c.r14,pose))return;
 auto* localPose=reinterpret_cast<float*>(c.rax);
 memcpy(localPose,&pose.position,3*sizeof(float));
 memcpy(localPose+4,&pose.orientation,sizeof(pose.orientation));
}
void searchFacing(safetyhook::Context& c){
 if(c.rsi!=image()+gameRva(0x3d26450,0x3ec4ee0)||c.rdx!=c.rbp-gameRva(0x20,0))return;
 uintptr_t params{};uint32_t flags{};
 if(!readField(c.rbp-gameRva(0x80,0x78),params)||!params||!readField(params+0x158,flags)||flags!=4)return;
 circlevr::Pose pose;if(!scriptedView(0,pose))return;
 // This temporary is copied for this candidate only. The searcher's actual
 // body locator is also used for reach tests and must remain native.
 scriptedInteractionFacing(reinterpret_cast<float*>(c.rdx),pose);
}
void grapplePose(safetyhook::Context& c){queryPose(c,true);}
void unarmedAimPose(safetyhook::Context& c){queryPose(c,false,true,lostLegacy()?c.r14:c.rdi);}
void unarmedAimJobPose(safetyhook::Context& c){queryPose(c,false,true,c.r14);}
void unarmedAimDirection(safetyhook::Context& c,uintptr_t controller,const char* stage){
 NativePlayerSample player;circlevr::Pose pose;
 if(!view(player,pose)||!ownedNativeAim(player,controller))return;
 if(grenadeAiming(player)&&!grenadeAimView(player,pose))return;
 // ee5ab0 uses the flat reticle's screen offset (observed Y=-85). Updating
 // only the returned camera pose leaves the native target ray pointing above
 // the HMD. Correct both the collision-job producer and its result consumer.
 // Native game cameras face +Z; OpenXR's -Z convention does not apply here.
 float old[4]{},data[4]{};if(!readMemory(c.rax,old,sizeof(old)))return;
 memcpy(data,old,sizeof(data));if(!nativeHandRayDirection(data,pose))return;
 SIZE_T done{};if(!WriteProcessMemory(GetCurrentProcess(),(void*)c.rax,data,12,&done)||done!=12)return;
 // Keep the fourth native lane, collision filters, distances and success
 // conditions. This is a local caller buffer, never the shared game camera.
 static std::atomic<unsigned> reports{};
 if(reports.fetch_add(1)<24)logf("ALPHA native hand aim %s direction=(%.4f %.4f %.4f)->(%.4f %.4f %.4f); native collisions retained",stage,old[0],old[1],old[2],data[0],data[1],data[2]);
}
void unarmedAimJobDirection(safetyhook::Context& c){unarmedAimDirection(c,c.r14,"job");}
void unarmedAimTargetDirection(safetyhook::Context& c){unarmedAimDirection(c,lostLegacy()?c.r14:c.rdi,"target");}
void portraitDepthResult(safetyhook::Context& c){
 const auto now=GetTickCount64();
 if(!portraitInspectionFresh(portraitInspectionTick.load(std::memory_order_relaxed),now))return;
 NativePlayerSample player;circlevr::Pose pose;
 if(!view(player,pose)||player.aim!=(lostLegacy()?c.r14:c.rdi))return;
 // Native result is multiplied by xmm11 before adding the ray origin.
 const auto v=c.xmm11.f32;
 const float d=c.xmm0.f32[0]*std::hypot(v[0],v[1],v[2]);
 portraitDepthSample.store(std::isfinite(d)&&d>.05f&&d<12.f?
  (uint64_t(uint32_t(now))<<32)|std::bit_cast<uint32_t>(d):0,std::memory_order_relaxed);
}
void hudProjection(safetyhook::Context& c){
 // 181a1fc calls the native CPU screen projector with Camera* in RCX.
 // Screen zero only; the function also services world interaction markers.
 if(c.rcx!=image()+gameRva(0x6452500,0x65fdaa0))return;
 NativePlayerSample player;circlevr::Pose pose;if(!view(player,pose))return;
 alignas(64) static thread_local NativeCameraBlock camera;
 if(!readMemory(c.rcx,camera.bytes.data(),camera.bytes.size())||!buildNativeInteractionCamera(camera,pose))return;
 c.rcx=reinterpret_cast<uintptr_t>(camera.bytes.data());
 static std::atomic<unsigned> count{};
 if(count.fetch_add(1)<4){uintptr_t caller{};readField(c.rbp+0x88,caller);
  logf("ALPHA interaction HUD projection caller=%llx; private center-view camera, native viewport/offscreen handling",caller-image());}
}
}
void installInteractionView(){
 if(!alphaEnabled()||flatGameplayProbeEnabled()||!alphaSettings().firstPerson)return;
 static std::once_flag once;std::call_once(once,[]{
  if(lostLegacy()){
   // Both calls return screen zero's center pose into a caller-local buffer.
   constexpr uintptr_t sites[]{0xc81a3f,0xc82c29};
   constexpr unsigned char origin[]{0x8b,0x17,0x48,0x8d,0x4d,0xc0,0xe8,0x71,0x5d,0xf8,0x00,0xc5,0xf8,0x10,0x75,0xd0};
   constexpr unsigned char facing[]{0x8b,0x17,0x48,0x8d,0x4c,0x24,0x40,0xe8,0x87,0x4b,0xf8,0x00,0xc5,0xf8,0x10,0x44,0x24,0x50};
   unsigned char a[sizeof(origin)]{},b[sizeof(facing)]{};
   if(!readMemory(image()+sites[0]-11,a,sizeof(a))||memcmp(a,origin,sizeof(a))||
      !readMemory(image()+sites[1]-12,b,sizeof(b))||memcmp(b,facing,sizeof(b)))return;
   std::vector<safetyhook::MidHook> hooks;
   for(const auto site:sites){
    auto hook=safetyhook::create_mid(reinterpret_cast<void*>(image()+site),actionPose);
    if(!hook)return;
    hooks.push_back(std::move(hook));
   }
   new std::vector<safetyhook::MidHook>(std::move(hooks));
   logf("TLL native interaction origin and facing installed");
  }
  struct Site{uintptr_t rva;const char* bytes;size_t size;void(*callback)(safetyhook::Context&);const char* name;bool nativeAim{};};
  const Site sites[]{
   {gameRva(0xc0448c,0),"\xc5\xf8\x10\x74\x24\x40",6,actionPose,"action-origin"},
   {gameRva(0xc05229,0),"\xc5\xf8\x10\x44\x24\x50",6,actionPose,"action-facing"},
   {gameRva(0x84789f,0x8a471f),"\x48\x8b\x4c\x24\x40\x48\x85\xc9",8,pieceActiveCone,"piece-active-cone"},
   {gameRva(0x852fa0,0x8b00f0),lostLegacy()?"\x83\x3d\xd1\x50\x65\x03\x02":"\x83\x3d\xc1\x18\x51\x03\x02",7,pieceRankCone,"piece-rank-cone"},
   {gameRva(0x1b7c96a,0x1c936f5),lostLegacy()?"\xc5\xf8\x10\x45\xb0\xc5\xf8\x5c\xf6":"\xc5\xf8\x10\x45\xcf\xc5\xf8\x5c\xf6",9,availableCone,"script-availability-cone"},
   {gameRva(0x1b81a71,0x1c98961),"\x48\x8b\x83\xa8\x00\x00\x00",7,markerFadeCone,"script-marker-cone"},
   {gameRva(0x1b7cd08,0x1c93aac),"\xc5\xfa\x10\x47\x10\xc5\xfa\x10\x5f\x0c",10,radiusCamera,"script-radius-camera"},
   {gameRva(0xc089db,0xc86301),lostLegacy()?"\xe8\x6a\xcf\xff\xff\x84\xc0":"\xe8\x50\xce\xff\xff\x84\xc0",7,searchFacing,"script-search-facing"},
   {gameRva(0xd73f98,0xdf553e),"\xc5\xf8\x10\x40\x10",5,grapplePose,"grapple-direction"},
   {gameRva(0xd743f3,0xdf5e75),lostLegacy()?"\xc5\x98\x5c\x28\xc5\xd0\x59\xd5":"\xc5\xb0\x5c\x28\xc5\xd0\x59\xd5",8,grapplePose,"grapple-distance"},
   {gameRva(0xd74cf1,0xdf6179),lostLegacy()?"\xc5\x98\x5c\xaf\x90\x00\x00":"\x49\x8b\x8e\x08\x01\x00\x00",7,grapplePose,"grapple-fallback"},
   {gameRva(0xc2fc36,0xcb02e6),"\x49\x8b\x86\x08\x01\x00\x00",7,unarmedAimJobDirection,"unarmed-aim-job-direction",true},
   {gameRva(0xc2fc50,0xcb0300),"\xc5\xf8\x57\xc0\xc5\xf8\x15\xf0",8,unarmedAimJobPose,"unarmed-aim-job-origin",true},
   {gameRva(0xc310fa,0xcb17a6),lostLegacy()?"\xc5\xf8\x10\x05\x22\xc9\xf3\x01":"\xc5\xf8\x10\x05\xee\x3d\xe6\x01",8,unarmedAimTargetDirection,"unarmed-aim-target-direction",true},
   {gameRva(0xc3112a,0xcb17d6),lostLegacy()?"\xc5\x78\x10\x05\x12\xe2\xbc\x01":"\xc5\x78\x10\x05\x5e\x9c\xb0\x01",8,unarmedAimPose,"unarmed-aim-facing",true},
   {gameRva(0xc31162,0xcb180d),lostLegacy()?"\xc5\x78\x10\x2d\xeb\xbe\xf3\x01":"\xc5\x78\x10\x2d\x26\x34\xe6\x01",8,unarmedAimPose,"unarmed-aim-origin",true},
   {gameRva(0xc3128f,0xcb192d),"\xc5\xe8\x57\xd2\xc5\xf8\x2f\xc2",8,portraitDepthResult,"portrait-depth"},
   {gameRva(0x181a1fc,0x185293c),lostLegacy()?"\xe8\x3f\x26\xe4\xff":"\xe8\x2f\xf4\xd8\xff",5,hudProjection,"HUD-projection"}};
  auto matches=[&](const Site& site){unsigned char actual[16]{};return readMemory(image()+site.rva,actual,site.size)&&!memcmp(actual,site.bytes,site.size);};
  bool aimValid=true;for(const auto& site:sites)if(site.nativeAim&&!matches(site))aimValid=false;
  std::vector<safetyhook::MidHook> aimHooks;
  if(aimValid){for(const auto& site:sites)if(site.nativeAim){
   auto hook=safetyhook::create_mid((void*)(image()+site.rva),site.callback);
   if(!hook){aimValid=false;break;}aimHooks.push_back(std::move(hook));
  }}
  setGrenadeQueryReady(aimValid);
  if(aimValid){new std::vector<safetyhook::MidHook>(std::move(aimHooks));
   logf("ALPHA interaction unarmed aim group installed=1; job origin/direction and target origin/direction share center view");
  }else{aimHooks.clear();logf("ALPHA interaction unarmed aim group refused; signature/hook failure, native job and target retained together");}
  for(const auto& site:sites){
   if(!site.rva||site.nativeAim)continue;
   unsigned char actual[16]{};
   if(!readMemory(image()+site.rva,actual,site.size)||memcmp(actual,site.bytes,site.size)){
    logf("ALPHA interaction %s refused: signature mismatch",site.name);continue;}
   auto hook=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+site.rva),site.callback));
   logf("ALPHA interaction %s installed=%d; private query/projection only",site.name,bool(*hook));
  }
 });
}
}
