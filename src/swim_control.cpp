#include "swim_control.hpp"
#include "first_person.hpp"
#include "camera_hook.hpp"
#include <safetyhook.hpp>
#include <mutex>
#include <atomic>
#include <cstring>

namespace thief {namespace {
uintptr_t image(){return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}
struct Buttons {uintptr_t owner{};uint32_t generation{};uint64_t tick{},session{},epoch{};bool up{},down{};};
Buttons buttons;std::mutex buttonsMutex;
bool swimView(uintptr_t owner,NativePlayerSample& p,circlevr::Pose& view){
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return false;
 p=observeNativePlayer(scene.manager,false);
 return p.player&&(!owner||p.player==owner)&&p.body==BodyContext::Swimming&&
  alphaSettings().firstPerson&&firstPersonView(p,view,true);
}
bool buttonState(const NativePlayerSample& p,bool& up,bool& down){
 if(alphaFlatTestEnabled()||!alphaSettings().controllers)return false;
 Buttons cached;{std::lock_guard lock(buttonsMutex);cached=buttons;}
 if(cached.owner!=p.handle||cached.generation!=p.generation)return false;
 const auto sample=hands::latest();const auto now=GetTickCount64();
 const bool fresh=sample.focused&&sample.tick&&now>=sample.tick&&now-sample.tick<=100&&
  cached.tick&&now>=cached.tick&&now-cached.tick<=100&&cached.session==sample.session&&cached.epoch==sample.bindingsEpoch;
 up=fresh&&cached.up&&!cached.down;down=fresh&&cached.down&&!cached.up;
 return true;
}
bool ownedUnderwater(safetyhook::Context& c,NativePlayerSample& p,circlevr::Pose& view){
 uintptr_t vt{};
 return swimView(c.r14,p,view)&&readField(c.rdi,vt)&&vt==image()+gameRva(0x28f3d50,0x2a3ff98);
}
void underwaterButtons(safetyhook::Context& c){
 NativePlayerSample p;circlevr::Pose view;bool up{},down{};
 if(!ownedUnderwater(c,p,view)||!buttonState(p,up,down))return;
 // Return from f936e0: these two caller-owned floats are the interpreted
 // rise/dive actions, before native clearance checks, buoyancy and animation.
 // Replace here also when the user's native binding is an analog trigger.
 const float rise=up?1.f:0.f,dive=down?1.f:0.f;
 memcpy(reinterpret_cast<void*>(c.rsp+0x5c),&rise,4);
 memcpy(reinterpret_cast<void*>(c.rsp+0x58),&dive,4);
 static std::atomic<unsigned> reports{};
 if((up||down)&&reports.fetch_add(1)<8)logf("ALPHA swim vertical up=%d down=%d; mapped jump/crouch, native swim constraints retained",up,down);
}
void underwaterBasis(safetyhook::Context& c){
 NativePlayerSample p;circlevr::Pose view;if(!ownedUnderwater(c,p,view))return;
 // f918d4 copied Camera into RSP+150. f90c30 reads just its world forward
 // (+370) and X basis (+350). Use the center view once, never an eye pose.
 // Native positive stick X subtracts this X basis (camera right is -X).
 const auto forward=circlevr::rotate(view.orientation,{0,0,1});
 const auto x=circlevr::rotate(view.orientation,{1,0,0});
 float f[4]{forward.x,forward.y,forward.z,0},r[4]{x.x,x.y,x.z,0};
 for(float n:f)if(!std::isfinite(n))return;
 for(float n:r)if(!std::isfinite(n))return;
 memcpy(reinterpret_cast<void*>(c.rsp+gameRva(0x4c0,0x4d0)),f,sizeof(f));
 memcpy(reinterpret_cast<void*>(c.rsp+gameRva(0x4a0,0x4b0)),r,sizeof(r));
 static std::atomic<uint64_t> next{};const auto now=GetTickCount64();auto due=next.load();
 if(now>=due&&next.compare_exchange_strong(due,now+2000)){
  float axes[2]{};readMemory(p.player+gameRva(0x3768,0x39c8),axes,sizeof(axes));
  logf("ALPHA swim native basis axes=(%.3f %.3f) centerForward=(%.3f %.3f %.3f); private camera copy, native velocity/collision",axes[0],axes[1],f[0],f[1],f[2]);
 }
}
}
void publishSwimButtons(const NativePlayerSample& p,const hands::Snapshot& sample,const XINPUT_GAMEPAD& pad,bool active){
 std::lock_guard lock(buttonsMutex);
 buttons=active&&p.body==BodyContext::Swimming?Buttons{p.handle,p.generation,GetTickCount64(),sample.session,sample.bindingsEpoch,
  bool(pad.wButtons&XINPUT_GAMEPAD_A),bool(pad.wButtons&XINPUT_GAMEPAD_B)}:Buttons{};
}
bool swimAction(uintptr_t input,uint32_t action,bool option,bool& pressed){
 // CRCs from the executable's table at RVA2a913c0. Surface dive and its held
 // variant share crouch; submerged rise/dive use jump/crouch respectively.
 if(option||alphaFlatTestEnabled()||(action!=0x91a75bf0&&action!=0x1f31010b&&action!=0x017becf2&&action!=0x59c6a3da))return false;
 NativePlayerSample p;circlevr::Pose view;bool up{},down{};
 if(!swimView(0,p,view)||!buttonState(p,up,down))return false;
 int index{};uintptr_t system{};unsigned char blocked{};
 if(!readField(p.player+gameRva(0x3758,0x39b8),index)||index<0||index>3||!readField(image()+gameRva(0x3e362a8,0x3fe1088),system)||!system||
    input!=system+0xdb0+uintptr_t(index)*0xbf0||!readField(input+0xbe0,blocked)||blocked)return false;
 pressed=action==0x91a75bf0?up:down;return true;
}
void installSwimControl(){
 if(!alphaEnabled()||flatGameplayProbeEnabled()||!alphaSettings().firstPerson)return;
 static std::once_flag once;std::call_once(once,[]{
  struct Site{uintptr_t rva;const char* bytes;size_t size;void(*callback)(safetyhook::Context&);const char* name;};
  const Site sites[]{
   {gameRva(0xf91804,0x101989f),"\x49\x8b\x9e\xa0\x01\x00\x00",7,underwaterButtons,"vertical-actions"},
   {gameRva(0xf918d9,0x1019974),lostLegacy()?"\xc5\xf8\x10\x84\x24\xd0\x04\x00\x00":"\xc5\xf8\x10\x84\x24\xc0\x04\x00\x00",9,underwaterBasis,"gaze-basis"}};
  for(const auto& site:sites){
   unsigned char bytes[16]{};
   if(!readMemory(image()+site.rva,bytes,site.size)||memcmp(bytes,site.bytes,site.size)){
    logf("ALPHA swim %s refused: signature mismatch",site.name);continue;}
   auto hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(image()+site.rva),site.callback));
   logf("ALPHA swim %s installed=%d; owned Swim only",site.name,bool(*hook));
  }
 });
}
}
