#include "framegen_discovery.hpp"
#include "framegen_runtime_paths.hpp"
#include "ngx_runtime_guard.hpp"
#include "framegen/backend_policy.hpp"
#include "framegen/options.hpp"
#include "framegen/community.hpp"
#include "transport.hpp"
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <safetyhook.hpp>
#include <filesystem>
#include <mutex>
#include <atomic>
namespace thief {
namespace {
using Ext=NVSDK_NGX_Result(*)(unsigned long long,const wchar_t*,ID3D12Device*,NVSDK_NGX_Version,const NVSDK_NGX_FeatureCommonInfo*);
using Project=NVSDK_NGX_Result(*)(const char*,NVSDK_NGX_EngineType,const char*,const wchar_t*,ID3D12Device*,NVSDK_NGX_Version,const NVSDK_NGX_FeatureCommonInfo*);
struct Discovery {
 Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
 safetyhook::InlineHook extHook,projectHook;Ext ext{};Project project{};
 std::wstring directory,community20,community40;
 const NVSDK_NGX_FeatureCommonInfo* info(ID3D12Device* device,NVSDK_NGX_Version version,
     const NVSDK_NGX_FeatureCommonInfo* source,FramegenRuntimePaths& storage) noexcept {
  try{
   if(!device)return source;
   Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;DXGI_ADAPTER_DESC1 desc{};
   if(FAILED(factory->EnumAdapterByLuid(device->GetAdapterLuid(),IID_PPV_ARGS(&adapter)))||FAILED(adapter->GetDesc1(&desc)))return source;
   const auto backend=circle::fg::backendFor(desc.VendorId,desc.Description,circle::fg::communityRequested());
   if(backend==circle::fg::Backend::Unsupported)return source;
   const auto& selected=backend==circle::fg::Backend::Native?directory:backend==circle::fg::Backend::Community40?community40:community20;
   if(selected.empty())return source;
   if(backend!=circle::fg::Backend::Native){
    // NGX caches discovery at its first initialization, often the game's SR
    // initialization. Load the selected adapter's proxy and advertise its FG
    // directory now, before that cache can bind the incompatible driver DLL.
    // Actual NGX feature creation stays deferred to the first stereo pair.
    std::string reason;if(!circle::fg::loadCommunityRuntime(desc.VendorId,desc.Description,reason)){logf("FG early Community discovery failed: %s",reason.c_str());return source;}
   }
   auto result=storage.append(source,version,selected.c_str());
   static std::atomic<unsigned> reports{};
   if(reports.fetch_add(1)<8)logf("FG early discovery adapter=%ls api=%x appended=%d paths=%u directory=%ls; game paths retain priority",desc.Description,unsigned(version),result!=source,result?result->PathListInfo.Length:0,selected.c_str());
   return result;
  }catch(...){return source;}
 }
};
Discovery& state(){static auto* value=new Discovery;return *value;}
NVSDK_NGX_Result initExt(unsigned long long app,const wchar_t* data,ID3D12Device* device,NVSDK_NGX_Version version,const NVSDK_NGX_FeatureCommonInfo* source){
 NgxRuntimeLock guard(ngxRuntimeMutex());
 logf("NGX Init_Ext begin thread=%lu api=%x device=%p app=%llu; serialized with mod FG",GetCurrentThreadId(),unsigned(version),device,app);
 FramegenRuntimePaths paths;auto& s=state();const auto result=s.ext(app,data,device,version,s.info(device,version,source,paths));
 logf("NGX Init_Ext end thread=%lu result=%08x",GetCurrentThreadId(),unsigned(result));return result;
}
NVSDK_NGX_Result initProject(const char* id,NVSDK_NGX_EngineType engine,const char* build,const wchar_t* data,ID3D12Device* device,NVSDK_NGX_Version version,const NVSDK_NGX_FeatureCommonInfo* source){
 NgxRuntimeLock guard(ngxRuntimeMutex());
 logf("NGX Init_Project begin thread=%lu api=%x device=%p; serialized with game NGX",GetCurrentThreadId(),unsigned(version),device);
 FramegenRuntimePaths paths;auto& s=state();const auto result=s.project(id,engine,build,data,device,version,s.info(device,version,source,paths));
 logf("NGX Init_Project end thread=%lu result=%08x",GetCurrentThreadId(),unsigned(result));return result;
}
}
void installFramegenDiscovery(IUnknown* factory) noexcept {
 // Before device creation/game NGX init, not DllMain or the later XR worker.
 // Driver initialization can itself create a factory; never recurse into once.
 static thread_local bool entering{};if(entering||!factory)return;
 wchar_t enabled[8]{};if(GetEnvironmentVariableW(L"THIEF_FRAME_GENERATION",enabled,8)!=1||enabled[0]!=L'1')return;
 entering=true;
 try{static std::once_flag once;std::call_once(once,[&]{
  auto& s=state();if(FAILED(factory->QueryInterface(IID_PPV_ARGS(&s.factory))))return;
  bool candidate=false;
  for(UINT i=0;i<64;++i){Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;DXGI_ADAPTER_DESC1 desc{};
   if(FAILED(s.factory->EnumAdapters1(i,&adapter)))break;
   if(SUCCEEDED(adapter->GetDesc1(&desc))&&circle::fg::backendFor(desc.VendorId,desc.Description,circle::fg::communityRequested())!=circle::fg::Backend::Unsupported){candidate=true;break;}
  }
  if(!candidate){logf("FG discovery not needed: no supported installed adapter");return;}
  wchar_t path[32768]{};auto length=GetEnvironmentVariableW(L"THIEF_FG_RUNTIME_DIR",path,32768);
  if(length&&length<32768&&std::filesystem::path(path).is_absolute()&&std::filesystem::is_regular_file(std::filesystem::path(path)/L"nvngx_dlssg.dll"))s.directory=path;
  length=GetEnvironmentVariableW(L"THIEF_FG_COMMUNITY_DIR",path,32768);
  if(length&&length<32768&&std::filesystem::path(path).is_absolute()){
   for(auto entry:{std::pair{L"rtx20-30",&s.community20},std::pair{L"rtx40",&s.community40}}){
    const auto profile=std::filesystem::path(path)/entry.first;
    const auto runtime=profile/L"dlssg_sm86"/L"runtime";
    if(std::filesystem::is_regular_file(profile/L"version.dll")&&std::filesystem::is_regular_file(runtime/L"nvngx_dlssg.dll"))*entry.second=runtime.wstring();
   }
  }
  if(s.directory.empty()&&s.community20.empty()&&s.community40.empty()){logf("FG early discovery unavailable: runtime paths missing");return;}
  HMODULE core=GetModuleHandleW(L"_nvngx.dll");
  if(!core){DWORD bytes=sizeof(path);
   if(RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\NVIDIA Corporation\\Global\\NGXCore",L"FullPath",RRF_RT_REG_SZ,nullptr,path,&bytes)!=ERROR_SUCCESS)return;
   const auto dll=std::filesystem::path(path)/L"_nvngx.dll";
   if(!dll.is_absolute())return;core=LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  }
  if(!core)return;
  auto ext=GetProcAddress(core,"NVSDK_NGX_D3D12_Init_Ext"),project=GetProcAddress(core,"NVSDK_NGX_D3D12_Init_ProjectID");
  if(!ext||!project){logf("FG native discovery unavailable: NGX core exports missing");return;}
  HMODULE pinned{};
  GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(ext),&pinned);
  GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&installFramegenDiscovery),&pinned);
  s.extHook=safetyhook::create_inline(reinterpret_cast<void*>(ext),reinterpret_cast<void*>(&initExt),safetyhook::InlineHook::StartDisabled);
  s.projectHook=safetyhook::create_inline(reinterpret_cast<void*>(project),reinterpret_cast<void*>(&initProject),safetyhook::InlineHook::StartDisabled);
  if(!s.extHook||!s.projectHook){s.extHook={};s.projectHook={};logf("FG native discovery hook creation failed");return;}
  s.ext=s.extHook.original<Ext>();s.project=s.projectHook.original<Project>();
  const bool ready=s.extHook.enable().has_value()&&s.projectHook.enable().has_value();
  if(!ready){(void)s.extHook.disable();(void)s.projectHook.disable();}
  logf("FG early discovery installed=%d; actual-adapter runtime selected before first game/mod NGX init",ready);
 });}catch(...){logf("FG native discovery installation failed; original NGX entry retained");}
 entering=false;
}
}
