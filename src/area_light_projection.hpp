#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>

namespace thief {
// Some lights admitted by the stereo render frustum have not visited the
// earlier native projection-camera preparation. ConvertToLightDesc then leaves
// their matrix zero. For an unshadowed orthographic area light this makes the
// pixel shader's XY bounds/fade constant, exposing the 16x16 culling tiles.
// Recover just its two projection rows from the SAME box used by native culling.
// Never change a prepared projection, shadow lookup, culling volume or light color.
inline std::optional<std::array<float,8>> missingAreaLightProjection(
 const std::array<float,83>& light,const std::array<float,16>& viewToWorld,
 const std::array<float,3>& origin){
 uint32_t type{};std::memcpy(&type,&light[8],4);
 if((type&0x4f)!=0x41||(type&0xe00)||!std::isfinite(light[26])||light[26]>=0)return {};
 for(unsigned i=30;i<42;++i)if(light[i]!=0)return {};
 for(float v:viewToWorld)if(!std::isfinite(v))return {};
 for(float v:origin)if(!std::isfinite(v))return {};
 if(std::abs(viewToWorld[3])+std::abs(viewToWorld[7])+std::abs(viewToWorld[11])>1e-5||
    std::abs(viewToWorld[15]-1)>1e-5)return {};
 for(unsigned a=0;a<3;++a)for(unsigned b=0;b<3;++b){
  double dot{};for(unsigned c=0;c<3;++c)dot+=double(viewToWorld[a*4+c])*viewToWorld[b*4+c];
  if(std::abs(dot-(a==b?1.:0.))>1e-3)return {};
 }
 using V=std::array<double,3>;std::array<V,8> v{};
 for(unsigned n=0;n<8;++n)for(unsigned a=0;a<3;++a){
  v[n][a]=light[55+n*3+a];if(!std::isfinite(v[n][a]))return {};
 }
 V x{},y{},forward{},center{};double xx{},yy{},xy{},ff{};
 for(unsigned a=0;a<3;++a){
  x[a]=v[3][a]-v[0][a];y[a]=v[1][a]-v[0][a];forward[a]=v[4][a]-v[0][a];
  center[a]=(v[0][a]+v[1][a]+v[2][a]+v[3][a])*.25;
  xx+=x[a]*x[a];yy+=y[a]*y[a];xy+=x[a]*y[a];ff+=forward[a]*forward[a];
 }
 if(xx<1e-6||yy<1e-6||ff<1e-6||xx>1e8||yy>1e8||ff>1e10||
    std::abs(xy)>1e-3*std::sqrt(xx*yy))return {};
 // Native ordering: Y spans vertices0->1; X spans0->3. The shader's
 // halfWidth/halfHeight names correspond to those same Y/X axes.
 if(!std::isfinite(light[79])||!std::isfinite(light[80])||light[79]<=0||light[80]<=0||
    std::abs(std::sqrt(xx)-2*light[80])>.002*std::sqrt(xx)||
    std::abs(std::sqrt(yy)-2*light[79])>.002*std::sqrt(yy))return {};
 const double tolerance=1e-4*std::sqrt(xx+yy+ff)+1e-4;
 double xf{},yf{};
 for(unsigned a=0;a<3;++a){
  xf+=x[a]*forward[a];yf+=y[a]*forward[a];
  if(std::abs(v[2][a]-(v[0][a]+x[a]+y[a]))>tolerance)return {};
  for(unsigned n=1;n<4;++n)if(std::abs(v[n+4][a]-v[n][a]-forward[a])>tolerance)return {};
 }
 if(std::abs(xf)>1e-3*std::sqrt(xx*ff)||std::abs(yf)>1e-3*std::sqrt(yy*ff))return {};
 V relativeCenter{};
 for(unsigned a=0;a<3;++a){
  relativeCenter[a]=double(viewToWorld[12+a])-origin[a];
  for(unsigned c=0;c<3;++c)relativeCenter[a]+=center[c]*viewToWorld[c*4+a];
 }
 std::array<float,8> rows{};
 for(unsigned row=0;row<2;++row){
  V axis{};double translation{};
  for(unsigned a=0;a<3;++a){
   for(unsigned c=0;c<3;++c)axis[a]+=(row?y[c]*2/yy:x[c]*2/xx)*viewToWorld[c*4+a];
   rows[row*4+a]=float(axis[a]);translation-=axis[a]*relativeCenter[a];
  }
  rows[row*4+3]=float(translation);
 }
 for(float value:rows)if(!std::isfinite(value))return {};
 return rows;
}
}
