#pragma once
#include <cstddef>
#include <cstring>

namespace thief {
struct ParticleOriginLayout {
 std::size_t current,previous,extent;
 bool isOrigin(std::size_t offset) const {return offset==current||offset==previous;}
 void rebase(unsigned char* provider,const float* now,const float* prior) const {
  std::memcpy(provider+current,now,3*sizeof(float));
  std::memcpy(provider+previous,prior,3*sizeof(float));
 }
};
// Native global builders 19459e0 (U4) and 1a3ed60 (TLL). Each stores XYZ
// separately; the fourth lane and the material constants following it survive.
constexpr ParticleOriginLayout particleOriginLayout(bool legacy){
 return legacy?ParticleOriginLayout{0x6b0,0x6c0,0x730}:ParticleOriginLayout{0x620,0x630,0x6a0};
}
}
