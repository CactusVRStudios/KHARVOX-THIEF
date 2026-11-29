#include "flashlight_pose.hpp"
#include "first_person.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <cstring>
#include <mutex>
namespace thief::flashlight {namespace {
uintptr_t base{};
void selectPose(safetyhook::Context& c){
 if(!(c.rflags&zeroFlag)||c.rax||!firstPersonActive())return;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return;
 const auto player=observeNativePlayer(scene.manager,false);
 if(alphaFlatTestEnabled()||scene.documentTransition||scene.document||
    !trackedFirstPersonArms(player.body,player.state))return;
 OwnedLight light;
 if(!ownedLight(base,playerIdentity(player),player.player,c.rdi,
    [](uintptr_t address,auto& value){return readField(address,value);},light,lostLegacy()))return;
 if(light.attachment==Attachment::Unknown)return;
 // R067: restore the pre-R065 lamp-model route for body attachments too.
 // A head-origin surface light puts the cone in front of the eyes and no
 // longer agrees with the visible lamp/beam. Do not synthesize a head ray.
 useModelPose(c.rflags,light.flags);
 // Native code consumes these one-update overrides and clears them at bf28b7
 // and bf28cc anyway. Clear only camera origin/direction here. All intensity,
 // colour, cone/range, collision and shadow flags stay under native control.
 memcpy(reinterpret_cast<void*>(light.record+0x58),&light.flags,1);
 static std::atomic<unsigned> reports[2]{};
 const bool body=light.attachment==Attachment::Body;
 if(reports[body].fetch_add(1)<3)logf("ALPHA flashlight surface light source=%s player=%p lamp=%p light=%p locator=%08x; lamp-model pose, no head binding, native illumination/shadows retained",body?"body lamp":"held lamp",(void*)player.player,(void*)light.model,(void*)c.rdi,light.locator);
}
}
void install(){
 static std::once_flag once;std::call_once(once,[]{
  base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  struct Check {uintptr_t rva;const char* bytes;size_t size;};
  // Include model inputs, destination records and the later native light
  // submission. A matching generic prologue is insufficient for this branch.
  const Check checks[]{
   {gameRva(0xbf1d14,0xc6ef8a),lostLegacy()?"\x8b\x87\xa0\x01\x00\x00\x85\xc0\x0f\x84\xb5\x01\x00\x00\x4c\x69\xc0\xb0\x00\x00\x00":"\x8b\x87\xa0\x01\x00\x00\x85\xc0\x0f\x84\xb8\x01\x00\x00\x4c\x69\xc0\xb0\x00\x00\x00",21},
   {gameRva(0xbf1d56,0xc6efcc),"\xc5\x78\x10\x97\x10\x01\x00\x00",8},
   {gameRva(0xbf1dfd,0xc6f070),lostLegacy()?"\xc4\xc1\x78\x11\xa4\x18\x00\x2d\xec\x03":"\xc4\xc1\x78\x11\xa4\x18\x90\x42\xd2\x03",10},
   {gameRva(0xbf1eb5,0xc6f128),lostLegacy()?"\xc5\xf8\x11\x94\x19\xf0\x2c\xec\x03\xe9\xb1\x08\x00\x00":"\xc5\xf8\x11\x94\x19\x80\x42\xd2\x03\xe9\xb7\x08\x00\x00",14},
   {gameRva(0xbf1e6b,0xc6f0de),lostLegacy()?"\xc4\xc1\x78\x10\x84\x18\x80\x2d\xec\x03\xc4\xc1\x78\x11\x84\x18\x00\x2d\xec\x03":"\xc4\xc1\x78\x10\x84\x18\x10\x43\xd2\x03\xc4\xc1\x78\x11\x84\x18\x90\x42\xd2\x03",20},
   {gameRva(0xbf1ec3,0xc6f136),lostLegacy()?"\xc5\x90\x58\x84\x19\x90\x2d\xec\x03\xc5\xf8\x11\x84\x19\xf0\x2c\xec\x03":"\xc5\x90\x58\x84\x19\x20\x43\xd2\x03\xc5\xf8\x11\x84\x19\x80\x42\xd2\x03",18},
   {gameRva(0xbf10a0,0xc6e2e0),"\xc4\x41\x10\x57\xed",5}, // XMM13=0 on the model/override path
   {gameRva(0xbf28b7,0xc6fb17),lostLegacy()?"\x80\xa4\x19\x48\x2d\xec\x03\xbf":"\x80\xa4\x19\xd8\x42\xd2\x03\xbf",8},
   {gameRva(0xbf28cc,0xc6fb2c),lostLegacy()?"\x80\xa4\x19\x48\x2d\xec\x03\x7f":"\x80\xa4\x19\xd8\x42\xd2\x03\x7f",8},
   {gameRva(0xbf2847,0xc6faa7),"\x8b\x87\xa0\x01\x00\x00\x48\x69\xc8\xb0\x00\x00\x00",13},
   {gameRva(0xbf287f,0xc6fadf),lostLegacy()?"\xe8\xfc\xda\x5d\xff":"\xe8\x3c\xa6\x64\xff",5}};
  for(const auto& site:checks){unsigned char bytes[32]{};
   if(!readMemory(base+site.rva,bytes,site.size)||memcmp(bytes,site.bytes,site.size)){
    logf("ALPHA flashlight pose hook refused: signature %llx",site.rva);return;
   }
  }
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(branchRva,0xc6ef92)),selectPose));
  logf("ALPHA flashlight surface-pose hook installed=%d; owned held/body lamp=model pose, head binding disabled",bool(*hook));
 });
}
}
