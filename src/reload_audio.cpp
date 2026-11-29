#include "reload_audio.hpp"
#include "gameplay_observer.hpp"
#include "combat_control.hpp"
#include "scene_state.hpp"
#include "transport.hpp"
#include "manual_sniper.hpp"
#include "legacy_gun_models.hpp"
#include "manual_cocking.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <cstring>
#include <cstdio>
namespace thief::reload_audio {namespace {
std::atomic<bool> ready{};
safetyhook::InlineHook* soundNameHook{};
uintptr_t image(){return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}
uintptr_t ptr(uintptr_t p){uintptr_t v{};readField(p,v);return v;}
uint32_t hash(const char* text){
 static const auto table=[] {std::array<uint32_t,256> t{};readMemory(image()+gameRva(0x2a913c0,0x2bea360),t.data(),sizeof(t));return t;}();
 uint32_t h{};for(const unsigned char* c=reinterpret_cast<const unsigned char*>(text);*c;++c)h=(h<<8)^table[((h>>24)^*c)&255];return h;
}
bool signature(uintptr_t rva,const char* bytes,size_t size){
 unsigned char got[24]{};return size<=sizeof(got)&&readMemory(image()+rva,got,size)&&!memcmp(got,bytes,size);
}
uintptr_t nativeSoundName(uintptr_t table,uintptr_t output,uintptr_t context,unsigned index){
 const auto result=soundNameHook->call<uintptr_t>(table,output,context,index);
 uint32_t sound{};
 // This resolver's third argument contains the animation owner at +0.
 // Native callers already accept a zero name for an absent sound event.
 // Manual audio uses SfxProcess directly and never passes this resolver.
 if(result==output&&result&&readField(result,sound)&&automaticBoltSound(sound,lostLegacy())&&manualCockingOwnsActor(ptr(context))){
  const uint32_t none{};memcpy(reinterpret_cast<void*>(result),&none,sizeof(none));
  static std::atomic<unsigned> reports{};
  if(reports.fetch_add(1,std::memory_order_relaxed)<8)logf("ALPHA manual rifle deferred native bolt sound=%08x; manual stroke owns audio",sound);
 }
 return result;
}
}
void install(){
 if(ready.load())return;
 ready=signature(gameRva(0x1431500,0x14fd7f0),lostLegacy()?"\x40\x53\x48\x83\xec\x20\x8b\x99\x60\x08\x00\x00":"\x40\x53\x48\x83\xec\x20\x8b\x99\x20\x08\x00\x00",12)&&
  signature(gameRva(0x1676f80,0x1765790),"\x48\x89\x5c\x24\x08\x57\x48\x81\xec\x30\x04\x00\x00",13)&&
  signature(gameRva(0x1c690f0,0x1d86880),"\x48\x89\x5c\x24\x10\x48\x89\x6c\x24\x18\x48\x89\x74\x24\x20",15)&&
  signature(gameRva(0x16d1820,0x17c3790),"\x40\x55\x56\x57\x41\x54\x41\x55\x41\x56\x41\x57",12);
 if(ready&&!soundNameHook&&signature(gameRva(0x2660d0,0x2770b0),"\x48\x89\x5c\x24\x08\x48\x89\x74\x24\x20",10)){
  soundNameHook=new safetyhook::InlineHook(safetyhook::create_inline((void*)(image()+gameRva(0x2660d0,0x2770b0)),(void*)nativeSoundName));
  if(!*soundNameHook){delete soundNameHook;soundNameHook=nullptr;}
 }
 logf("ALPHA manual rifle animation sound filter installed=%d; owned bolt rifle events only",soundNameHook!=nullptr);
 logf("ALPHA manual reload audio ready=%d; native weapon effect metadata, audio-only SfxProcess",bool(ready));
}
static bool resolve(const NativePlayerSample& p,Event kind,bool emitSound){
 // Called once AFTER native ammunition transfer succeeds, on WeaponControl's
 // simulation thread. No input/pose/render callback creates audio processes.
 const auto skip=[](const char* reason){logf("ALPHA manual reload audio skipped: %s; instant reload retained",reason);return false;};
 if(!ready)return skip("native ABI unavailable");
 const auto base=image(),weapon=activeControllerWeapon(p);
 if(!weapon||ptr(weapon)!=base+gameRva(0x294a9e8,0x2a9bf48)||ptr(p.weapon+0x108)!=p.player)return skip("weapon owner changed");
 const auto identity=controllerWeaponIdentity(p,weapon);uint32_t generation{};
 if(!identity||!readField(weapon+0xbc,generation)||!generation||ptr(identity+8)!=weapon)return skip("weapon lifetime changed");
 const auto definition=reinterpret_cast<uintptr_t(*)(uintptr_t)>(base+gameRva(0x1431500,0x14fd7f0))(weapon);
 const auto prefixPtr=ptr(definition+0x18);char prefix[64]{};
 if(!prefixPtr||!readMemory(prefixPtr,prefix,sizeof(prefix))||!memchr(prefix,0,sizeof(prefix))||!prefix[0])return skip("weapon sound definition unavailable");
 const auto globals=ptr(base+gameRva(0x3e36290,0x3fe1070)),context=ptr(base+gameRva(0x3d84b18,0x3f36be8));uint32_t group{};
 // 3d84b18 is an OPTIONAL context override. Native weapon callers pass its
 // value even when zero, and SfxProcess copies it without dereferencing it.
 // Requiring a nonzero value silently suppressed normal single-player sound.
 const bool groupReadable=globals&&readField(globals+gameRva(0x48d8,0x49b8),group);
 if(!environmentReady(globals,ptr(base+gameRva(0x62bbd60,0x6467150)),groupReadable,group))return skip("sound metadata environment unavailable");
 const auto metadata=reinterpret_cast<uintptr_t(*)(uint32_t,uint32_t)>(base+gameRva(0x1676f80,0x1765790));
 // Constructor requires this default even for a valid sound. During streaming
 // or shutdown, fail quietly without affecting reload or starting an action.
 if(!metadata(hash("sfx-info-full-default"),group))return skip("default sound metadata not streamed");
 uint32_t sound{};char name[128]{};
 const bool legacy=lostLegacy();
 const char* bankPrefix=prefix;
 uint32_t type{};
 if(legacy&&readField(weapon+0x860,type)&&(type==0x08e26ab0||type==0xa573ed6d)){
  if(const auto* model=equippedLegacyGunModel(weapon))bankPrefix=legacyReloadPrefix(type,model->name,prefix);
 }
 const auto find=[&](const char* suffix){
  const bool launcherInsertion=legacy&&!std::strcmp(prefix,"china-lake")&&!std::strcmp(suffix,"reload-first-shell");
  const int n=std::snprintf(name,sizeof(name),"sfx-weapon-%s-%s",launcherInsertion?"china-gun":bankPrefix,suffix);
  if(n<=0||n>=int(sizeof(name)))return false;
  sound=hash(name);return sound&&metadata(sound,group)!=0;
 };
 const char* event=nullptr;
 if(kind==Event::Insertion)event=legacy?legacyInsertionEvent(bankPrefix,find):insertionEvent(find);
 else {
  const bool back=kind==Event::ChargeBack,bolt=manualBoltRifle(weapon);
  event=legacy?legacyStrokeEvent(bankPrefix,back,bolt,find):cockingEvent(back,bolt,find);
 }
 if(!event){logf("ALPHA manual reload audio unavailable prefix=%s; instant reload retained",prefix);return false;}
 if(!emitSound)return true;
 const auto process=emit(reinterpret_cast<Construct>(base+gameRva(0x1c690f0,0x1d86880)),reinterpret_cast<Spawn>(base+gameRva(0x16d1820,0x17c3790)),
  sound,{identity,generation},hash("root"),context);
 logf("ALPHA manual reload audio event=%s sound=%08x emitted=%d context=%p; weapon-attached, no animation",name,sound,process!=0,(void*)context);
 return process!=0;
}
bool play(const NativePlayerSample& p,Event event){return resolve(p,event,true);}
bool supportsCocking(const NativePlayerSample& p){return resolve(p,Event::ChargeBack,false)&&resolve(p,Event::ChargeRelease,false);}
}
