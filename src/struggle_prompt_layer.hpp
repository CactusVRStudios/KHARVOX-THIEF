#pragma once
// GDI + fenced D3D12 upload adapted from Circle's performance panel,
// Copyright (c) 2026 KHARVOX CIRCLE contributors, EternalVR contributors,
// Cactus. MIT: licenses/CIRCLE-MIT.txt. Level placement follows the game HUD.
#include "struggle_prompt.hpp"
#include "community_motion.hpp"
#include "controller_prompts.hpp"
#include "hud/hud_projection.hpp"

template<class Api> class StrugglePromptLayer {
 static constexpr UINT width=1024,height=96,pitch=width*4;
 Api& xr;XrSession session;XrSpace local;ID3D12Device* device;ID3D12CommandQueue* queue;
 XrSwapchain swap{};DXGI_FORMAT format{DXGI_FORMAT_UNKNOWN};
 std::vector<XrSwapchainImageD3D12KHR> images;
 ComPtr<ID3D12Resource> upload;ComPtr<ID3D12CommandAllocator> allocator;
 ComPtr<ID3D12GraphicsCommandList> list;ComPtr<ID3D12Fence> fence;
 uint64_t value{},recenter{};uint32_t index{};float yaw{};double previousTime{};
 bool pending{},acquired{},ready{},failed{};
 const char* shownText{};const char* pendingText{};
 bool fail(const char* why){failed=true;logf("VR struggle prompt layer disabled: %s",why);return false;}
 std::vector<unsigned char> pixels(const char* text){
  if(!strcmp(text,"wheel")){
   std::vector<unsigned char> rgba(pitch*height,0);
   for(unsigned y=0;y<96;++y)for(unsigned x=0;x<96;++x){
    const float dx=float(x)-47.5f,dy=float(y)-47.5f,r=std::hypot(dx,dy);
    const bool index=std::abs(dx)<3&&dy<-31&&dy>-46;
    const bool rim=r>36&&r<41;
    const bool spoke=r<38&&(std::abs(dy)<2.5f||(dy>0&&std::abs(dx)<2.5f));
    if(!rim&&!index&&!spoke&&r>8)continue;
    auto* p=rgba.data()+(size_t(y)*width+x)*4;
    p[0]=p[1]=p[2]=index?255:205;p[3]=index?255:210;
   }
   return rgba;
  }
  if(!strcmp(text,"portrait finder")){
   std::vector<unsigned char> rgba(pitch*height,0);
   for(unsigned y=8;y<88;++y)for(unsigned x=8;x<88;++x){
    const unsigned dx=std::min(x-8,87-x),dy=std::min(y-8,87-y);
    if(std::min(dx,dy)>=3||std::max(dx,dy)>=16)continue;
    const size_t i=(size_t(y)*width+x)*4;
    std::fill_n(rgba.data()+i,4,255);
   }
   return rgba;
  }
  std::vector<unsigned char> result;HDC dc=CreateCompatibleDC(nullptr);if(!dc)return result;
  BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-LONG(height);
  info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
  void* bits{};auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
  if(!bitmap){DeleteDC(dc);return result;}auto oldBitmap=SelectObject(dc,bitmap);
  auto font=CreateFontW(-42,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,ANSI_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");
  auto oldFont=font?SelectObject(dc,font):nullptr;RECT area{0,0,width,height};auto brush=CreateSolidBrush(RGB(12,19,25));
  FillRect(dc,&area,brush);DeleteObject(brush);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(240,235,213));
  DrawTextA(dc,text,-1,&area,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);GdiFlush();
  result.resize(pitch*height);const auto bgra=static_cast<const unsigned char*>(bits);const bool bgr=format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
  for(size_t i=0;i<result.size();i+=4){result[i]=bgra[i+(bgr?0:2)];result[i+1]=bgra[i+1];result[i+2]=bgra[i+(bgr?2:0)];result[i+3]=255;}
  if(font){SelectObject(dc,oldFont);DeleteObject(font);}SelectObject(dc,oldBitmap);DeleteObject(bitmap);DeleteDC(dc);return result;
 }
 bool initialize(){
  if(format==DXGI_FORMAT_UNKNOWN)return fail("sRGB format");
  XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};sc.usageFlags=XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT|XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
  sc.format=format;sc.sampleCount=sc.faceCount=sc.arraySize=sc.mipCount=1;sc.width=width;sc.height=height;
  if(XR_FAILED(xr.xrCreateSwapchain(session,&sc,&swap)))return fail("swapchain");
  uint32_t count{};if(XR_FAILED(xr.xrEnumerateSwapchainImages(swap,0,&count,nullptr))||!count)return fail("image count");
  images.assign(count,{XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR});
  if(XR_FAILED(xr.xrEnumerateSwapchainImages(swap,count,&count,reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data()))))return fail("images");
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
  D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=pitch*height;desc.Height=1;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload)))||
     FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)))||
     FAILED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)))||
     FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))))return fail("upload resources");
  excludeDrawList(list.Get());if(FAILED(list->Close()))return fail("initial close");return true;
 }
