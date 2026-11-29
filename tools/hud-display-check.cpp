#include <windows.h>
#include "hud_display_filter.hpp"
#include <fstream>
#include <filesystem>
#include <vector>
#include <cstring>
#include <cstdio>
#include <stdexcept>
void need(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
int wmain(int argc,wchar_t** argv){try{
 need(argc==2,"Supply supported u4.exe or tll.exe path for read-only signature verification");
 std::ifstream file(std::filesystem::path(argv[1]),std::ios::binary);
 std::vector<unsigned char> image((std::istreambuf_iterator<char>(file)),{});
 need(image.size()>sizeof(IMAGE_DOS_HEADER),"PE input missing");
 auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(image.data());
 need(dos->e_magic==IMAGE_DOS_SIGNATURE&&dos->e_lfanew>0&&size_t(dos->e_lfanew)+sizeof(IMAGE_NT_HEADERS64)<image.size(),"PE header");
 auto nt=reinterpret_cast<const IMAGE_NT_HEADERS64*>(image.data()+dos->e_lfanew);
 need(nt->Signature==IMAGE_NT_SIGNATURE&&nt->FileHeader.Machine==IMAGE_FILE_MACHINE_AMD64,"x64 PE required");
 auto native=[&](uintptr_t rva,size_t count){
  auto section=IMAGE_FIRST_SECTION(nt);
  for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i){const auto& s=section[i];
   if(rva>=s.VirtualAddress&&rva+count<=size_t(s.VirtualAddress)+s.SizeOfRawData){
    size_t offset=s.PointerToRawData+rva-s.VirtualAddress;need(offset+count<=image.size(),"PE section bounds");return image.data()+offset;
   }
  }throw std::runtime_error("RVA outside PE sections");
 };
 unsigned count{};
 const bool legacy=_wcsicmp(std::filesystem::path(argv[1]).filename().c_str(),L"tll.exe")==0;
 const auto flagOffset=legacy?0x3b48:0x3b28;
 for(const auto& g:(legacy?thief::legacyHudDisplayGates:thief::hudDisplayGates)){
  need(!memcmp(native(g.before,g.length),g.bytes,g.length),"Native HUD gate signature mismatch");
  need(g.branch==g.before+7&&uint8_t(g.bytes[7])==0x0f&&uint8_t(g.bytes[8])==0x84,"Expected adjacent CMP/JZ");
  int32_t displacement{};memcpy(&displacement,g.bytes+9,4);
  const auto target=g.branch+6+displacement;
  need(displacement>0&&displacement<3500,"Bounded native cleanup branch");
  if(g.cinemaOnly)need(!memcmp(native(target,7),"\x48\xc7\x06\x00\x00\x00\x00",7),"NPC normal nil return");
  need(g.enabled(true)&&g.enabled(false)==!g.cinemaOnly,"Cinema-only NPC policy");
  // Execute original CMP/JZ with production SafetyHook callback in owned
  // memory. Retain native branch displacement and register operands.
  auto code=static_cast<unsigned char*>(VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
  need(code!=nullptr,"Test allocation");memset(code,0xcc,4096);
  const unsigned char prefix[]{0x53,0x48,0x89,0xc8,0x48,0x89,0xcb};
  memcpy(code,prefix,sizeof(prefix));memcpy(code+7,g.bytes,g.length);
  const unsigned char shown[]{0xb8,1,0,0,0,0x5b,0xc3},hidden[]{0x31,0xc0,0x5b,0xc3};
  memcpy(code+20,shown,sizeof(shown));memcpy(code+20+displacement,hidden,sizeof(hidden));
  FlushInstructionCache(GetCurrentProcess(),code,4096);
  std::vector<unsigned char> data(flagOffset+1);auto run=reinterpret_cast<int(*)(void*)>(code);
  need(run(data.data())==0,"Original disabled display exits");data[flagOffset]=1;
  need(run(data.data())==1,"Original enabled display executes");
  {auto hook=safetyhook::create_mid(code+14,thief::suppressAimHud);need(bool(hook),"Production mid hook installation");
   need(run(data.data())==0,"Hook suppresses enabled display");data[flagOffset]=0;
   need(run(data.data())==0,"Hook preserves disabled display exit");
  }
  data[flagOffset]=1;need(run(data.data())==1,"Hook removal restores original branch");
  VirtualFree(code,0,MEM_RELEASE);
  safetyhook::Context context{};context.rflags=0xa85;thief::suppressAimHud(context);
  need(context.rflags==(0xa85|0x40),"Only zero flag changed");
  printf("PASS %s signature, native JZ hook execution, cleanup RVA %zx, cinemaOnly=%d\n",g.name,size_t(target),g.cinemaOnly);++count;
 }
 printf("PASS %u native HUD display gates; no game process launched or modified.\n",count);return 0;
}catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
