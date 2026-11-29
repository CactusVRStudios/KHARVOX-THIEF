#include "focus_vignette_policy.hpp"
#include <cstdio>
#include <cstring>
#include <limits>

int main(){
 unsigned failures{};auto expect=[&](bool ok,const char* name){if(!ok){++failures;std::printf("FAIL %s\n",name);}};
 // GPU-bound capture from the paused keycard interaction, 13 Nov 2026.
 std::array<float,112> captured{};
 for(unsigned i=0;i<captured.size();++i)captured[i]=float(i)*.03125f;
 captured[44]=1.f;captured[45]=1.869158983f;captured[46]=2.366698265f;captured[47]=2.688933611f;
 captured[48]=captured[49]=captured[50]=.133208483f;captured[51]=0.f;
 captured[68]=1.f/2496.f;captured[69]=1.f/2688.f;captured[70]=2496.f;captured[71]=2688.f;
 const auto original=captured;
 for(unsigned eye=0;eye<2;++eye){
  auto c=original;
  expect(thief::suppressNativeFocusVignette(c,true,false,false),"active reach removes ellipse in either eye");
  expect(c[44]<=.5f,"native shader branch bypassed");
  c[44]=original[44];expect(std::memcmp(c.data(),original.data(),sizeof(c))==0,"all colour, health, depth, blur, movie and other constants preserved byte-for-byte");
 }
 for(unsigned flags=0;flags<8;++flags){
  auto c=original;const bool focus=flags&1,cinema=flags&2,baseline=flags&4;
  if(focus&&!cinema&&!baseline)continue;
  expect(!thief::suppressNativeFocusVignette(c,focus,cinema,baseline)&&c==original,"ordinary gameplay, cinema and baseline not altered");
 }
 for(unsigned failure=0;failure<5;++failure){
  auto c=original;
  if(failure==0)c[44]=0;
  if(failure==1)c[46]=std::numeric_limits<float>::quiet_NaN();
  if(failure==2)c[68]=0;
  if(failure==3)c[71]=26880;
  if(failure==4)c[47]=-1;
  const auto before=c;
  expect(!thief::suppressNativeFocusVignette(c,true,false,false)&&std::memcmp(c.data(),before.data(),sizeof(c))==0,"disabled/malformed buffer fails closed without partial writes");
 }
 std::printf("focus vignette policy: %s\n",failures?"FAILED":"passed");return failures?1:0;
}
