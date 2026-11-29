#pragma once
#include <windows.h>
#include <Xinput.h>
#include <array>
#include <cstdint>

namespace thief {
// Digital edges and deliberate analog excursions select a source. The selected
// source still sends its original analog values, including fine movements.
class CinemaPadSelector {
 struct History {bool connected{};uint32_t held{};};
 std::array<History,5> history{};
 int owner=-1;
 static uint32_t controls(const XINPUT_GAMEPAD& p,uint32_t previous){
  uint32_t bits=p.wButtons;
  const int axes[]{p.bLeftTrigger,p.bRightTrigger,p.sThumbLX,-int(p.sThumbLX),
   p.sThumbLY,-int(p.sThumbLY),p.sThumbRX,-int(p.sThumbRX),p.sThumbRY,-int(p.sThumbRY)};
  for(unsigned i=0;i<std::size(axes);++i){
   const uint32_t mask=1u<<(16+i);
   const int threshold=i<2?((previous&mask)?20:40):((previous&mask)?6500:10000);
   if(axes[i]>threshold)bits|=mask;
  }
  return bits;
 }
public:
 int choose(const XINPUT_STATE* xbox,const bool* connected,const XINPUT_STATE& frame,bool hasFrame,bool focused){
  int fallback=-1,active=-1;
  for(int i=0;i<5;++i){
   const bool present=i==4?hasFrame:connected[i];
   auto& previous=history[i];
   if(!present){previous={};continue;}
   if(fallback<0)fallback=i;
   const auto& pad=i==4?frame.Gamepad:xbox[i].Gamepad;
   const auto held=controls(pad,previous.held);
   if(focused&&(held&~previous.held)&&(active<0||i==owner))active=i;
   previous={true,held};
  }
  if(active>=0)owner=active;
  else if(owner<0||!history[owner].connected)owner=fallback;
  return owner;
 }
};
}
