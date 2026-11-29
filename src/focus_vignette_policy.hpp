#pragma once
#include <array>
#include <cmath>
#include <cstddef>

namespace thief {
// PostProcessingConst, native 17334d0: 436 defined bytes in a 448-byte
// allocation. CS_PrePostProcessing tests m_vignetteParams0.x > .5 before
// multiplying RGB by the screen-centred ellipse. No target/aim data lives here.
inline bool suppressNativeFocusVignette(std::array<float,112>& c,
 bool nativeHandFocus,bool cinema,bool baseline){
 if(!nativeHandFocus||cinema||baseline)return false;
 for(size_t i=44;i<52;++i)if(!std::isfinite(c[i]))return false;
 if(c[44]!=1.f||c[45]<=0.f||c[46]<=0.f||c[47]<=0.f)return false;
 for(size_t i=0;i<2;++i){
  const float pixel=c[68+i],size=c[70+i];
  if(!std::isfinite(pixel)||!std::isfinite(size)||size<16.f||size>32768.f||
     std::abs(pixel*size-1.f)>.002f)return false;
 }
 c[44]=0.f; // Only the visual vignette enable; leave every other byte intact.
 return true;
}
}
