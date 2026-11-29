#include "frame_generation.hpp"
#include "alpha_settings.hpp"
#include <mutex>
#include <atomic>
namespace thief {
namespace {
D3D12_RESOURCE_BARRIER transition(ID3D12Resource* r,D3D12_RESOURCE_STATES a,D3D12_RESOURCE_STATES b){D3D12_RESOURCE_BARRIER v{};v.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;v.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,a,b};return v;}
DXGI_FORMAT depthView(DXGI_FORMAT f){switch(f){
 case DXGI_FORMAT_D32_FLOAT:case DXGI_FORMAT_R32_TYPELESS:case DXGI_FORMAT_R32_FLOAT:return DXGI_FORMAT_R32_FLOAT;
 case DXGI_FORMAT_D24_UNORM_S8_UINT:case DXGI_FORMAT_R24G8_TYPELESS:return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
 case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:case DXGI_FORMAT_R32G8X24_TYPELESS:return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
 default:return DXGI_FORMAT_UNKNOWN;
}}
DXGI_FORMAT copyFormat(DXGI_FORMAT f){switch(f){case DXGI_FORMAT_D32_FLOAT:return DXGI_FORMAT_R32_TYPELESS;case DXGI_FORMAT_D24_UNORM_S8_UINT:return DXGI_FORMAT_R24G8_TYPELESS;case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:return DXGI_FORMAT_R32G8X24_TYPELESS;default:return f;}}
bool motionFormat(DXGI_FORMAT f){return f==DXGI_FORMAT_R16G16_FLOAT||f==DXGI_FORMAT_R16G16B16A16_FLOAT||f==DXGI_FORMAT_R32G32_FLOAT||f==DXGI_FORMAT_R32G32B32A32_FLOAT;}
bool same(const D3D12_RESOURCE_DESC& a,const D3D12_RESOURCE_DESC& b){return a.Width==b.Width&&a.Height==b.Height&&a.Format==b.Format;}
}
bool frameGenerationRequested(){static const bool v=alphaFlag("THIEF_FRAME_GENERATION",false)&&!alphaFlatTestEnabled();return v;}
std::shared_ptr<FrameGenerationInput> captureFrameGenerationInput(ID3D12GraphicsCommandList* list,ID3D12Resource* depth,ID3D12Resource* motion,const std::array<unsigned char,0x400>& camera,unsigned width,unsigned height,float jx,float jy,float mx,float my,unsigned flags,D3D12_RESOURCE_STATES depthState,D3D12_RESOURCE_STATES motionState,bool depthOnly){
 // FrameGen shares these immutable guides with laser/magazine occlusion.
 // Without FrameGen, copy only depth for a latched visible overlay.
 // Do not resample live input here: a release between eyes must not discard
 // the right eye's depth while its paired visual is still present.
 if(!list||!depth||(!depthOnly&&!motion))return {};
 auto d=depth->GetDesc(),m=depthOnly?D3D12_RESOURCE_DESC{}:motion->GetDesc();auto df=depthView(d.Format);
 auto valid=[&](const D3D12_RESOURCE_DESC& v){return v.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D&&v.MipLevels==1&&v.DepthOrArraySize==1&&v.SampleDesc.Count==1&&v.Width>=width&&v.Height>=height;};
 // Native SR flags: reject unfamiliar jittered MVs rather than silently using
 // them as unjittered optical-flow inputs. Native observed flags are 0x63.
 if(!width||!height||!valid(d)||df==DXGI_FORMAT_UNKNOWN||(!depthOnly&&(!valid(m)||!motionFormat(m.Format)||(flags&4)))){
  static std::atomic<unsigned> reports{};if(reports++<4)logf("FG inputs rejected depth=%u %llux%u motion=%u %llux%u flags=%x",d.Format,d.Width,d.Height,m.Format,m.Width,m.Height,flags);return {};
 }
 Microsoft::WRL::ComPtr<ID3D12Device> device,other;
 if(FAILED(depth->GetDevice(IID_PPV_ARGS(&device)))||(!depthOnly&&(FAILED(motion->GetDevice(IID_PPV_ARGS(&other)))||device!=other)))return {};
 // This is a plain immutable texture copy, never a depth-stencil allocation.
 // FrameGen and XR laser/ammo occlusion can read it on independent queues.
 d.Format=copyFormat(d.Format);d.Flags=D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;d.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
 m.Flags=D3D12_RESOURCE_FLAG_NONE;m.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
 struct Pool {std::mutex mutex;std::array<std::shared_ptr<FrameGenerationInput>,12> slots;};
 static auto* pool=new Pool;std::lock_guard lock(pool->mutex);
 auto matches=[&](const auto& slot){return slot&&same(slot->depth->GetDesc(),d)&&
   (depthOnly?!slot->motion:(slot->motion&&same(slot->motion->GetDesc(),m)));};
 std::shared_ptr<FrameGenerationInput>* free{};
 for(auto& slot:pool->slots)if(!slot||slot.use_count()==1){
  if(!free)free=&slot;
  if(matches(slot)){free=&slot;break;}
 }
 if(!free)return {}; // bounded leases, never overwrite a consumer's input
 if(!matches(*free)){
  auto input=std::make_shared<FrameGenerationInput>();D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
  if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&input->depth)))||
     (!depthOnly&&FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&m,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&input->motion)))))return {};
  *free=std::move(input);
 }
 auto result=*free;result->depthView=df;result->motionView=m.Format;result->camera=camera;
 result->width=width;result->height=height;result->jitterX=jx;result->jitterY=jy;result->mvX=mx;result->mvY=my;result->flags=flags;
 // DLSS uses combined SRV states; the non-upscaled temporal pass supplies its
 // native tracker's current states. Restore each exactly, without touching PSO.
 std::array<D3D12_RESOURCE_BARRIER,4> barriers{transition(depth,depthState,D3D12_RESOURCE_STATE_COPY_SOURCE),transition(result->depth.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST)};
 const unsigned count=depthOnly?2:4;
 if(!depthOnly){barriers[2]=transition(motion,motionState,D3D12_RESOURCE_STATE_COPY_SOURCE);barriers[3]=transition(result->motion.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);}
 list->ResourceBarrier(count,barriers.data());list->CopyResource(result->depth.Get(),depth);if(!depthOnly)list->CopyResource(result->motion.Get(),motion);
 for(unsigned i=0;i<count;++i)std::swap(barriers[i].Transition.StateBefore,barriers[i].Transition.StateAfter);list->ResourceBarrier(count,barriers.data());
 static std::atomic<unsigned> reports[2]{};if(reports[depthOnly]++<2)logf("immutable eye guides captured depthOnly=%d depth=%u motion=%u extent=%ux%u nativeMVScale=%.1f,%.1f flags=%x",depthOnly,d.Format,m.Format,width,height,mx,my,flags);
 return result;
}
}
