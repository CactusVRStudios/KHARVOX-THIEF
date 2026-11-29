#pragma once
#include <dxgiformat.h>
#include <cstdint>
#include <span>
#include <algorithm>
namespace thief {
struct XrColorPlan {DXGI_FORMAT target{DXGI_FORMAT_UNKNOWN};bool convert{};};
// Native SDR backbuffer bytes are gamma-encoded even when its DXGI resource
// says UNORM. OpenXR consumes UNORM as linear; support for that source format
// does not make a byte-for-byte copy colorimetrically correct (SteamVR offers
// R10G10B10A2_UNORM, VDXR commonly doesn't). Prefer an explicit sRGB target.
inline XrColorPlan xrSdrColorPlan(DXGI_FORMAT source,std::span<const int64_t> formats){
 auto supported=[&](DXGI_FORMAT f){return std::find(formats.begin(),formats.end(),int64_t(f))!=formats.end();};
 const bool srgb=source==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB||source==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
 if(srgb&&supported(source))return {source,false};
 if(source!=DXGI_FORMAT_R10G10B10A2_UNORM&&source!=DXGI_FORMAT_R8G8B8A8_UNORM&&source!=DXGI_FORMAT_B8G8R8A8_UNORM)return {};
 for(auto f:{DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,DXGI_FORMAT_R16G16B16A16_FLOAT})if(supported(f))return {f,true};
 return {}; // Never silently publish nonlinear SDR into a linear swapchain.
}
}
