#pragma once
#include <array>
#include <cmath>
#include <cstring>
#include <cstdint>

namespace thief {
// A stability fallback, not a reconstruction fix: native SSR cannot see rays
// leaving an eye's image. Its hard hit/miss boundary then selects SSR in one
// eye and the environment probe in the other. Returning no SSR hit lets the
// original deferred shader use its world-space probe reflection in BOTH eyes.
// Direct lights, shadows, AO, probe lookup and material parameters are intact.
// Dynamic objects visible only through SSR lose that reflected detail.
// A cinema screen still contains two independently rendered eyes. The SSR
// hit/miss disagreement is a stereo limitation, regardless of presentation.
// The caller must validate an active native eye; only baseline stays native.
template<std::size_t N>
inline bool applyStereoReflectionFallback(std::array<float,N>& c,bool baseline){
 static_assert(N==56||N==60);
 constexpr auto dimensions=N-4;
 if(baseline)return false;
 // Complete native PS_Ssr constants, after 18ecb96. Do not touch a settings
 // pointer: the engine copies/reuses those allocations between render jobs.
 for(unsigned i=0;i<35;++i)if(!std::isfinite(c[i]))return false;
 for(unsigned i=36;i<47;++i)if(!std::isfinite(c[i]))return false;
 for(auto i=dimensions;i<N;++i)if(!std::isfinite(c[i]))return false;
 if(c[15]!=1||c[36]>=-.001f||c[37]<=.001f||c[42]<0||c[42]>1||c[43]<0||c[43]>1||
    c[dimensions]<64||c[dimensions+1]<64||c[dimensions]>16384||c[dimensions+1]>16384||
    std::abs(c[dimensions]*c[dimensions+2]-1)>1e-4f||std::abs(c[dimensions+1]*c[dimensions+3]-1)>1e-4f)return false;
 uint32_t steps{};std::memcpy(&steps,&c[47],4);if(steps!=8&&steps!=16)return false;
 // PS_Ssr/CS_Ssr compare material roughness [0,1] to maxRoughness before
 // tracing. A negative maximum writes rgba=0 (no hit), including water SSR.
 // This writes only this eye's fresh CB, never shared scene/settings memory.
 c[43]=-1;
 return true;
}
}
