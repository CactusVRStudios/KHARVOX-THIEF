#include <Windows.h>
#include <safetyhook.hpp>
#include "flashlight_pose.hpp"
#include <array>
#include <unordered_map>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <stdexcept>
using namespace thief;
namespace {
void require(bool value,const char* what){if(!value)throw std::runtime_error(what);}
bool selected{};uint8_t lightFlags{};
void branch(safetyhook::Context& c){if(selected&&c.rax==0)flashlight::useModelPose(c.rflags,lightFlags);}
void checkBranch(){
 // Same TEST EAX/EAX and six-byte JE as the game. Fallthrough uses EAX as
 // the light index; ensure selecting the model path does NOT change it.
 std::array<unsigned char,64> bytes;bytes.fill(0x90);
 const unsigned char code[]{0x8b,0xc1,0x85,0xc0,0x0f,0x84,0x0a,0,0,0,
  0x05,0x64,0,0,0,0xc3,0x90,0x90,0x90,0x90,0x33,0xc0,0xc3};
 memcpy(bytes.data(),code,sizeof(code));
 auto* memory=static_cast<unsigned char*>(VirtualAlloc(nullptr,bytes.size(),MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
 require(memory!=nullptr,"fixture allocation");memcpy(memory,bytes.data(),bytes.size());FlushInstructionCache(GetCurrentProcess(),memory,bytes.size());
 auto fn=reinterpret_cast<unsigned(*)(unsigned)>(memory);
 require(fn(0)==0&&fn(1)==101,"original player-camera and nonplayer-model branches");
 auto hook=safetyhook::create_mid(memory+4,branch);require(bool(hook),"install relocated JE trampoline");
 for(unsigned flags=0;flags<256;++flags){
  selected=false;lightFlags=uint8_t(flags);require(fn(0)==0&&lightFlags==flags,"unqualified player passes through");
  selected=true;lightFlags=uint8_t(flags);require(fn(0)==100&&lightFlags==(flags&0x3f),"only camera overrides removed; model slot stays zero");
  lightFlags=uint8_t(flags);require(fn(1)==101&&lightFlags==flags,"nonplayer slot and flags untouched");
 }
 require(bool(hook.disable()),"disable fixture");hook.reset();VirtualFree(memory,0,MEM_RELEASE);
}
}
int main(int argc,char** argv){try{
 if(argc==3){
  const auto base=uintptr_t(strtoull(argv[2],nullptr,0));
  HANDLE process=OpenProcess(PROCESS_VM_READ|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,DWORD(strtoul(argv[1],nullptr,0)));
  require(process!=nullptr,"read-only process");
  auto read=[&](uintptr_t address,auto& value){SIZE_T n{};return address&&ReadProcessMemory(process,(void*)address,&value,sizeof(value),&n)&&n==sizeof(value);};
  auto id=[&](uintptr_t address){NativeObjectIdentity value;read(address,value.handle);read(address+8,value.generation);return value;};
  const auto manager=resolveNativeIdentity(id(base+0x68af530),read);
  const auto playerId=id(manager+0x3c0);
  const auto actor=resolveNativeIdentity(playerId,read),light=resolveNativeIdentity(id(base+flashlight::recordsRva+0x48),read);
  flashlight::OwnedLight out;bool ok=flashlight::ownedLight(base,playerId,actor,light,read,out);
  printf("Read-only lamp qualification=%d actor=%p light=%p lamp=%p flags=%02x attachment=%u locator=%08x\n",ok,(void*)actor,(void*)light,(void*)out.model,out.flags,unsigned(out.attachment),out.locator);
  CloseHandle(process);return ok?0:2;
 }
 std::unordered_map<uintptr_t,unsigned char> memory;
 auto put=[&](uintptr_t address,const auto& value){const auto* bytes=reinterpret_cast<const unsigned char*>(&value);for(size_t i=0;i<sizeof(value);++i)memory[address+i]=bytes[i];};
 auto read=[&](uintptr_t address,auto& value){auto* bytes=reinterpret_cast<unsigned char*>(&value);for(size_t i=0;i<sizeof(value);++i){auto it=memory.find(address+i);if(it==memory.end())return false;bytes[i]=it->second;}return true;};
 constexpr uintptr_t base=0x140000000,actor=0x10000,light=0x20000,model=0x30000,controller=0x40000;
 const NativeObjectIdentity player{0x1000,31},lamp{0x2000,47},beam{0x3000,61};
 auto node=[&](NativeObjectIdentity id,uintptr_t object){put(id.handle+8,object);put(object+0xbc,id.generation);};
 auto identity=[&](uintptr_t address,NativeObjectIdentity id){put(address,id.handle);put(address+8,id.generation);};
 node(player,actor);node(lamp,model);node(beam,light);
 identity(base+0x2effd28,lamp);identity(base+flashlight::recordsRva+0x48,beam);
 identity(light+0x190,lamp);identity(model+0x4c0,player);
 put(actor,base+0x28fd958);put(actor+0x1d90,controller);put(controller,base+0x28d6998);put(controller+8,actor);
 put(light,base+0x28bb288);put(model,base+0x2a45d60);put(light+0x1a0,uint32_t(0));put(base+flashlight::recordsRva+0x58,uint8_t(0xe3));
 constexpr uintptr_t locators=0x50000,entries=0x51000;
 put(actor+0x1e0,locators);put(locators+4,uint32_t(100));put(locators+8,entries);put(model+0x678,uint8_t(27));
 put(entries+27*48+32,uint32_t(0x9706055e));put(controller+0x1a0,uint32_t(0x61a48e01));
 flashlight::OwnedLight out;auto check=[&]{return flashlight::ownedLight(base,player,actor,light,read,out);};
 require(check()&&out.model==model&&out.flags==0xe3&&out.attachment==flashlight::Attachment::Body,"owned active body lamp qualifies");const auto valid=memory;
 auto reject=[&](uintptr_t address,auto value,const char* why){put(address,value);require(!check(),why);memory=valid;};
 reject(model+0x4c8,uint32_t(32),"foreign player attachment");
 reject(light+0x198,uint32_t(48),"different lamp owner");
 reject(actor+0xbc,uint32_t(32),"recycled player");
 reject(model+0xbc,uint32_t(48),"recycled lamp");
 reject(light+0xbc,uint32_t(62),"recycled light");
 reject(controller+8,actor+0x100,"foreign controller");
 reject(model,base+0x1234,"different prop class");
 reject(light,base+0x1234,"torch or unrelated light class");
 reject(light+0x1a0,uint32_t(1),"NPC light does not use player camera path");
 reject(base+flashlight::recordsRva+0x58,uint8_t(0xe7),"inactive native light");
 reject(base+flashlight::recordsRva+0x48,uintptr_t(0),"missing light handle");
 reject(base+0x2effd28,uintptr_t(0),"missing global lamp");
 reject(locators+4,uint32_t(27),"locator slot outside current rig");
 reject(actor+0x1e0,uintptr_t(0),"missing current rig");
 for(auto hash:{0xe446a2ceu,0x61a48e01u}){
  put(entries+27*48+32,hash);require(check()&&out.attachment==flashlight::Attachment::Hand,"both held hands keep model light");
 }
 put(entries+27*48+32,uint32_t(0x12345678));require(check()&&out.attachment==flashlight::Attachment::Unknown,"unknown attachment never guessed to be a supported lamp mount");
 put(controller+0x1a0,uint32_t(0x12345678));require(check()&&out.attachment==flashlight::Attachment::Hand,"authored alternate hand locator accepted");memory=valid;
 put(model+0x678,uint8_t(63));put(entries+63*48+32,uint32_t(0x9706055e));require(check()&&out.attachment==flashlight::Attachment::Body,"different character locator index");memory=valid;
 memory.erase(model+0x4c0);require(!check(),"partial read fails closed");memory=valid;
 unsigned n{};auto race=[&](uintptr_t address,auto& value){if(address==model+0xbc&&++n==2)put(model+0xbc,uint32_t(99));return read(address,value);};
 require(!flashlight::ownedLight(base,player,actor,light,race,out),"generation change during qualification rejected");memory=valid;
 n=0;auto attachmentRace=[&](uintptr_t address,auto& value){if(address==model+0x678&&++n==2)put(model+0x678,uint8_t(28));return read(address,value);};
 require(!flashlight::ownedLight(base,player,actor,light,attachmentRace,out),"attachment switch during qualification rejected");memory=valid;
 for(uintptr_t off=0;off<0x700;++off){auto it=valid.find(model+off);if(it!=valid.end())memory[model+0x40000+off]=it->second;}
 put(lamp.handle+8,model+0x40000);require(check()&&out.model==model+0x40000,"same lifetime relocated lamp accepted");
 checkBranch();puts("Flashlight: ownership/attachment/lifetime and rig relocation passed; native JE trampoline passed for all 256 flag values. Held/body lamp model path retains slot and non-camera flags.");return 0;
 }catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
