#pragma once
#include <array>
#include <cstdint>
#include <string_view>
namespace thief {struct NativePlayerSample;}
namespace thief::reload_audio {
// The engine's weapon effect path (u4+2660d0) uses this prefix and these
// suffixes. Resolve against live metadata; never borrow another gun's sound.
inline constexpr std::array insertionEvents{
 "clip-insert", "insert-round-clip", "cylinder-reload", "insert-round",
 "pump-forward", "breech-close", "grab", "ammo-pickup"};
template<class Find> const char* insertionEvent(Find&& find){
 for(const char* event:insertionEvents)if(find(event))return event;
 return nullptr;
}
template<class Find> const char* cockingEvent(bool back,bool bolt,Find&& find){
 const char* event=bolt?(back?"bolt-open":"bolt-close"):(back?"charge-back":"charge-release");
 return find(event)?event:nullptr;
}
inline const char* legacyReloadPrefix(uint32_t type,std::string_view model,const char* native){
 // Two equipped variants name another pistol's audio definition. Their
 // model manifests stream these banks when no other sidearm is loaded.
 if(type==0x08e26ab0&&model=="beretta-pistol"&&std::string_view(native)=="colt-1911")return "cougar";
 if(type==0xa573ed6d&&model=="pistol-glock-nadine"&&std::string_view(native)=="cougar")return "glock";
 return native;
}
// The bank's own event table and the TLL audio metadata both identify
// these samples. Some charge events exist in metadata but contain no grains.
template<class Find> const char* legacyStrokeEvent(std::string_view prefix,bool back,bool bolt,Find&& find){
 if(prefix=="aug-90"||prefix=="shotgun-auto"||prefix=="veresk"){
  const char* event=back?"clip-eject":"clip-insert";
  return find(event)?event:nullptr;
 }
 return cockingEvent(back,bolt&&prefix!="rpa",find);
}
template<class Find> const char* legacyInsertionEvent(std::string_view prefix,Find&& find){
 const char* event=nullptr;
 if(prefix=="china-lake")event="reload-first-shell";
 else if(prefix=="rpg")event="gun-reload";
 else if(prefix=="pistol-shotgun")event="insert-round";
 if(event&&find(event))return event;
 return insertionEvent(find);
}
inline bool automaticBoltSound(uint32_t sound,bool legacy=false){
 return sound==0xb74cccce||sound==0x4793c6ac||sound==0xe344c911||
        (legacy&&(sound==0xf3ffba61||sound==0xfe848c21));
}
struct alignas(16) Handle {uintptr_t node{};uint32_t generation{},padding{};};
struct alignas(16) SpawnInfo {std::array<unsigned char,0x280> bytes{};};
using Construct=void*(*)(void*,uint32_t,const Handle*,uint32_t,uint32_t,int,const Handle*,const uintptr_t*);
using Spawn=uintptr_t(*)(void*,void*);
inline bool environmentReady(uintptr_t globals,uintptr_t processType,bool groupReadable,uint32_t group){
 return globals&&processType&&groupReadable&&group;
}
// Same audio-only ABI as the native weapon sounds. Spawn copies the description
// synchronously; the engine owns the resulting SfxProcess and its lifetime.
inline uintptr_t emit(Construct construct,Spawn spawn,uint32_t sound,Handle owner,uint32_t joint,uintptr_t context){
 SpawnInfo info;const Handle none{};
 return spawn(construct(&info,sound,&owner,0,joint,3,&none,&context),nullptr);
}
void install();
enum class Event {Insertion,ChargeBack,ChargeRelease};
bool play(const NativePlayerSample& player,Event event=Event::Insertion);
bool supportsCocking(const NativePlayerSample& player);
}
