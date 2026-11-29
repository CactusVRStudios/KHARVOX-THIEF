#pragma once
#include "stereo_bridge.hpp"
#include <memory>
namespace thief {
// Native render inputs copied once per real eye, before the game can reuse them.
struct FrameGenerationInput {
 Microsoft::WRL::ComPtr<ID3D12Resource> depth,motion;
 DXGI_FORMAT depthView{},motionView{};
 std::array<unsigned char,0x400> camera{};
 float jitterX{},jitterY{},mvX{},mvY{};
 unsigned width{},height{},flags{};
};
bool frameGenerationRequested();
bool frameGenerationCaptureEnabled();
std::shared_ptr<FrameGenerationInput> captureFrameGenerationInput(ID3D12GraphicsCommandList*,ID3D12Resource* depth,ID3D12Resource* motion,const std::array<unsigned char,0x400>& camera,unsigned width,unsigned height,float jitterX,float jitterY,float mvX,float mvY,unsigned flags,
 D3D12_RESOURCE_STATES depthState=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
 D3D12_RESOURCE_STATES motionState=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
 bool depthOnly=false);
void paceFrameGeneration();
struct FrameGenerationStatus {const char* state="off";double realHz{},generatedHz{},gpuMs{};uint64_t evaluations{},gaps{},errors{};bool external{};};
FrameGenerationStatus frameGenerationStatus();
class FrameGenerator {
 struct Impl;std::unique_ptr<Impl> impl;
public:
 FrameGenerator(ID3D12Device*,ID3D12CommandQueue*,bool external=false);
 ~FrameGenerator();
 // Called only by the XR thread. GPU generation is polled, never waited here.
 std::shared_ptr<const StereoPair> select(std::shared_ptr<const StereoPair> real,bool gameplay,XrDuration period);
 void submitted(const std::shared_ptr<const StereoPair>&,bool success);
};
}
