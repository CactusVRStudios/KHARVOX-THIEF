#include "controller_prompts.hpp"
#include "alpha_settings.hpp"
#include "scene_state.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <mutex>
#include <cstring>

namespace thief {namespace {
std::atomic<uint64_t> contextWord{},lastWheelPrompt{},lastMeleePrompt{};
std::atomic<uint64_t> lastLeftMelee{},lastLeftInteract{};
std::atomic<unsigned> shaftEpoch{};
LegacyJournalPromptScope journalScope;
ControllerPromptContext currentContext(){
 const auto v=contextWord.load(std::memory_order_acquire);
 return unpackControllerPromptContext(v,GetTickCount64());
}
void translatedSymbol(safetyhook::Context& registers){
 const auto c=currentContext();if(!c.active)return;
 const bool journal=c.route==InputRoute::CinematicActions&&journalScope.observe(uint32_t(registers.rdi));
 // Verified native AS3 symbol-conversion callback. Native conversion has
 // finished into its OWN 256-byte stack buffer. The following native code
 // computes the length and copies it synchronously into Iggy. Never touch
 // shared localization data, movies, bindings or Iggy-owned strings.
 char original[128]{};
 if(!readMemory(registers.rsp+0x50,original,sizeof(original)))return;
 const auto* end=static_cast<const char*>(memchr(original,0,sizeof(original)));if(!end)return;
 const std::string_view before(original,size_t(end-original));
 if(c.scriptedGameplay){
  if(shaftAction(c,uint32_t(registers.rdi),before))shaftEpoch.store(1u+c.meleeHintEpoch);
  else if(nativePromptFace(before)==XINPUT_GAMEPAD_Y||before=="key_e")shaftEpoch.store(0);
 }
 const auto left=leftFacePrompt(c,uint32_t(registers.rdi),before);
 if(left){
  auto& stamp=left==XINPUT_GAMEPAD_X?lastLeftMelee:lastLeftInteract;
  stamp.store((uint64_t(c.meleeHintEpoch)<<32)|uint32_t(GetTickCount64()),std::memory_order_release);
 }
 if(physicalMeleeSymbol(c,uint32_t(registers.rdi),before))
  lastMeleePrompt.store((uint64_t(c.meleeHintEpoch)<<32)|uint32_t(GetTickCount64()),std::memory_order_release);
 if(wheelActionPrompt(uint32_t(registers.rdi),before)&&
    (c.route==InputRoute::CinematicActions||c.route==InputRoute::Gameplay||c.route==InputRoute::Puzzle))
  lastWheelPrompt.store(GetTickCount64(),std::memory_order_relaxed);
 std::array<char,128> result{};const bool changed=remapControllerPrompt(before,c,result,uint32_t(registers.rdi),journal);
 if(changed)memcpy(reinterpret_cast<void*>(registers.rsp+0x50),result.data(),strlen(result.data())+1);
 // Bounded evidence of actual symbols; no per-frame log spam or user text.
 if(before.size()>64)return;
 static std::mutex mutex;static std::array<uint64_t,96> seen{};static size_t count{};
 const uint64_t key=uint32_t(registers.rdi)|(uint64_t(c.route)<<32)|(uint64_t(c.profiles[0])<<36)|(uint64_t(c.profiles[1])<<40)|(uint64_t(c.swordDuel)<<44);
 std::lock_guard lock(mutex);if(count>=seen.size()||std::find(seen.begin(),seen.begin()+count,key)!=seen.begin()+count)return;
 seen[count++]=key;
 logf("VR prompt symbol action=%08x route=%u profiles=%u/%u native='%s' shown='%s' remapped=%d",
  uint32_t(registers.rdi),unsigned(c.route),unsigned(c.profiles[0]),unsigned(c.profiles[1]),original,changed?result.data():original,changed);
}
}
WORD publishControllerPromptContext(InputRoute route,const hands::Snapshot& sample,uint64_t now,bool ropeContact,bool ledgeAction,bool meleeHint,NativeObjectIdentity actor,bool scriptedGameplay,bool swordDuel,bool swapHands){
 const bool active=sample.focused&&sample.tick&&now>=sample.tick&&now-sample.tick<=100;
 // Serialized by the input poll mutex. A cinematic hint can be created once
 // while OpenXR briefly reports Unknown and retained by the native HUD.
 static uint64_t session{};
 static uint64_t bindings{};
 static NativeObjectIdentity lastActor{};
 static uint16_t meleeEpoch{};
 static bool previousMelee{},previousActive{},previousScript{},previousDuel{};
 static InputRoute lastRoute{};
 static std::array<hands::Profile,2> lastKnown{};
 if(session!=sample.session)lastKnown={};
 std::array profiles{sample.hands[0].profile,sample.hands[1].profile};
 for(unsigned hand=0;hand<profiles.size();++hand){
  if(active&&knownPromptProfile(profiles[hand]))lastKnown[hand]=profiles[hand];
  else if(route==InputRoute::CinematicActions&&profiles[hand]==hands::Profile::Unknown)
   profiles[hand]=lastKnown[hand];
 }
 ControllerPromptContext context{route,profiles,active,ropeContact,ledgeAction,meleeHint&&actor.valid()};
 context.scriptedGameplay=scriptedGameplay;
 context.swordDuel=swordDuel;
 context.swappedSticks=swapHands&&alphaSettings().leftLayout!=AlphaSettings::LeftLayout::StandardSticks;
 context.swappedFaces=swapHands&&alphaSettings().leftLayout==AlphaSettings::LeftLayout::Full;
 const bool eligible=physicalMeleeHintContext(context);
 if(active&&(!previousActive||scriptedGameplay!=previousScript||swordDuel!=previousDuel||route!=lastRoute||eligible!=previousMelee||session!=sample.session||bindings!=sample.bindingsEpoch||lastActor!=actor))meleeEpoch=(meleeEpoch+1)&0x3fff;
 previousDuel=swordDuel;
 previousScript=scriptedGameplay;previousActive=active;lastRoute=route;
 previousMelee=eligible;session=sample.session;bindings=sample.bindingsEpoch;lastActor=actor;
 context.meleeHintEpoch=meleeEpoch;
 const auto v=packControllerPromptContext(context,now);
 contextWord.store(v,std::memory_order_release);
 if(!active||!actor.valid())return 0;
 if(scriptedGameplay&&route==InputRoute::Gameplay&&shaftEpoch.load()==1u+meleeEpoch)return XINPUT_GAMEPAD_X;
 if(!meleeButtonRoute(route))return 0;
 return freshLeftFacePrompt(meleeEpoch,lastLeftMelee.load(std::memory_order_acquire),lastLeftInteract.load(std::memory_order_acquire),now);
}
const char* currentPhysicalMeleeHint(uint64_t now){
 const auto c=unpackControllerPromptContext(contextWord.load(std::memory_order_acquire),now);
 return physicalMeleeHintText(c,lastMeleePrompt.load(std::memory_order_acquire),now);
}
uint64_t wheelPromptTick(){return lastWheelPrompt.load(std::memory_order_relaxed);}
bool legacyJournalTutorial(NativeObjectIdentity actor,NativeObjectIdentity camera,uint64_t session,uint64_t bindings){
 return journalScope.update(actor,camera,session,bindings);
}
void installControllerPrompts(){
 if(!alphaEnabled()||alphaFlatTestEnabled())return;
 static std::once_flag once;std::call_once(once,[]{
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  constexpr unsigned char expected[]{0xe8,0xa8,0xfc,0x17,0x00,0x48,0x8b,0xce,0xff,0x15,0xff,0x48,0xf9,0x00};
  unsigned char bytes[sizeof(expected)]{};
  constexpr unsigned char legacy[]{0xe8,0xb8,0xb0,0x19,0x00,0x48,0x8b,0xce,0xff,0x15,0x97,0x44,0x00,0x01};
  if(!readMemory(base+gameRva(0x14fec03,0x15d3073),bytes,sizeof(bytes))||memcmp(bytes,lostLegacy()?legacy:expected,sizeof(bytes))){logf("VR controller prompt signature mismatch; original symbols retained");return;}
  auto hook=safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x14fec08,0x15d3078)),translatedSymbol);
  if(!hook){logf("VR controller prompt hook failed; original symbols retained");return;}
  new safetyhook::MidHook(std::move(hook));
  logf("VR controller prompt adapter installed: native Flash symbols, Quest/Index, input-route aware");
 });
}
}