public:
 StrugglePromptLayer(Api& a,XrSession s,XrSpace l,ID3D12Device* d,ID3D12CommandQueue* q,const std::vector<int64_t>& formats):xr(a),session(s),local(l),device(d),queue(q){
  for(auto f:{DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB})if(std::find(formats.begin(),formats.end(),int64_t(f))!=formats.end()){format=f;break;}
 }
 bool fill(XrCompositionLayerQuad& quad,bool projection,const XrPosef& head,uint64_t recenterSerial,bool portrait=false){
  if(failed)return false;
  // Drain submitted uploads even while paused or hidden. Never reuse the
  // allocator/upload before GPU completion; there is no CPU fence wait here.
  if(pending){const auto done=fence->GetCompletedValue();if(done==UINT64_MAX)return fail("device removed");
   if(done>=value){XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    if(XR_FAILED(xr.xrReleaseSwapchainImage(swap,&release)))return fail("release");
    pending=acquired=false;ready=true;shownText=pendingText;
    logf("VR struggle prompt texture ready: %s; both eyes, outside FrameGen",shownText);
   }
  }
  const auto now=GetTickCount64();const auto hands=thief::hands::latest();
  if(!projection||!hands.focused||!hands.tick||now<hands.tick||now-hands.tick>100){
   previousTime=0;return false;
  }
  const auto motion=thief::motionFrame(hands,now);
  const bool wheel=!portrait&&motion.indicator()&&hands.hands[0].tracked&&hands.hands[1].tracked;
  const char* text=portrait?"portrait finder":wheel?"wheel":nullptr;
  if(!portrait&&!wheel){
   const bool right=thief::alphaSettings().leftLayout==thief::AlphaSettings::LeftLayout::Full;
   text=thief::nativeStrugglePromptActive(now)?thief::strugglePromptText(hands.hands[right?1:0].profile,right):thief::currentPhysicalMeleeHint(now);
   if(!text){previousTime=0;return false;}
  }
  if(!swap&&!initialize())return false;
  // Static text is uploaded only once, or after a controller-profile change.
  if(!pending&&(!ready||strcmp(shownText,text))){
   if(!acquired){XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if(XR_FAILED(xr.xrAcquireSwapchainImage(swap,&acquire,&index)))return fail("acquire");acquired=true;
   }
   XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};wait.timeout=0;const auto status=xr.xrWaitSwapchainImage(swap,&wait);
   if(XR_FAILED(status))return fail("wait");
   if(status==XR_SUCCESS){
    if(index>=images.size())return fail("image index");const auto image=pixels(text);if(image.empty())return fail("text rasterization");
    void* mapped{};D3D12_RANGE noRead{};if(FAILED(upload->Map(0,&noRead,&mapped)))return fail("map");memcpy(mapped,image.data(),image.size());upload->Unmap(0,nullptr);
    if(FAILED(allocator->Reset())||FAILED(list->Reset(allocator.Get(),nullptr)))return fail("reset");
    auto b=barrier(images[index].texture,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST);list->ResourceBarrier(1,&b);
    D3D12_TEXTURE_COPY_LOCATION dst{images[index].texture,D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX},src{upload.Get(),D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
    src.PlacedFootprint.Footprint={format,width,height,1,pitch};list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
    std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);if(FAILED(list->Close()))return fail("close");
    pendingText=text;ID3D12CommandList* lists[]{list.Get()};pending=true;queue->ExecuteCommandLists(1,lists);
    if(FAILED(queue->Signal(fence.Get(),++value)))return fail("signal");
   }
  }
  if(!ready||strcmp(shownText,text))return false;
  if(wheel){
   previousTime=0;
   quad={XR_TYPE_COMPOSITION_LAYER_QUAD};quad.space=local;quad.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
   quad.layerFlags=XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT|XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
   quad.subImage.swapchain=swap;quad.subImage.imageRect.extent={96,96};quad.size={.10f,.10f};
   const circlevr::Quat q{head.orientation.x,head.orientation.y,head.orientation.z,head.orientation.w};
   const auto offset=circlevr::rotate(q,{0,-.37f,-.78f});
   const auto rotation=q*circlevr::Quat::fromAxisAngle({0,0,1},motion.tilt);
   quad.pose={{rotation.x,rotation.y,rotation.z,rotation.w},{head.position.x+offset.x,head.position.y+offset.y,head.position.z+offset.z}};
   return true;
  }
  if(portrait){
   previousTime=0;
   quad={XR_TYPE_COMPOSITION_LAYER_QUAD};quad.space=local;quad.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
   quad.layerFlags=XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
   quad.subImage.swapchain=swap;quad.subImage.imageRect.extent={96,96};const float measured=thief::portraitDepth(now);
   const float distance=measured>0?measured/thief::alphaSettings().scale:1.f;
   quad.size={.12f*distance,.12f*distance};
   quad.pose=head;
   const auto offset=circlevr::rotate(circlevr::Quat{head.orientation.x,head.orientation.y,head.orientation.z,head.orientation.w},{0,0,-distance});
   quad.pose.position={head.position.x+offset.x,head.position.y+offset.y,head.position.z+offset.z};
   return true;
  }
  const double time=now*.001,dt=previousTime?time-previousTime:0;previousTime=time;
  const auto forward=circlevr::rotate(circlevr::Quat{head.orientation.x,head.orientation.y,head.orientation.z,head.orientation.w},{0,0,-1});
  const float target=std::atan2(-forward.x,-forward.z);
  if(!std::isfinite(target))return false;
  if(!std::isfinite(yaw)||dt<=0||dt>.25||recenter!=recenterSerial)yaw=target;else yaw=circle::motor::followHudYaw(yaw,target,dt);recenter=recenterSerial;
  circlevr::Pose p{circlevr::Quat::fromAxisAngle({0,1,0},yaw),{head.position.x,head.position.y,head.position.z}};
  const auto placed=circlevr::xr_math::cinemaQuadPose(p,2.f);
  quad={XR_TYPE_COMPOSITION_LAYER_QUAD};quad.space=local;quad.eyeVisibility=XR_EYE_VISIBILITY_BOTH;quad.subImage.swapchain=swap;
  quad.subImage.imageRect.extent={width,height};quad.size={1.35f,1.35f*height/width};
  quad.pose={{placed.orientation.x,placed.orientation.y,placed.orientation.z,placed.orientation.w},{placed.position.x,placed.position.y-.38f,placed.position.z}};
  return true;
 }
 bool destroy(){
  if(pending){auto done=fence->GetCompletedValue();
   if(done<value){HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(event){const bool registered=SUCCEEDED(fence->SetEventOnCompletion(value,event));if(registered)WaitForSingleObject(event,2000);done=fence->GetCompletedValue();if(!registered||done>=value)CloseHandle(event);}}
   if(done<value||done==UINT64_MAX){upload.Detach();allocator.Detach();list.Detach();fence.Detach();logf("VR struggle prompt retaining in-flight GPU resources");return false;}
  }
  if(swap)xr.xrDestroySwapchain(swap);swap={};return true;
 }
};
