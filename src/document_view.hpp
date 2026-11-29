#pragma once
#include "gameplay_observer.hpp"
#include "document_input_policy.hpp"
#include "game_binary.hpp"
#include <windows.h>

namespace thief {
constexpr bool documentPlayerState(std::string_view state){
 return state==".?AVInvestigate@Player@@"||state==".?AVJournal@Player@@";
}
struct DocumentView {uintptr_t controller{};bool active{},text{},transition{},journal{},pages{};};
// TLL's phone and map share JournalController. Its state layout and album
// controls differ from U4's book. Both views use the physical prop.
template<class Read> inline DocumentView observeLegacyPhone(const NativePlayerSample& p,uintptr_t base,Read read){
 if(!p.rootValid||!p.player||std::string_view(p.state)!=".?AVJournal@Player@@")return {};
 uintptr_t state{},controller{},type{},owner{},current{};
 if(!read(p.player+0x4a70,state)||!state||!read(state,type)||type!=base+0x2a2aee0||
    !read(state+8,owner)||owner!=p.player||
    !read(p.player+0x1ef8,controller)||!controller||!read(controller,type)||type!=base+0x2a2bff0||
    !read(controller+0x108,owner)||owner!=p.player||
    !read(p.player+0x1ef8,current)||current!=controller||!read(p.player+0x4a70,current)||current!=state)return {};
 return {controller,true,false,false,true,false};
}
// A note's pickup/put-away runs as Script, owned by the generic full-body
// controller. Prove its CURRENT script process belongs to a ConversationPiece
// interacting with this actor. A stale Investigate allocation/phase is not proof.
inline DocumentView observeDocumentScript(const NativePlayerSample& p,bool legacy){
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 auto read=[]<class T>(uintptr_t address,T& value){SIZE_T n{};return address&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),&value,sizeof(value),&n)&&n==sizeof(value);};
 auto handle=[&](uintptr_t address){uintptr_t node{},obj{};uint32_t generation{},actual{};
  return read(address,node)&&node&&read(address+8,generation)&&generation&&read(node+8,obj)&&obj&&
   read(obj+0xbc,actual)&&actual==generation?obj:uintptr_t{};};
 uintptr_t full{},vt{},actions{},sentinel{},task{},owner{};uint32_t stage{},type{};
 const uintptr_t component=p.player+(legacy?0x1e70:0x1c10);
 if(!read(component,full)||!full||!read(full,vt)||vt!=base+(legacy?0x2a3b608:0x28edfb0)||handle(full+0x10)!=p.player||
    !read(full+0x250,vt)||vt!=base+(legacy?0x2a3b5d8:0x28ee050)||!read(full+0x358,owner)||owner!=p.player||
    !read(full+0x360,actions)||!read(actions+0x120,sentinel)||!read(sentinel,task)||task==sentinel||
    !read(task+0x28,owner)||owner!=full+0x250||!read(task+0x18,stage)||stage<1||stage>3||
    !read(task+0x1c,type)||type!=0)return {};
 const auto process=handle(full+0x38);uintptr_t parentNode{},item{},itemNode{};
 if(!process||!read(process,vt)||vt!=base+(legacy?0x2b8b8e8:0x2a34b28)|| // SsTrackGroupProcess
    !read(process+0x80,parentNode)||!parentNode||!read(parentNode+8,item)||!item||
    !read(item,vt)||vt!=base+(legacy?0x29b7400:0x286ee48)|| // ConversationPiece
    !read(item+0xa8,itemNode)||itemNode!=parentNode||handle(item+(legacy?0x570:0x530))!=p.player)return {};
 // The actor can leave the action while its process and item are being read.
 uintptr_t current{};
 if(!read(component,current)||current!=full||handle(full+0x38)!=process)return {};
 return {full,true,false,true,false};
}
// Read only the controller belonging to the current actor. Allocated reader
// components and stale flags after putting an item away are not an action.
inline DocumentView observeDocument(const NativePlayerSample& p){
 if(!p.player||!p.rootValid)return {};
 const bool legacy=lostLegacy();
 const bool script=std::string_view(p.state)==".?AVScript@Player@@";
 if(!script&&!documentPlayerState(p.state))return {};
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 auto read=[]<class T>(uintptr_t address,T& value){SIZE_T n{};return address&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),&value,sizeof(value),&n)&&n==sizeof(value);};
 for(bool journal:{false,true}){
  if(legacy&&journal)continue; // Chloes phone has its own controller phases.
  if(!script&&(journal!=(std::string_view(p.state)==".?AVJournal@Player@@")))continue;
  uintptr_t ctrl{},vt{},owner{};unsigned char text{};
  if(!read(p.player+(journal?0x1c98:gameRva(0x1da0,0x2000)),ctrl)||!read(ctrl,vt)||vt!=base+(journal?0x28ddcf8:gameRva(0x28dc300,0x2a29a48))||
     !read(ctrl+0x108,owner)||owner!=p.player||!read(ctrl+(journal?0x6e0:0x218),text)||text>1)continue;
  if(script){
   // Native script-list ownership (same list queried by Investigate::Done).
   // Never turn an arbitrary animated Script/cutscene into first person.
   uintptr_t actions{},sentinel{},task{},taskOwner{};uint32_t stage{},type{};
   if(!read(ctrl+0x110,actions)||!read(actions+0x120,sentinel)||!read(sentinel,task)||task==sentinel||
      !read(task+0x28,taskOwner)||taskOwner!=ctrl||!read(task+0x18,stage)||stage<1||stage>3||
      !read(task+0x1c,type)||type>7)continue;
  }
  uint32_t phase{};
  const bool pages=journal&&!script&&!text&&read(ctrl+0x2e8,phase)&&journalPageInput(journal,bool(text),script,phase);
  return {ctrl,true,bool(text),script,journal,pages};
 }
 return script?observeDocumentScript(p,legacy):DocumentView{};
}
}
