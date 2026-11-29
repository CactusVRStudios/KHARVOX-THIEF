#include <windows.h>
#include "framegen/backend_policy.hpp"
#include "framegen_runtime_paths.hpp"
#include <cstdio>
#include <cstdlib>
void check(bool value,const char* message){if(!value){fprintf(stderr,"FAILED: %s\n",message);std::exit(1);}}
int main(){
 using namespace circle::fg;
 for(const wchar_t* name:{L"NVIDIA GeForce RTX 5080",L"NVIDIA GeForce RTX 5090",L"NVIDIA GeForce RTX 5070 Laptop GPU",L"Unknown NVIDIA"})check(backendFor(0x10de,name)==Backend::Native,"RTX50/unknown use native capability check");
 check(backendFor(0x10de,L"NVIDIA GeForce RTX 4080 SUPER")==Backend::Community40,"RTX40 preserved");
 for(const wchar_t* name:{L"NVIDIA GeForce RTX 2080 Ti",L"NVIDIA GeForce RTX 3080 Laptop GPU"})check(backendFor(0x10de,name)==Backend::Community2030,"RTX20/30 preserved");
 check(backendFor(0x10de,L"NVIDIA GeForce RTX 4080 SUPER",false)==Backend::Native,"standalone official-runtime diagnostic");
 check(backendFor(0x1002,L"AMD Radeon")==Backend::Unsupported&&backendFor(0x8086,L"Intel Arc")==Backend::Unsupported,"non-NVIDIA never loads proxy");
 const wchar_t* gamePaths[]{L"D:\\Game",L"D:\\Game\\DLSS"};NVSDK_NGX_FeatureCommonInfo game{};
 game.PathListInfo={gamePaths,2};game.InternalData=reinterpret_cast<NVSDK_NGX_FeatureCommonInfo_Internal*>(1234);game.LoggingInfo.MinimumLoggingLevel=NVSDK_NGX_LOGGING_LEVEL_ON;
 const auto original=game;thief::FramegenRuntimePaths overlay;auto result=overlay.append(&game,NVSDK_NGX_Version_API,L"D:\\Runtime ä");
 check(result!=&game&&result->PathListInfo.Length==3&&result->PathListInfo.Path[0]==gamePaths[0]&&result->PathListInfo.Path[1]==gamePaths[1],"original search precedence retained");
 check(!wcscmp(result->PathListInfo.Path[2],L"D:\\Runtime ä")&&result->InternalData==game.InternalData&&result->LoggingInfo.MinimumLoggingLevel==game.LoggingInfo.MinimumLoggingLevel,"runtime appended, other NGX fields retained");
 check(!memcmp(&game,&original,sizeof(game)),"caller memory unchanged");
 thief::FramegenRuntimePaths duplicate;check(duplicate.append(&game,NVSDK_NGX_Version_API,L"d:\\GAME")==&game,"duplicate path not appended");
 thief::FramegenRuntimePaths empty;result=empty.append(nullptr,NVSDK_NGX_Version_API,L"D:\\Runtime");check(result&&result->PathListInfo.Length==1,"null original common info");
 // API12 callers have only PathListInfo. Put its end at a guard page so an
 // accidental whole-struct copy or logging/internal-data read faults the test.
 SYSTEM_INFO sys{};GetSystemInfo(&sys);auto* mem=static_cast<unsigned char*>(VirtualAlloc(nullptr,sys.dwPageSize*2,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));check(mem!=nullptr,"legacy fixture");DWORD old{};VirtualProtect(mem+sys.dwPageSize,sys.dwPageSize,PAGE_NOACCESS,&old);
 auto* legacy=reinterpret_cast<NVSDK_NGX_FeatureCommonInfo*>(mem+sys.dwPageSize-sizeof(NVSDK_NGX_PathListInfo));memcpy(legacy,&game.PathListInfo,sizeof(NVSDK_NGX_PathListInfo));
 thief::FramegenRuntimePaths oldApi;result=oldApi.append(legacy,static_cast<NVSDK_NGX_Version>(0x12),L"D:\\Runtime");check(result&&result->PathListInfo.Length==3&&!result->InternalData&&!result->LoggingInfo.LoggingCallback,"older API reads no newer fields");VirtualFree(mem,0,MEM_RELEASE);
 thief::FramegenRuntimePaths invalid;game.PathListInfo.Length=10000;check(invalid.append(&game,NVSDK_NGX_Version_API,L"D:\\Runtime")==&game,"bounded path list");
 puts("PASS: actual-adapter backend selection, RTX20/30/40 preservation, native RTX50, path precedence/lifetime and guarded legacy NGX ABI.");
}
