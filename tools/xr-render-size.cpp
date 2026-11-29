#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <memory>
#include "../src/eye_resolution.hpp"
#include "../src/room_bootstrap.hpp"
#include "../src/cracktro2.hpp"
using Microsoft::WRL::ComPtr;
namespace {
void xrOk(XrResult r,const char* name){if(XR_FAILED(r)){fprintf(stderr,"%s failed: %d\n",name,r);throw std::runtime_error(name);}}
void dxOk(HRESULT r,const char* name){if(FAILED(r)){fprintf(stderr,"%s failed: %08lx\n",name,r);throw std::runtime_error(name);}}
template<class T> T proc(PFN_xrGetInstanceProcAddr get,XrInstance instance,const char* name){T p{};xrOk(get(instance,name,reinterpret_cast<PFN_xrVoidFunction*>(&p)),name);return p;}
// Query actual per-eye FOV before the game allocates its native render targets.
// The ordinary recommendation covers the asymmetric visible FOV, not our wider
// centered 16:10 raster. A brief graphics-bound session supplies xrLocateViews.
ComPtr<IDXGIFactory4> systemFactory(){
 static const auto dll=LoadLibraryExW(L"dxgi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
 static const auto create=dll?reinterpret_cast<HRESULT(WINAPI*)(REFIID,void**)>(GetProcAddress(dll,"CreateDXGIFactory1")):nullptr;
 ComPtr<IDXGIFactory4> factory;
 if(create)create(IID_PPV_ARGS(&factory));
 return factory;
}
unsigned preferredVendor(){
 auto factory=systemFactory();ComPtr<IDXGIAdapter1> adapter;
 for(UINT index=0;factory&&SUCCEEDED(factory->EnumAdapters1(index,&adapter));++index){
  DXGI_ADAPTER_DESC1 desc{};
  if(SUCCEEDED(adapter->GetDesc1(&desc))&&!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE))return desc.VendorId;
  adapter.Reset();
 }
 return 0;
}
unsigned xrVendor(PFN_xrGetInstanceProcAddr get,XrInstance instance,XrSystemId system){
 PFN_xrGetD3D12GraphicsRequirementsKHR query{};
 XrGraphicsRequirementsD3D12KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D12_KHR};
 if(XR_FAILED(get(instance,"xrGetD3D12GraphicsRequirementsKHR",reinterpret_cast<PFN_xrVoidFunction*>(&query)))||!query||XR_FAILED(query(instance,system,&req)))return 0;
 auto factory=systemFactory();ComPtr<IDXGIAdapter1> adapter;DXGI_ADAPTER_DESC1 desc{};
 return factory&&SUCCEEDED(factory->EnumAdapterByLuid(req.adapterLuid,IID_PPV_ARGS(&adapter)))&&SUCCEEDED(adapter->GetDesc1(&desc))?desc.VendorId:0;
}
bool locateFovs(PFN_xrGetInstanceProcAddr get,XrInstance instance,XrSystemId system,XrView* views){
 XrSession session{};XrSpace space{};bool running=false;
 auto destroySession=proc<PFN_xrDestroySession>(get,instance,"xrDestroySession");
 auto destroySpace=proc<PFN_xrDestroySpace>(get,instance,"xrDestroySpace");
 auto poll=proc<PFN_xrPollEvent>(get,instance,"xrPollEvent");
 auto end=proc<PFN_xrEndSession>(get,instance,"xrEndSession");
 auto requestExit=proc<PFN_xrRequestExitSession>(get,instance,"xrRequestExitSession");
 ComPtr<IDXGIFactory4> factory;ComPtr<IDXGIAdapter1> adapter;ComPtr<ID3D12Device> device;ComPtr<ID3D12CommandQueue> queue;
 bool valid=false;
 try {
  XrGraphicsRequirementsD3D12KHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D12_KHR};
  xrOk(proc<PFN_xrGetD3D12GraphicsRequirementsKHR>(get,instance,"xrGetD3D12GraphicsRequirementsKHR")(instance,system,&requirements),"size graphics requirements");
  // Never load the mod's adjacent dxgi.dll in this standalone query helper.
  factory=systemFactory();
  if(!factory)throw std::runtime_error("System DXGI unavailable");
  dxOk(factory->EnumAdapterByLuid(requirements.adapterLuid,IID_PPV_ARGS(&adapter)),"size XR adapter");
  dxOk(D3D12CreateDevice(adapter.Get(),requirements.minFeatureLevel,IID_PPV_ARGS(&device)),"size D3D12 device");
  D3D12_COMMAND_QUEUE_DESC desc{};desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
  dxOk(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue)),"size D3D12 queue");
  XrGraphicsBindingD3D12KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D12_KHR};binding.device=device.Get();binding.queue=queue.Get();
  XrSessionCreateInfo si{XR_TYPE_SESSION_CREATE_INFO};si.next=&binding;si.systemId=system;
  xrOk(proc<PFN_xrCreateSession>(get,instance,"xrCreateSession")(instance,&si,&session),"size session");
  auto deadline=GetTickCount64()+5000;
  while(!running&&GetTickCount64()<deadline){
   XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};auto result=poll(instance,&event);xrOk(result,"size poll");
   if(result==XR_EVENT_UNAVAILABLE){Sleep(10);continue;}
   if(event.type==XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED){auto& state=*reinterpret_cast<XrEventDataSessionStateChanged*>(&event);
    if(state.session==session&&state.state==XR_SESSION_STATE_READY){XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};begin.primaryViewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;xrOk(proc<PFN_xrBeginSession>(get,instance,"xrBeginSession")(session,&begin),"size begin session");running=true;}
   }
  }
  if(!running)throw std::runtime_error("headset session did not become ready");
  XrReferenceSpaceCreateInfo ri{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};ri.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_VIEW;ri.poseInReferenceSpace.orientation.w=1;
  xrOk(proc<PFN_xrCreateReferenceSpace>(get,instance,"xrCreateReferenceSpace")(session,&ri,&space),"size view space");
  XrFrameWaitInfo wi{XR_TYPE_FRAME_WAIT_INFO};XrFrameState frame{XR_TYPE_FRAME_STATE};
  xrOk(proc<PFN_xrWaitFrame>(get,instance,"xrWaitFrame")(session,&wi,&frame),"size wait frame");
  XrFrameBeginInfo bi{XR_TYPE_FRAME_BEGIN_INFO};xrOk(proc<PFN_xrBeginFrame>(get,instance,"xrBeginFrame")(session,&bi),"size begin frame");
  XrViewLocateInfo li{XR_TYPE_VIEW_LOCATE_INFO};li.viewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;li.displayTime=frame.predictedDisplayTime;li.space=space;
  XrViewState state{XR_TYPE_VIEW_STATE};uint32_t count{};
  auto result=proc<PFN_xrLocateViews>(get,instance,"xrLocateViews")(session,&li,&state,2,&count,views);
  XrFrameEndInfo ei{XR_TYPE_FRAME_END_INFO};ei.displayTime=frame.predictedDisplayTime;ei.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
  xrOk(proc<PFN_xrEndFrame>(get,instance,"xrEndFrame")(session,&ei),"size end frame");
  xrOk(result,"size locate views");valid=count==2;
 } catch(const std::exception& e){fprintf(stderr,"Headset FOV query: %s\n",e.what());}
 if(space)destroySpace(space);
 if(running&&XR_SUCCEEDED(requestExit(session))){
  auto deadline=GetTickCount64()+1000;bool stopped=false;
  while(!stopped&&GetTickCount64()<deadline){XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};auto result=poll(instance,&event);if(result==XR_EVENT_UNAVAILABLE){Sleep(5);continue;}if(XR_FAILED(result))break;
   if(event.type==XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED){auto& state=*reinterpret_cast<XrEventDataSessionStateChanged*>(&event);if(state.session==session&&state.state==XR_SESSION_STATE_STOPPING){end(session);stopped=true;}}
  }
 }
 if(session)destroySession(session);return valid;
}
}
int wmain(int argc,wchar_t** argv){
 if(argc==4&&!wcscmp(argv[1],L"--desktop-cracktro"))return thief::runDesktopCracktro(argv[2],wcstoul(argv[3],nullptr,10));
 if(argc==2&&!wcscmp(argv[1],L"--preferred-vendor")){printf("%u\n",preferredVendor());return 0;}
 if(argc==5&&!wcscmp(argv[1],L"--room-bootstrap"))return thief::runRoomBootstrap(argv[2],argv[3],wcstoul(argv[4],nullptr,10));
 // Runtime DLLs may write arbitrary diagnostics to this process's stdout.
 // Launchers must use the separate result file; keep stdout for legacy tools.
 const wchar_t* outputPath{};
 if(argc>=4&&!wcscmp(argv[argc-2],L"--output")){outputPath=argv[argc-1];argc-=2;}
 if(argc<2||argc>4)return 1;
 const bool recommendationOnly=argc==3&&!wcscmp(argv[2],L"--recommendation-only");
 const bool centeredDensity=argc>=3&&!wcscmp(argv[2],L"--centered-density");
 const bool directEyes=argc>=3&&!wcscmp(argv[2],L"--runtime-fov");
 if(argc>=3&&!recommendationOnly&&!centeredDensity&&!directEyes)return 1;
 double scale=1;
 if(argc==4){wchar_t* end{};scale=wcstod(argv[3],&end);if(!end||*end||!std::isfinite(scale)||scale<.5||scale>1.5)return 1;}
 std::unique_ptr<FILE,decltype(&fclose)> resultFile(nullptr,&fclose);
 FILE* output=stdout;
 if(outputPath){FILE* file{};if(_wfopen_s(&file,outputPath,L"wb")||!file){fprintf(stderr,"Cannot open headset size result file.\n");return 7;}resultFile.reset(file);output=file;}
 auto loader=LoadLibraryExW(argv[1],nullptr,LOAD_WITH_ALTERED_SEARCH_PATH);if(!loader)return 2;
 auto get=reinterpret_cast<PFN_xrGetInstanceProcAddr>(GetProcAddress(loader,"xrGetInstanceProcAddr"));if(!get)return 3;
 PFN_xrCreateInstance create{};if(XR_FAILED(get({},"xrCreateInstance",reinterpret_cast<PFN_xrVoidFunction*>(&create))))return 4;
 const char* extensions[]{XR_KHR_D3D12_ENABLE_EXTENSION_NAME};
 XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};strcpy_s(ci.applicationInfo.applicationName,"THIEF render size query");ci.applicationInfo.apiVersion=XR_API_VERSION_1_0;ci.enabledExtensionCount=1;ci.enabledExtensionNames=extensions;
 XrInstance instance{};if(XR_FAILED(create(&ci,&instance)))return 5;
 PFN_xrDestroyInstance destroy{};PFN_xrGetSystem system{};PFN_xrEnumerateViewConfigurationViews enumerate{};
 get(instance,"xrDestroyInstance",reinterpret_cast<PFN_xrVoidFunction*>(&destroy));
 get(instance,"xrGetSystem",reinterpret_cast<PFN_xrVoidFunction*>(&system));
 get(instance,"xrEnumerateViewConfigurationViews",reinterpret_cast<PFN_xrVoidFunction*>(&enumerate));
 int result=6;
 if(destroy&&system&&enumerate){XrSystemGetInfo si{XR_TYPE_SYSTEM_GET_INFO};si.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;XrSystemId id{};
  XrViewConfigurationView views[2]{{XR_TYPE_VIEW_CONFIGURATION_VIEW},{XR_TYPE_VIEW_CONFIGURATION_VIEW}};uint32_t count{};
  auto systemResult=system(instance,&si,&id);
  auto viewResult=XR_SUCCEEDED(systemResult)?enumerate(instance,id,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,2,&count,views):systemResult;
  if(XR_FAILED(systemResult)||XR_FAILED(viewResult)||count!=2)fprintf(stderr,"OpenXR size query system=%d views=%d count=%u\n",systemResult,viewResult,count);
  if(XR_SUCCEEDED(systemResult)&&XR_SUCCEEDED(viewResult)&&count==2){
   const unsigned vendor=xrVendor(get,instance,id);
   auto width=std::max(views[0].recommendedImageRectWidth,views[1].recommendedImageRectWidth),height=std::max(views[0].recommendedImageRectHeight,views[1].recommendedImageRectHeight);
   XrView located[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
   if(recommendationOnly&&width&&height){
    const auto maxWidth=std::min(views[0].maxImageRectWidth,views[1].maxImageRectWidth),maxHeight=std::min(views[0].maxImageRectHeight,views[1].maxImageRectHeight);
    fprintf(output,"{\"vendorId\":%u,\"width\":%u,\"height\":%u,\"maxWidth\":%u,\"maxHeight\":%u,\"sessionCreated\":false}\n",vendor,width,height,maxWidth,maxHeight);result=0;
   }else if(width&&height&&locateFovs(get,instance,id,located)){
    if(directEyes){
     const auto plan=thief::planDirectEyeResolution(views,scale);
     const auto reference=thief::planEyeResolution(views,located,scale);
     if(plan.width){
      const double reduction=reference.width?100*(1-double(plan.width)*plan.height/(double(reference.width)*reference.height)):0;
      fprintf(output,"{\"vendorId\":%u,\"width\":%u,\"height\":%u,\"renderWidth\":%u,\"renderHeight\":%u,\"maxWidth\":%u,\"maxHeight\":%u,\"mode\":\"runtime-fov\",\"scale\":%.6f,\"centeredReference\":[%u,%u],\"pixelReductionPercent\":%.4f,\"fovs\":[",vendor,width,height,plan.width,plan.height,std::min(views[0].maxImageRectWidth,views[1].maxImageRectWidth),std::min(views[0].maxImageRectHeight,views[1].maxImageRectHeight),scale,reference.width,reference.height,reduction);
      for(unsigned i=0;i<2;++i){const auto& f=located[i].fov;fprintf(output,"%s[%.8f,%.8f,%.8f,%.8f]",i?",":"",f.angleLeft,f.angleRight,f.angleUp,f.angleDown);}fprintf(output,"]}\n");result=0;
     }else fprintf(stderr,"Runtime-visible render extent invalid or exceeds limits.\n");
    }else if(centeredDensity){
     const auto plan=thief::planEyeResolution(views,located,scale);
     if(plan.width){
      const double aspect=double(plan.width)/plan.height;
      const double halfX=std::max(plan.halfX,plan.halfY*aspect),halfY=std::max(plan.halfY,halfX/aspect);
      fprintf(output,"{\"vendorId\":%u,\"width\":%u,\"height\":%u,\"renderWidth\":%u,\"renderHeight\":%u,\"maxWidth\":%u,\"maxHeight\":%u,\"mode\":\"centered-density\",\"scale\":%.6f,\"rasterHalfTan\":[%.9f,%.9f],\"visiblePixels\":[",vendor,width,height,plan.width,plan.height,std::min(views[0].maxImageRectWidth,views[1].maxImageRectWidth),std::min(views[0].maxImageRectHeight,views[1].maxImageRectHeight),scale,halfX,halfY);
      for(unsigned i=0;i<2;++i){const auto& f=located[i].fov;fprintf(output,"%s[%.3f,%.3f]",i?",":"",plan.width*(std::tan(double(f.angleRight))-std::tan(double(f.angleLeft)))/(2*halfX),plan.height*(std::tan(double(f.angleUp))-std::tan(double(f.angleDown)))/(2*halfY));}
      fprintf(output,"],\"fovs\":[");
      for(unsigned i=0;i<2;++i){const auto& f=located[i].fov;fprintf(output,"%s[%.8f,%.8f,%.8f,%.8f]",i?",":"",f.angleLeft,f.angleRight,f.angleUp,f.angleDown);}fprintf(output,"]}\n");result=0;
     }else fprintf(stderr,"Centered render extent invalid or exceeds runtime limits. Lower render target scale.\n");
    }else{
    double halfX{},halfY{},density{};bool valid=true;
    for(unsigned i=0;i<2;++i){const auto& f=located[i].fov;
     valid=valid&&std::isfinite(f.angleLeft)&&std::isfinite(f.angleRight)&&std::isfinite(f.angleUp)&&std::isfinite(f.angleDown)&&f.angleLeft<0&&f.angleRight>0&&f.angleUp>0&&f.angleDown<0&&f.angleLeft>-1.56f&&f.angleRight<1.56f&&f.angleDown>-1.56f&&f.angleUp<1.56f;
     if(!valid)break;
     double l=-std::tan(double(f.angleLeft)),r=std::tan(double(f.angleRight)),u=std::tan(double(f.angleUp)),d=-std::tan(double(f.angleDown));
     halfX=std::max({halfX,l,r});halfY=std::max({halfY,u,d});
     density=std::max({density,views[i].recommendedImageRectWidth/(l+r),views[i].recommendedImageRectHeight/(u+d)});
    }
    // Native minimum aspect is 16:10. Retain it to keep menus/compositing
    // correct, and compensate all centered overscan in the allocated pixel count.
    halfY=std::max(halfY,halfX/1.6);
    unsigned renderWidth=valid?unsigned(std::ceil(2*halfY*1.6*density/64))*64:0,renderHeight=renderWidth*5/8;
    unsigned maxWidth=std::min(views[0].maxImageRectWidth,views[1].maxImageRectWidth),maxHeight=std::min(views[0].maxImageRectHeight,views[1].maxImageRectHeight);
    if(renderWidth>=64&&renderHeight>=64&&renderWidth<=maxWidth&&renderHeight<=maxHeight&&renderWidth<=16384&&renderHeight<=16384){
     fprintf(output,"{\"vendorId\":%u,\"width\":%u,\"height\":%u,\"renderWidth\":%u,\"renderHeight\":%u,\"maxWidth\":%u,\"maxHeight\":%u,\"visibleDensity\":%.8f,\"fovs\":[",vendor,width,height,renderWidth,renderHeight,maxWidth,maxHeight,density);
     for(unsigned i=0;i<2;++i){auto& f=located[i].fov;fprintf(output,"%s[%.8f,%.8f,%.8f,%.8f]",i?",":"",f.angleLeft,f.angleRight,f.angleUp,f.angleDown);}fprintf(output,"]}\n");result=0;
    }else fprintf(stderr,"FOV-compensated render extent invalid or exceeds runtime maximum: %ux%u\n",renderWidth,renderHeight);
    }
   }
  }
 }
 if(destroy)destroy(instance);FreeLibrary(loader);
 if(result==0&&(fflush(output)!=0||ferror(output))){fprintf(stderr,"Cannot write headset size result file.\n");result=7;}
 return result;
}

