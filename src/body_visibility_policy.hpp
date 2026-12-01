#pragma once
#include "common/vector.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <vector>
#include <cstdint>

namespace thief {
enum class BodyVisibility { FullBody, ArmsOnly, HandsOnly };
inline BodyVisibility bodyVisibilityMode(std::string_view text){
 return text=="arms_only"?BodyVisibility::ArmsOnly:text=="hands_only"?BodyVisibility::HandsOnly:BodyVisibility::FullBody;
}
// Material IDs from the two games' character assets. A mesh can contain
// several materials (including fabric on a mesh named "body_skin").
inline bool handSkinMaterial(std::string_view path){
 const auto colon=path.find(':');
 if(colon==path.npos)return false;
 auto id=path.substr(0,colon);
 id.remove_prefix(id.rfind('/')+1);
 for(auto skin:{"newarm-ingame","drake-prison-arms","drake-wound-arms","young-drake-arms",
                "daughter-arms","chloe-arms","arms","auction-arms","nadine-wound-arms",
                "sam-arm-clean","sam-prison-arm-young-clean","sam-dlc-arm"})
  if(id==skin)return true;
 return false;
}
// In asset bind space, not current animated/world coordinates. Derive every
// boundary from this rig, so child proportions and different outfits scale
// with their own skeleton. No live bones, collision or IK targets are changed.
struct BodyVisibilityRegion {
 using V=circlevr::Vec3;
 struct Arm {V shoulder,elbow,wrist,palm;};
 std::array<Arm,2> arms{};
 V pelvis{};
 bool valid()const{
  for(const auto& a:arms){
   const auto upper=circlevr::length(a.elbow-a.shoulder),lower=circlevr::length(a.wrist-a.elbow),hand=circlevr::length(a.palm-a.wrist);
   if(!std::isfinite(upper+lower+hand)||upper<.04f||upper>1||lower<.04f||lower>1||hand<.001f||hand>.3f)return false;
  }
  const float torso=circlevr::length((arms[0].shoulder+arms[1].shoulder)*.5f-pelvis);
  return std::isfinite(torso)&&torso>.1f&&torso<1.2f&&circlevr::length(arms[0].shoulder-arms[1].shoulder)>.08f;
 }
 bool handContains(const Arm& arm,V point)const{
  const auto forearm=arm.wrist-arm.elbow;
  return circlevr::dot(point-arm.wrist,forearm)>=0&&circlevr::length(point-arm.palm)<circlevr::length(forearm)*1.15f;
 }
 bool contains(V p,BodyVisibility mode)const{
  if(mode==BodyVisibility::FullBody)return true;
  if(mode==BodyVisibility::HandsOnly)return handContains(arms[0],p)||handContains(arms[1],p);
  // Reduced modes retain only the anatomical arm/hand regions below.
  // There is no lower-body exception: Arms Only also hides hips and legs.
  for(unsigned h=0;h<2;++h){const auto& a=arms[h];
   const float lower=circlevr::length(a.wrist-a.elbow),upper=circlevr::length(a.elbow-a.shoulder);
   const auto handAxis=(a.wrist-a.elbow)*(1.f/lower);
   // Wrist plane plus a rig-scaled bound excludes unrelated body surfaces.
   // A small cuff overlap keeps the entire wrist skin and rings visible.
   if(circlevr::dot(p-a.wrist,handAxis)>=-.025f*lower&&circlevr::length(p-a.palm)<lower*1.15f)return true;
   const auto outward=a.shoulder-arms[1-h].shoulder;
   if(circlevr::dot(p-a.shoulder,outward)<0)continue;
   auto distance=[](V p,V a,V b){auto d=b-a;const float t=std::clamp(circlevr::dot(p-a,d)/circlevr::dot(d,d),0.f,1.f);return circlevr::length(p-(a+d*t));};
   if(distance(p,a.shoulder,a.elbow)<upper*.65f||distance(p,a.elbow,a.wrist)<lower*.65f)return true;
  }
  return false;
 }
 bool triangle(V a,V b,V c,BodyVisibility mode)const{
  if(mode==BodyVisibility::HandsOnly){
   for(const auto& arm:arms)if(handContains(arm,a)&&handContains(arm,b)&&handContains(arm,c))return true;
   return false;
  }
  // Centroid cut avoids retaining long triangles across the body boundary.
  // Deliberately preserves native vertex order, skin weights and materials.
  return contains((a+b+c)*(1.f/3.f),mode);
 }
};
inline bool selectBodyTriangles(const BodyVisibilityRegion& region,BodyVisibility mode,
 const std::vector<circlevr::Vec3>& vertices,const std::vector<uint16_t>& indices,std::vector<uint16_t>& out){
 if(!region.valid()||vertices.empty()||vertices.size()>65536||indices.size()%3)return false;
 out.clear();out.reserve(indices.size());
 for(size_t i=0;i<indices.size();i+=3){
  if(indices[i]>=vertices.size()||indices[i+1]>=vertices.size()||indices[i+2]>=vertices.size()){out.clear();return false;}
  for(unsigned j=0;j<3;++j){auto p=vertices[indices[i+j]];if(!std::isfinite(p.x+p.y+p.z)){out.clear();return false;}}
  if(region.triangle(vertices[indices[i]],vertices[indices[i+1]],vertices[indices[i+2]],mode))out.insert(out.end(),indices.begin()+i,indices.begin()+i+3);
 }
 return true;
}
}
