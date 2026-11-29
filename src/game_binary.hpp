#pragma once
#include <windows.h>
#include <cstdint>
#include <cwchar>

namespace thief {
enum class GameBinary { Unknown, ThiefsEnd, LostLegacy };
inline GameBinary gameBinary(){
 static const auto game=[]{
  wchar_t path[32768]{};
  const auto count=GetModuleFileNameW(nullptr,path,32768);
  if(!count||count>=32768)return GameBinary::Unknown;
  const auto slash=wcsrchr(path,L'\\');const auto name=slash?slash+1:path;
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  const auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
  const auto nt=reinterpret_cast<const IMAGE_NT_HEADERS64*>(base+dos->e_lfanew);
  const auto stamp=nt->FileHeader.TimeDateStamp,size=nt->OptionalHeader.SizeOfImage;
  if(!_wcsicmp(name,L"u4.exe")&&stamp==0x649f605c&&size==0x6e4d000)return GameBinary::ThiefsEnd;
  if(!_wcsicmp(name,L"tll.exe")&&stamp==0x649f75a0&&size==0x7047000)return GameBinary::LostLegacy;
  return GameBinary::Unknown;
 }();
 return game;
}
inline bool lostLegacy(){return gameBinary()==GameBinary::LostLegacy;}
inline uintptr_t gameRva(uintptr_t u4,uintptr_t tll){return lostLegacy()?tll:u4;}
// Both verified import tables have the same slot order within this block.
inline uintptr_t inputImportRva(uintptr_t u4){return gameRva(u4,u4+0x144000);}
}
