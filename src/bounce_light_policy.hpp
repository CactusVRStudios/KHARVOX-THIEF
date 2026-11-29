#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace thief {
// Both native bounce shaders reconstruct a symmetric view-space ray before
// applying these three world rows. They do not use the rows for normals.
// Fold the complete projection center (including native jitter) into Z.
inline bool correctBounceReconstruction(float* rows,const std::array<float,4>& screen,
 const std::array<float,16>& p,const std::array<float,16>& world){
 for(float v:p)if(!std::isfinite(v))return false;
 for(float v:world)if(!std::isfinite(v))return false;
 for(float v:screen)if(!std::isfinite(v))return false;
 if(p[0]>=-.001f||p[5]<=.001f||std::abs(p[11]-1)>1e-5f||std::abs(p[15])>1e-5f)return false;
 if(std::abs(screen[0]*p[0]-1)>1e-4f||std::abs(screen[1]*p[5]-1)>1e-4f||
    screen[2]!=p[10]||screen[3]!=p[14])return false;
 for(unsigned r=0;r<3;++r)for(unsigned c=0;c<4;++c)
  if(rows[r*4+c]!=world[c*4+r])return false;
 const float sx=-p[8]/p[0],sy=-p[9]/p[5];
 if(std::abs(sx)>5||std::abs(sy)>5)return false;
 for(unsigned r=0;r<3;++r)rows[r*4+2]+=sx*rows[r*4]+sy*rows[r*4+1];
 return true;
}

// Key by the actual RSM reconstruction/settings, not a recycled allocation.
// Caller serializes access. Cache only within a frame and eye-history epoch.
class BouncePairSeeds {
 struct Entry {uint64_t frame{},epoch{};uintptr_t params{};std::array<unsigned char,216> key{};uint32_t seed{};bool valid{};};
 std::array<Entry,8> entries{};
 unsigned next{};
public:
 bool apply(uint64_t frame,uint64_t epoch,uintptr_t params,unsigned eye,std::array<unsigned char,224>& data){
  if(eye>1)return false;
  std::array<unsigned char,216> key{};memcpy(key.data(),data.data(),key.size());
  uint32_t seed{};memcpy(&seed,key.data()+0xc8,4);memset(key.data()+0xc8,0,4);
  for(auto& e:entries)if(e.valid&&e.frame==frame&&e.epoch==epoch&&e.params==params&&e.key==key){
   // Preserve the first-eye sample even if the native builder visits twice.
   memcpy(data.data()+0xc8,&e.seed,4);return true;
  }
  if(eye!=0)return false;
  auto& e=entries[next++%entries.size()];e={frame,epoch,params,key,seed,true};return true;
 }
};
}
