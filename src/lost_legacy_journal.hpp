#pragma once
#include "native_identity.hpp"
#include "motion_mapping.hpp"
#include <atomic>
#include <string_view>

namespace thief {
constexpr uint32_t journalOpenAction=0x196823b2, carHornAction=0x1ec3e426;
enum class LegacyJournalMode { Off, OnFoot, Driver, Tutorial };
enum class LegacyJournalIntent { None, Open, Horn };
inline LegacyJournalMode legacyJournalMode(InputRoute route,std::string_view playerState,bool walking,bool mapHint){
 if(route==InputRoute::CinematicActions&&mapHint)return LegacyJournalMode::Tutorial;
 if(route==InputRoute::Vehicle&&playerState==".?AVDrive@Player@@")return LegacyJournalMode::Driver;
 if(walking&&focusStickRoute(route))return LegacyJournalMode::OnFoot;
 return LegacyJournalMode::Off;
}
class LegacyJournalPromptScope {
 NativeObjectIdentity actor{},camera{};
 uint64_t session{},bindings{},serial{};
 std::atomic<uint64_t> token{};
public:
 // One input poller changes the scope. The HUD may produce its symbol once,
 // asynchronously, several seconds before the player answers it.
 bool update(NativeObjectIdentity nextActor,NativeObjectIdentity nextCamera,uint64_t xrSession,uint64_t epoch){
  if(actor!=nextActor||camera!=nextCamera||session!=xrSession||bindings!=epoch){
   actor=nextActor;camera=nextCamera;session=xrSession;bindings=epoch;
   token.store(actor.valid()?(++serial<<1):0,std::memory_order_release);
  }
  return (token.load(std::memory_order_acquire)&1)!=0;
 }
 bool observe(uint32_t action){
  if(action!=journalOpenAction)return false;
  auto scope=token.load(std::memory_order_acquire);
  return scope&&((scope&1)||token.compare_exchange_strong(scope,scope|1));
 }
};

class LegacyJournalClick {
 LegacyJournalMode mode{};
 NativeObjectIdentity owner{};
 uint64_t session{},bindings{},pressed{},openUntil{},lastPoll{},openFrame{};
 bool armed{},down{},delivered{};
public:
 LegacyJournalIntent update(LegacyJournalMode next,NativeObjectIdentity actor,uint64_t xrSession,uint64_t epoch,
                            bool ready,bool left,bool right,uint64_t now){
  if(!ready||!actor.valid()||next==LegacyJournalMode::Off||mode!=next||actor!=owner||
     session!=xrSession||bindings!=epoch||now<lastPoll){
   *this={};mode=next;owner=actor;session=xrSession;bindings=epoch;
  }
  lastPoll=now;
  if(!ready||!actor.valid()||mode==LegacyJournalMode::Off)return LegacyJournalIntent::None;
  if(right){armed=down=delivered=false;openUntil=0;return LegacyJournalIntent::None;}
  if(left){
   if(!armed)return LegacyJournalIntent::None;
   if(!down){down=true;pressed=now;openUntil=0;delivered=false;}
   if(mode==LegacyJournalMode::Driver&&now-pressed>=350)return LegacyJournalIntent::Horn;
  }else{
   if(down&&now-pressed<350){openUntil=now+90;delivered=false;}
   down=false;armed=true;
  }
  return now<openUntil?LegacyJournalIntent::Open:LegacyJournalIntent::None;
 }
 // Native callers may read one press several times within an input frame.
 bool supplies(LegacyJournalIntent intent,uint32_t action,uint64_t frame,uint64_t now){
  if(now<lastPoll||now-lastPoll>100)return false;
  if(intent==LegacyJournalIntent::Horn)return action==carHornAction;
  if(intent!=LegacyJournalIntent::Open||action!=journalOpenAction||now>=openUntil)return false;
  if(!delivered){openFrame=frame;delivered=true;}
  return openFrame==frame;
 }
};
}
