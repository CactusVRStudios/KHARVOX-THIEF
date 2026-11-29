#pragma once
#include <memory>
#include <future>
#include <string>
#include <windows.h>
#include <d3d12.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include "cinema_room_policy.hpp"
namespace thief {
// Source is immutable/leased by the caller until its recording submission fences.
struct RoomSample {ID3D12Resource* texture{};bool linearHdr{},linearSdr{};XrRect2Di crop{};D3D12_RESOURCE_STATES state{D3D12_RESOURCE_STATE_COMMON};DXGI_FORMAT viewFormat{DXGI_FORMAT_UNKNOWN};};
class CinemaRoom {
 struct Impl;std::unique_ptr<Impl> p;
public:
 static constexpr float screenWidth=7.f,screenDistance=5.f,screenLift=1.24f;
 CinemaRoom();~CinemaRoom();
 CinemaRoom(const CinemaRoom&)=delete;CinemaRoom& operator=(const CinemaRoom&)=delete;
 void initialize(PFN_xrGetInstanceProcAddr,XrInstance,XrSession,XrSpace,ID3D12Device*,ID3D12CommandQueue*,DXGI_FORMAT,const XrViewConfigurationView*,const wchar_t* asset);
 // D3D/texture preparation can run off the XR frame thread. Attach only after it completes.
 void prepare(ID3D12Device*,ID3D12CommandQueue*,DXGI_FORMAT,const XrViewConfigurationView*,const wchar_t* asset);
 void attachXr(PFN_xrGetInstanceProcAddr,XrInstance,XrSession,XrSpace);
 unsigned sampleCount()const;
 // Mono capture records within its existing pinned/fenced conversion list.
 void recordMonoSample(ID3D12GraphicsCommandList*,const RoomSample&);
 void monoSampleCompleted();
 const XrCompositionLayerBaseHeader* render(const XrView*,const XrPosef& screen,const RoomSample* stereo,double dt,bool blankScreen=false,const uint32_t* introPixels=nullptr);
 bool gpuSafe()const;
 RoomGains gains()const;
 std::array<RoomEdgeColor,24> edgeColors()const;
};
struct CinemaRoomLoadResult {std::unique_ptr<CinemaRoom> room;std::string error;};
std::future<CinemaRoomLoadResult> loadCinemaRoomAsync(ID3D12Device*,ID3D12CommandQueue*,DXGI_FORMAT,const XrViewConfigurationView*,const wchar_t* asset);
}
