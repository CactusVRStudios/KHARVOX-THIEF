#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include "cinema_room_client.hpp"
#include <cstdio>
int wmain(int argc,wchar_t** argv){
 namespace c=thief::roomClient;
 if(argc!=2||!c::channel.open(argv[1],false))return 1;
 c::ComPtr<IDXGIFactory4> factory;c::ComPtr<IDXGIAdapter> adapter;c::ComPtr<ID3D12Device> device;c::ComPtr<ID3D12CommandQueue> queue;
 D3D12_COMMAND_QUEUE_DESC q{};
 if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))||FAILED(factory->EnumAdapterByLuid(c::channel.data->adapter,IID_PPV_ARGS(&adapter)))||
    FAILED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))||FAILED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))))return 2;
 XrGraphicsBindingD3D12KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D12_KHR};binding.device=device.Get();binding.queue=queue.Get();
 XrSessionCreateInfo sc{XR_TYPE_SESSION_CREATE_INFO};sc.next=&binding;XrSession session{};
 if(XR_FAILED(c::createSession({},&sc,&session)))return 3;
 XrSwapchain chains[2]{};XrCompositionLayerQuad panels[2]{};const XrCompositionLayerBaseHeader* layers[2]{};
 c::ComPtr<ID3D12DescriptorHeap> rtv;c::ComPtr<ID3D12CommandAllocator> alloc;c::ComPtr<ID3D12GraphicsCommandList> list;
 D3D12_DESCRIPTOR_HEAP_DESC h{};h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;h.NumDescriptors=2;
 if(FAILED(device->CreateDescriptorHeap(&h,IID_PPV_ARGS(&rtv)))||FAILED(device->CreateCommandAllocator(q.Type,IID_PPV_ARGS(&alloc)))||FAILED(device->CreateCommandList(0,q.Type,alloc.Get(),nullptr,IID_PPV_ARGS(&list))))return 4;
 for(unsigned i=0;i<2;i++){
  XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};ci.format=c::channel.data->format;ci.width=64;ci.height=36;
  if(XR_FAILED(c::createSwap(session,&ci,&chains[i])))return 5;
  XrSwapchainImageD3D12KHR image{XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR};uint32_t count{};
  c::images(chains[i],1,&count,reinterpret_cast<XrSwapchainImageBaseHeader*>(&image));
  auto handle=rtv->GetCPUDescriptorHandleForHeapStart();handle.ptr+=i*device->GetDescriptorHandleIncrementSize(h.Type);
  device->CreateRenderTargetView(image.texture,nullptr,handle);float color[]{float(1-i),float(i),0,1};list->ClearRenderTargetView(handle,color,0,nullptr);
  auto& p=panels[i];p.type=XR_TYPE_COMPOSITION_LAYER_QUAD;p.eyeVisibility=i?XR_EYE_VISIBILITY_RIGHT:XR_EYE_VISIBILITY_LEFT;p.size={7,7*9.f/16};p.pose.orientation.w=1;p.pose.position.z=-5;p.subImage={chains[i],{{0,0},{64,36}},0};
  layers[i]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&p);
 }
 if(FAILED(list->Close()))return 6;ID3D12CommandList* lists[]{list.Get()};queue->ExecuteCommandLists(1,lists);
 for(int i=0;i<12;i++){XrFrameState fs{XR_TYPE_FRAME_STATE};if(XR_FAILED(c::waitFrame(session,nullptr,&fs)))return 7;
  XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};end.layerCount=2;end.layers=layers;if(XR_FAILED(c::endFrame(session,&end)))return 8;
 }
 XrFrameState last{XR_TYPE_FRAME_STATE};if(XR_FAILED(c::waitFrame(session,nullptr,&last)))return 9;
 c::destroySession(session);for(auto chain:chains)c::destroySwap(chain);return 0;
}
