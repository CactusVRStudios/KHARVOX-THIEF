#include "framegen/dlssg.hpp"
#include "framegen_discovery.hpp"
#include <nvsdk_ngx.h>
#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstdarg>
#include "framegen-gpu-fixture.hpp"
void logf(const char* f,...){va_list a;va_start(a,f);vprintf(f,a);va_end(a);puts("");}
int wmain(int argc,wchar_t** argv){
 if(argc<3)return 2;
 bool native=false,gameFirst=false,gpu=false;
 for(int i=3;i<argc;++i){if(!wcscmp(argv[i],L"--native"))native=true;else if(!wcscmp(argv[i],L"--game-first"))gameFirst=true;else if(!wcscmp(argv[i],L"--gpu"))gpu=true;else return 2;}
 SetEnvironmentVariableW(L"THIEF_FG_COMMUNITY",native?L"0":L"1");
 SetEnvironmentVariableW(L"THIEF_FRAME_GENERATION",L"1");SetEnvironmentVariableW(L"THIEF_FG_RUNTIME_DIR",argv[1]);
 SetEnvironmentVariableW(L"THIEF_FG_COMMUNITY_DIR",argv[2]);
 using Microsoft::WRL::ComPtr;
 ComPtr<IDXGIFactory6> factory;ComPtr<IDXGIAdapter1> adapter;ComPtr<ID3D12Device> device;
 if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))return 3;
 thief::installFramegenDiscovery(factory.Get());
 for(UINT i=0;SUCCEEDED(factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter)));++i){
  DXGI_ADAPTER_DESC1 d{};adapter->GetDesc1(&d);
  if(d.VendorId==0x10de&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&device)))){wprintf(L"Adapter: %s\n",d.Description);break;}
  adapter.Reset();
 }
 if(!device)return 4;
 if(gameFirst){
  wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);NVSDK_NGX_FeatureCommonInfo gameInfo{};
  // An earlier game initialization supplies no FG directory. The early
  // production discovery hook must append it for the native backend.
  auto r=NVSDK_NGX_D3D12_Init(1,temp,device.Get(),&gameInfo);
  printf("Earlier game NGX init: 0x%08x\n",unsigned(r));if(NVSDK_NGX_FAILED(r))return 6;
 }
 auto c=circle::fg::initialize(device.Get(),argv[1]);
 printf("FrameGen 2x capability: available=%d result=0x%08x maxGenerated=%u reason=%s\n",c.available,c.result,c.frames,c.reason.c_str());
 if(!c.available)return 5;
 if(gpu)framegenGpuFixture(device.Get());
 return 0;
}
