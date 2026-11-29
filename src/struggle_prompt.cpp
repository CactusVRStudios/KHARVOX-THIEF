#include "struggle_prompt.hpp"
#include "scene_state.hpp"
#include <safetyhook.hpp>
#include <array>
#include <memory>
#include <mutex>
namespace thief {namespace {
std::mutex promptMutex;
StrugglePromptSample published;
struct Update {uintptr_t action{},player{};uint32_t generation{};bool query{};};
// Observe the native action without calling it a second time or altering its
// animation, input result or escape conditions. Publish only after its update.
thread_local std::array<Update,4> stack;
thread_local unsigned depth{};
void beginUpdate(safetyhook::Context& c){
 const auto slot=depth++;if(slot>=stack.size())return;
 auto& s=stack[slot];s={};s.action=c.rsi;
 if(!readField(c.rsi+8,s.player)||!readField(s.player+0xbc,s.generation))s={};
}
void escapeQuery(safetyhook::Context& c){
 if(!depth||depth>stack.size()||uint32_t(c.rdx)!=0x83409d18||c.r8)return;
 auto& s=stack[depth-1];if(s.action==c.rsi&&s.player==c.rbx)s.query=true;
}
void endUpdate(safetyhook::Context& c){
 if(!depth)return;const auto slot=--depth;if(slot>=stack.size())return;
 const auto s=stack[slot];stack[slot]={};if(s.action!=c.rsi||!s.player||!s.generation)return;
 const auto scene=observeScene();const auto player=observeNativePlayer(scene.manager,false);
 if(player.player!=s.player||player.generation!=s.generation)return;
 const auto now=GetTickCount64();const bool active=s.query&&scene.kind==NativeScene::GameplayCandidate;
 std::lock_guard lock(promptMutex);
 if(active&&(!published.active||published.handle!=player.handle||published.generation!=player.generation||now-published.tick>=250))
  logf("VR struggle prompt active: owned native grapple-escape query; Quest X / Index left A");
 published={player.handle,player.generation,now,active};
}
}
bool nativeStrugglePromptActive(uint64_t now){
 StrugglePromptSample s;{std::lock_guard lock(promptMutex);s=published;}
 if(!freshStrugglePrompt(s,s.handle,s.generation,now))return false;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return false;
 const auto player=observeNativePlayer(scene.manager,false);
 return freshStrugglePrompt(s,player.handle,player.generation,now);
}
void installStrugglePrompt(){
 if(!alphaEnabled()||alphaFlatTestEnabled())return;
 static std::once_flag once;std::call_once(once,[]{
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  struct Gate {uintptr_t rva;const char* bytes;size_t size;safetyhook::MidHookFn callback;};
  // Player::Grapple vtable slot4: both native grapple-escape branches,
  // not the generic "melee-button-prompt" or every melee/rope state.
  const Gate gates[]{
   {gameRva(0x11babdd,0x125c90d),lostLegacy()?"\x48\x8b\x5e\x08\x48\x8b\x8b\x68\x1f\x00\x00":"\x48\x8b\x5e\x08\x48\x8b\x8b\x08\x1d\x00\x00",11,beginUpdate},
   {gameRva(0x11baf32,0x125cc62),lostLegacy()?"\xe8\x69\xb0\x5d\x00\x84\xc0\x74\x6d":"\xe8\x39\x95\x58\x00\x84\xc0\x74\x6d",9,escapeQuery},
   {gameRva(0x11bb056,0x125cd86),lostLegacy()?"\xe8\x45\xaf\x5d\x00\x84\xc0\x74\x12":"\xe8\x15\x94\x58\x00\x84\xc0\x74\x12",9,escapeQuery},
   {gameRva(0x11baf75,0x125cca5),lostLegacy()?"\x48\x8b\x8c\x24\x50\x09\x00\x00\x48\x33\xcc":"\x48\x8b\x8c\x24\x40\x09\x00\x00\x48\x33\xcc",11,endUpdate}
  };
  for(const auto& g:gates){unsigned char bytes[16]{};if(!readMemory(base+g.rva,bytes,g.size)||memcmp(bytes,g.bytes,g.size)){
   logf("VR struggle prompt signature mismatch rva=%llx; observer disabled",g.rva);return;
  }}
  std::array<safetyhook::MidHook,4> hooks;
  for(size_t i=0;i<hooks.size();++i){hooks[i]=safetyhook::create_mid(reinterpret_cast<void*>(base+gates[i].rva),gates[i].callback);
   if(!hooks[i]){logf("VR struggle prompt hook failed rva=%llx; observer rolled back",gates[i].rva);return;}
  }
  new std::array<safetyhook::MidHook,4>(std::move(hooks));
  logf("VR struggle prompt observer installed: native action/query/exit, owned player, no input bypass");
 });
}
}
