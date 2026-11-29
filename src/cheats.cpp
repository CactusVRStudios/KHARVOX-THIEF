#include "cheats.hpp"
#include "cheats_policy.hpp"
#include "scene_state.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <array>
#include <mutex>
#include <string>
#include <intrin.h>
namespace thief::cheats {namespace {
std::atomic<unsigned> options{};
std::atomic<bool> ready{};
std::atomic_flag polling=ATOMIC_FLAG_INIT;
std::array<FlagLease,3> leases;
const uintptr_t flags[]{gameRva(0x2effe23,0x3eceb63),gameRva(0x2effd65,0x3eceaa5),gameRva(0x2effd68,0x3eceaa8)};
uintptr_t base(){return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}
template<class T>bool read(uintptr_t p,T& out){return readField(p,out);}
NativeObjectIdentity localPlayer(){
 NativeObjectIdentity manager{},player{};
 if(!read(base()+gameRva(0x68af530,0x697ad50),manager))return {};
 auto safeRead=[](uintptr_t p,auto& v){return read(p,v);};
 const auto object=resolveNativeIdentity(manager,safeRead);
 if(!object||!read(object+0x3c0,player))return {};
 const auto actor=resolveNativeIdentity(player,safeRead);uintptr_t vt{};
 if(!actor||!read(actor,vt)||vt!=base()+gameRva(0x28fd958,0x2a4bfe8))return {};
 return player;
}
void vision(safetyhook::Context& c){
 const auto mask=options.load(std::memory_order_relaxed);
 if(!(mask&Stealth))return;
 // ComputeAcquisition has matched an AiStimulusVision's target handle and
 // generation and holds the native stimulus-list lock at this exact point.
 if(!suppressVision(mask,localPlayer(),{c.r14,uint32_t(c.rbp)}))return;
 // Same two native acquisition weights used by the original visibility
 // calculation; hearing, proximity and scripted alerts remain native.
 const uint64_t zero{};SIZE_T done{};
 WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(c.rbx+0xf4),&zero,sizeof(zero),&done);
}
bool signature(uintptr_t rva,const char* bytes,size_t n){
 std::array<char,32> actual{};
 return n<=actual.size()&&readMemory(base()+rva,actual.data(),n)&&!memcmp(actual.data(),bytes,n);
}
bool install(){
 // Native debug menu bindings and their actual consumers, not guessed
 // offsets in a player/weapon object. Reject this entire feature on mismatch.
 struct Check{uintptr_t rva;const char* bytes;size_t size;};
 const Check checks[]{
  {gameRva(0x2efe74,0x307314),lostLegacy()?"\x48\x8d\x05\x48\x78\xbc\x03":"\x48\x8d\x05\xa8\xff\xc0\x02",7}, // Invincible Player
  {gameRva(0x2eff2d,0x3073cd),lostLegacy()?"\x48\x8d\x05\xd1\x76\xbc\x03":"\x48\x8d\x05\x31\xfe\xc0\x02",7}, // Infinite Ammo
  {gameRva(0x2f00ad,0x30754d),lostLegacy()?"\x48\x8d\x05\x54\x75\xbc\x03":"\x48\x8d\x05\xb4\xfc\xc0\x02",7}, // No Reload
  {gameRva(0xd51371,0xdd99b1),lostLegacy()?"\x40\x38\x3d\xab\x51\x0f\x03":"\x40\x38\x3d\xab\xea\x1a\x02",7},
  {gameRva(0x1451403,0x151e203),lostLegacy()?"\x40\x38\x35\x9b\x08\x9b\x02":"\x40\x38\x35\x5b\xe9\xaa\x01",7},
  {gameRva(0x14518a5,0x151e6a5),lostLegacy()?"\x80\x3d\xfc\x03\x9b\x02\x00":"\x80\x3d\xbc\xe4\xaa\x01\x00",7},
  {gameRva(0x39a112,0x3bf6e2),"\x4c\x39\x30\x75\x19\x39\x68\x08\x75\x14\xc5\xfa\x10\x83\xf8\x00\x00\x00",18}
 };
 for(const auto& check:checks)if(!signature(check.rva,check.bytes,check.size)){
  logf("ALPHA cheats unavailable: signature %llx; no cheat overrides installed",check.rva);return false;
 }
 for(auto rva:flags){MEMORY_BASIC_INFORMATION info{};
  if(!VirtualQuery(reinterpret_cast<void*>(base()+rva),&info,sizeof(info))||info.State!=MEM_COMMIT||
    !(info.Protect&(PAGE_READWRITE|PAGE_EXECUTE_READWRITE))){logf("ALPHA cheats unavailable: flag protection");return false;}
 }
 static auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base()+gameRva(0x39a11c,0x3bf6ec)),vision));
 if(!*hook){logf("ALPHA cheats unavailable: vision hook failed");return false;}
 logf("ALPHA cheats ready: native God/Infinite Ammo/No Reload, owned-player vision; all default off; live launcher controls");return true;
}
std::wstring controlsPath(){
 wchar_t path[32768]{};const auto n=GetEnvironmentVariableW(L"THIEF_CHEATS_FILE",path,32768);
 return n&&n<32768?std::wstring(path,n):std::wstring{};
}
void loadControls(){
 static const auto path=controlsPath();if(path.empty())return;
 HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
 if(file==INVALID_HANDLE_VALUE)return;
 LARGE_INTEGER size{};char data[64]{};DWORD bytes{};
 const bool ok=GetFileSizeEx(file,&size)&&size.QuadPart>0&&size.QuadPart<=sizeof(data)&&
  ReadFile(file,data,sizeof(data),&bytes,nullptr)&&bytes==size.QuadPart;CloseHandle(file);
 unsigned mask{};if(ok&&parseControls({data,bytes},mask)){
  const auto before=options.exchange(mask);if(before!=mask)logf("ALPHA cheats changed god=%d infiniteAmmo=%d noReload=%d stealth=%d",!!(mask&God),!!(mask&InfiniteAmmo),!!(mask&NoReload),!!(mask&Stealth));
 }
}
}
void poll(){
 if(!alphaEnabled()||polling.test_and_set(std::memory_order_acquire))return;
 struct Release {~Release(){polling.clear(std::memory_order_release);}} release;
 static std::once_flag once;std::call_once(once,[]{
  unsigned mask{};
  if(alphaFlag("THIEF_CHEAT_GOD",false))mask|=God;
  if(alphaFlag("THIEF_CHEAT_AMMO",false))mask|=InfiniteAmmo;
  if(alphaFlag("THIEF_CHEAT_NO_RELOAD",false))mask|=NoReload;
  if(alphaFlag("THIEF_CHEAT_STEALTH",false))mask|=Stealth;
  options=mask;ready=install();
 });
 if(!ready)return;
 // Keep native flags in force across checkpoint/load resets; only file IO
 // is throttled. One-byte writes are atomic and needed only on a change.
 static uint64_t next{};const auto now=GetTickCount64();
 if(now>=next){next=now+250;loadControls();}
 const auto mask=options.load();
 for(unsigned i=0;i<leases.size();++i){
  if(!(mask&(1u<<i))&&!leases[i].owned)continue;
  auto* flag=reinterpret_cast<volatile char*>(base()+flags[i]);
  leases[i].update(mask&(1u<<i),[flag](uint8_t& v){v=uint8_t(*flag);return true;},
   [flag](uint8_t expected,uint8_t desired){return uint8_t(_InterlockedCompareExchange8(flag,char(desired),char(expected)))==expected;});
 }
}
}
