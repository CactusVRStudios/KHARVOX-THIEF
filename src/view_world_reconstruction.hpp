#pragma once
#include <array>
#include <cmath>
#include <cstring>

namespace thief {
// Native BuildConstants (1878470) writes ViewWorldParameters as three rows:
// [WorldX/P00, WorldY/P11, WorldZ, CameraPosition]. Physical GBuffer decals
// subtract ProjectionJitterOffsets, linearize t82 depth, then multiply
// ((ndcX-jx)*Z, (ndcY-jy)*Z, Z, 1) by these rows (PS c4[142..144]).
// An asymmetric VR lens also has a NON-jitter optical-center offset. Fold
// only that missing offset into the Z column. Jitter, depth, origin and
// all forward/normal matrices retain their native meanings.
// Call once, immediately after building a PRIVATE eye viewport block.
inline bool correctViewWorldReconstruction(std::array<unsigned char,0x430>& block,
                                           const std::array<unsigned char,0x400>& camera,
                                           std::array<unsigned char,0x430>* screenRayBlock=nullptr) {
 std::array<float,16> p{},world{},gpu{};
 std::array<float,12> rows{};
 std::array<float,4> jitter{};
 std::memcpy(p.data(),camera.data()+0x80,sizeof(p));
 std::memcpy(world.data(),camera.data(),sizeof(world));
 std::memcpy(gpu.data(),block.data()+0xc0,sizeof(gpu));
 std::memcpy(rows.data(),block.data()+0x320,sizeof(rows));
 std::memcpy(jitter.data(),block.data()+0x360,sizeof(jitter));
 for(float v:p)if(!std::isfinite(v))return false;
 for(float v:world)if(!std::isfinite(v))return false;
 for(float v:rows)if(!std::isfinite(v))return false;
 for(float v:jitter)if(!std::isfinite(v))return false;
 if(p[0]>=-.001f||p[5]<=.001f||std::abs(p[11]-1)>1e-5f||std::abs(p[15])>1e-5f)return false;
 for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)
  if(gpu[r*4+c]!=p[c*4+r])return false;
 // Reject an unfamiliar builder layout or accidental second application.
 const auto close=[](float a,float b){return std::abs(a-b)<=1e-5f*(1+std::abs(b));};
 for(unsigned r=0;r<3;++r)
  if(!close(rows[r*4],world[r]/p[0])||!close(rows[r*4+1],world[4+r]/p[5])||
     !close(rows[r*4+2],world[8+r])||!close(rows[r*4+3],world[12+r]))return false;
 const float ox=p[8]-jitter[0],oy=p[9]-jitter[1];
 if(std::abs(ox)>5||std::abs(oy)>5)return false;
 std::array<float,3> z{};
 for(unsigned r=0;r<3;++r){
  z[r]=rows[r*4+2]-ox*rows[r*4]-oy*rows[r*4+1];
  if(!std::isfinite(z[r]))return false;
 }
 // CloudShadow reconstructs a view-space ray with ScreenViewXyParameters
 // (c4[141]) first. That ray ALREADY includes the projection center. It
 // therefore needs the native Z column, unlike the decal NDC-ray consumer.
 // Retain a separate immutable provider; never undo the decal correction
 // on the shared scene viewport while other render jobs are using it.
 if(screenRayBlock)*screenRayBlock=block;
 for(unsigned r=0;r<3;++r)std::memcpy(block.data()+0x328+r*16,&z[r],sizeof(float));
 return true;
}
}
