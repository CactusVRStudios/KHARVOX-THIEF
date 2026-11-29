#include "cheats_policy.hpp"
#include <Windows.h>
#include <array>
#include <fstream>
#include <vector>
#include <string>
#include <stdexcept>
#include <cstdio>
using namespace thief::cheats;
void check(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
std::vector<char> file(const char* path){std::ifstream f(path,std::ios::binary);return {(std::istreambuf_iterator<char>(f)),{}};}
int main(){try{
 for(unsigned expected=0;expected<16;++expected){
  std::string text="KHARVOX_CHEATS_1 ";for(unsigned i=0;i<4;++i)text+=expected&(1u<<i)?'1':'0';unsigned got=99;
  check(parseControls(text+"\n",got)&&got==expected,"independent option bits");
 }
 for(auto text:{"","KHARVOX_CHEATS_1 111","KHARVOX_CHEATS_2 1111","KHARVOX_CHEATS_1 true","KHARVOX_CHEATS_1 1002","KHARVOX_CHEATS_1 1111x","KHARVOX_CHEATS_1 11111"}){
  unsigned got=5;check(!parseControls(text,got)&&got==5,"malformed/partial file must preserve current options");
 }
 for(uint8_t original:{0,1,2}){
  FlagLease lease;uint8_t value=original;unsigned writes{};
  auto read=[&](uint8_t& out){out=value;return true;};
  auto cas=[&](uint8_t expect,uint8_t set){if(value!=expect)return false;value=set;++writes;return true;};
  check(lease.update(false,read,cas)&&!writes&&value==original,"off never changes native state");
  check(lease.update(true,read,cas)&&value==1,"enable");auto count=writes;
  check(lease.update(true,read,cas)&&writes==count,"unchanged flag needs no write");
  value=0;check(lease.update(true,read,cas)&&value==1,"level reset retains requested option");
  check(lease.update(false,read,cas)&&value==original&&!lease.owned,"disable restores previous native value");
  lease.update(true,read,cas);value=3;lease.update(false,read,cas);check(value==3,"external change not overwritten on disable");
 }
 FlagLease failed;uint8_t value=0;
 check(!failed.update(true,[&](uint8_t& v){v=value;return true;},[](uint8_t,uint8_t){return false;}),"CAS failure handled");
 check(failed.update(false,[&](uint8_t& v){v=value;return true;},[](uint8_t,uint8_t){return false;})&&!failed.owned,"failed write can be disabled");
 const thief::NativeObjectIdentity local{123,7};
 check(suppressVision(Stealth,local,local),"local vision suppressed");
 check(!suppressVision(0,local,local)&&!suppressVision(Stealth,local,{123,8})&&!suppressVision(Stealth,local,{456,7})&&!suppressVision(Stealth,{},{}),"off, recycled handle and NPC targets unchanged");
 // Run original native conditional branches in private memory. No game or
 // trainer process is opened. Stubs only translate branch targets to bools.
 auto* image=(unsigned char*)VirtualAlloc(nullptr,0x3c6b000,MEM_RESERVE,PAGE_READWRITE);check(image,"reserve");
 for(size_t rva:{0xd51000u,0x1451000u,0x2eff000u,0x3c6a000u})check(VirtualAlloc(image+rva,4096,MEM_COMMIT,PAGE_READWRITE),"commit");
 auto god=file("research/cheats-r055/god-branch.bin"),reload=file("research/cheats-r055/no-reload-branch.bin");
 check(god.size()==0x2a&&reload.size()==9,"verified native fixtures");
 memcpy(image+0xd51371,god.data(),god.size());memcpy(image+0x14518a5,reload.data(),reload.size());
 const unsigned char yes[]{0xb8,1,0,0,0,0x5f,0xc3},no[]{0x31,0xc0,0x5f,0xc3};
 memcpy(image+0xd516f9,yes,sizeof(yes));memcpy(image+0xd5139b,no,sizeof(no));
 memcpy(image+0x14518c3,yes,sizeof(yes));memcpy(image+0x14518ae,no,sizeof(no));
 // Save RDI, set DIL=0 as in the native God branch, then jump to fixture.
 const unsigned char entry[]{0x57,0x31,0xff,0xe9,0,0,0,0};
 auto entryAt=[&](size_t at,size_t target){memcpy(image+at,entry,sizeof(entry));int32_t d=int32_t(target-(at+sizeof(entry)));memcpy(image+at+4,&d,4);};
 entryAt(0xd51360,0xd51371);entryAt(0x1451890,0x14518a5);
 DWORD old{};check(VirtualProtect(image+0xd51000,4096,PAGE_EXECUTE_READ,&old)&&VirtualProtect(image+0x1451000,4096,PAGE_EXECUTE_READ,&old),"protect");
 FlushInstructionCache(GetCurrentProcess(),image,0x3c6b000);
 for(unsigned mask=0;mask<8;++mask){image[0x2effe23]=!!(mask&God);image[0x2effd65]=!!(mask&InfiniteAmmo);image[0x2effd68]=!!(mask&NoReload);
  check(reinterpret_cast<int(*)()>(image+0xd51360)()==!!(mask&God),"native invincibility branch is independent");
  check(reinterpret_cast<int(*)()>(image+0x1451890)()==!!(mask&NoReload),"native no-reload branch is independent");
 }
 VirtualFree(image,0,MEM_RELEASE);
 puts("Cheats: controls, reversible flags/reset, player generations and independent native God/No Reload branches passed.");return 0;
}catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
