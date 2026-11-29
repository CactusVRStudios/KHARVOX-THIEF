#pragma once
#include "common/pose.hpp"
#include <cstdint>
namespace thief {
struct ScopeProfile {
 uint32_t type;circlevr::Vec3 ocular;float radius;
 circlevr::Vec3 occluderMin,occluderMax;
};
// Measured from the resident native meshes. Keep optics independent of the
// bolt-action/reload policy: the second scoped rifle remains self-loading.
inline constexpr ScopeProfile scopeProfiles[]{
 {0x33e29a1b,{.00008f,.14630f,.0915f},.015f,{-.075f,-.262f,-.410f},{.065f,.060f,.800f}},
 // Preserve the established lateral/upper rejection margin for filtered
 // weapon edges; the shorter receiver/barrel use their own depth extent.
 {0x3019cbee,{0,.13531555f,.1102f},.0133f,{-.075f,-.240f,-.400f},{.065f,.060f,.550f}},
 // FAL burst rifle, initial alignment based on the short rifle optic.
 {0xc14cb0b7,{0,.1353f,.1102f},.0133f,{-.075f,-.25f,-.42f},{.065f,.060f,.70f}},
 // M14 Custom, rear ocular ring in the native mesh.
 {0xbe281563,{.0008f,.16395f,.0322f},.015f,{-.075f,-.25f,-.36f},{.065f,.060f,.81f}},
 // Copperhead, inside the rear ring of the captured rifle mesh.
 {0x0d11dbba,{0,.1455f,.0474f},.0145f,{-.075f,-.26f,-.35f},{.065f,.060f,.61f}}
};
// Rear ring of fal-burst-rifle-dlc, in the uploaded mesh's local space.
inline constexpr ScopeProfile legacyFalOptic{0xc14cb0b7,{0,.1150f,.0197f},.0113f,
 {-.075f,-.225f,-.35f},{.065f,.060f,.69f}};
// F90 rear glass at z=.24146, just in front of the native lens surface.
inline constexpr ScopeProfile legacyF90Optic{0xc3181ebd,{0,.1838f,.2410f},.0119f,
 {-.048f,-.246f,-.322f},{.048f,.032f,.443f}};
// Rear ring measured at z=.0312, inner diameter .033 m.
inline constexpr ScopeProfile legacyRpaOptic{0x10ea501e,{0,.1593f,.0308f},.0160f,
 {-.067f,-.252f,-.35f},{.061f,.060f,1.05f}};
// Two coaxial rings at z=-.0069 and -.0063, from the scoped Automag mesh.
inline constexpr ScopeProfile legacyAutomagOptic{0x7f6d670f,{0,.11095f,-.0072f},.0098f,
 {-.050f,-.235f,-.09f},{.050f,.036f,.29f}};
inline const ScopeProfile* scopeProfile(uint32_t type,bool legacy=false){
 if(legacy&&type==legacyAutomagOptic.type)return &legacyAutomagOptic;
 if(legacy&&type==0x9f563b0a)type=0x3019cbee; // Same installed scoped Ruger model.
 if(legacy&&type==legacyRpaOptic.type)return &legacyRpaOptic;
 if(legacy&&type==legacyF90Optic.type)return &legacyF90Optic;
 if(legacy&&type==legacyFalOptic.type)return &legacyFalOptic;
 for(const auto& profile:scopeProfiles)if(profile.type==type)return &profile;
 return nullptr;
}
struct ManualReloadVisual {
 circlevr::Pose pose;uint64_t serial{},tick{};bool valid{};
 circlevr::Pose scopePose;uint64_t scopeTick{};bool scopeValid{};
 uint32_t scopeType{};bool legacyScope{};
};
inline circlevr::Quat reloadBasis(circlevr::Vec3 x,circlevr::Vec3 y,circlevr::Vec3 z){
 const float m[3][3]{{x.x,y.x,z.x},{x.y,y.y,z.y},{x.z,y.z,z.z}};
 circlevr::Quat q;float* out[3]{&q.x,&q.y,&q.z};const float trace=m[0][0]+m[1][1]+m[2][2];
 if(trace>0){const float s=std::sqrt(trace+1.f)*2;q.w=.25f*s;q.x=(m[2][1]-m[1][2])/s;q.y=(m[0][2]-m[2][0])/s;q.z=(m[1][0]-m[0][1])/s;}
 else {unsigned i=0;if(m[1][1]>m[i][i])i=1;if(m[2][2]>m[i][i])i=2;const unsigned j=(i+1)%3,k=(i+2)%3;
  const float s=std::sqrt(1.f+m[i][i]-m[j][j]-m[k][k])*2;
  *out[i]=.25f*s;*out[j]=(m[j][i]+m[i][j])/s;*out[k]=(m[k][i]+m[i][k])/s;q.w=(m[k][j]-m[j][k])/s;
 }
 return circlevr::normalize(q);
}
inline circlevr::Quat reloadMidpoint(circlevr::Quat a,circlevr::Quat b){
 const float sign=a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w<0?-1.f:1.f;
 return circlevr::normalize({a.x+sign*b.x,a.y+sign*b.y,a.z+sign*b.z,a.w+sign*b.w});
}
// ObjectToAltWorld as uploaded by the owned scoped mesh, with camera origin
// restored. Do not substitute the earlier IK or controller pose here.
inline bool attachmentPoseFromUpload(const circlevr::Mat4& model,const circlevr::Pose& local,circlevr::Pose& out){
 for(float f:model.m)if(!std::isfinite(f))return false;
 const circlevr::Vec3 x{model.m[0],model.m[1],model.m[2]},y{model.m[4],model.m[5],model.m[6]},z{model.m[8],model.m[9],model.m[10]};
 for(auto axis:{x,y,z})if(circlevr::length(axis)<.5f||circlevr::length(axis)>2)return false;
 const auto p=model*circlevr::Vec4{local.position.x,local.position.y,local.position.z,1};
 const auto basis=reloadBasis(circlevr::normalize(x),circlevr::normalize(y),circlevr::normalize(z));
 out={circlevr::normalize(basis*local.orientation),{p.x,p.y,p.z}};return true;
}
inline bool scopePoseFromUpload(const circlevr::Mat4& model,const ScopeProfile& profile,circlevr::Pose& out){
 return attachmentPoseFromUpload(model,{{0,0,0,1},profile.ocular},out);
}
}
