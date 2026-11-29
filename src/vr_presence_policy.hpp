#pragma once
#include <cstdint>
namespace thief {
// Tracking only gates input. It never owns or synthesizes a pause/resume.
// Per-hand availability belongs to the controller mapper, not this global gate.
struct VrPresencePolicy {
 bool ready{},rawReady{};uint64_t stableAt{},updatedAt{};
 void tracking(bool available,uint64_t now){
  updatedAt=now;
  if(!available){stableAt=0;ready=false;}
  else{if(!rawReady||!stableAt||now<stableAt)stableAt=now;ready=now-stableAt>=100;}
  rawReady=available;
 }
 bool blocked()const{return !ready;}
 void expire(uint64_t now){
  if(!updatedAt||now<updatedAt||now-updatedAt>250)tracking(false,now);
 }
};
}
