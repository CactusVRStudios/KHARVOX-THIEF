#pragma once
#include <cstdint>
#include <string_view>
#include "native_identity.hpp"
namespace thief::cheats {
enum Option : unsigned { God=1, InfiniteAmmo=2, NoReload=4, Stealth=8 };
// A tiny versioned, atomic sidecar: no JSON parsing or disk IO in game hooks.
inline bool parseControls(std::string_view text,unsigned& mask){
 constexpr std::string_view header="KHARVOX_CHEATS_1 ";
 if(!text.starts_with(header)||text.size()<header.size()+4)return false;
 unsigned value{};
 for(unsigned i=0;i<4;++i){const char c=text[header.size()+i];if(c!='0'&&c!='1')return false;value|=unsigned(c=='1')<<i;}
 for(char c:text.substr(header.size()+4))if(c!='\r'&&c!='\n')return false;
 mask=value;return true;
}
// Own only an enabled override. Turning it off restores the original byte,
// not a hard-coded zero (native bonus modes/scripts may already own it).
struct FlagLease {
 bool owned{};uint8_t saved{};
 template<class Read,class Compare> bool update(bool enabled,Read read,Compare compare){
  uint8_t current{};if(!read(current))return false;
  if(enabled){
   if(!owned){saved=current;owned=true;}
   if(current!=1&&!compare(current,1))return false;
  }else if(owned){
   if(current==1&&saved!=1&&!compare(1,saved))return false;
   owned=false;
  }
  return true;
 }
};
inline bool suppressVision(unsigned mask,NativeObjectIdentity local,NativeObjectIdentity target){
 return (mask&Stealth)&&local.valid()&&target==local;
}
}
