#include "native_eye_camera.hpp"
#include "native_resolution.hpp"
#include "native_color_capture.hpp"
#include "first_person.hpp"
#include "alpha_settings.hpp"
#include "eye_projection_policy.hpp"
#include <atomic>
#include "common/mat4.hpp"
#include "cinema/cinema_projection.hpp"
#include "cinema_canvas.hpp"
#include <algorithm>
#include <mutex>
namespace thief {
namespace {
using circlevr::Mat4;
Mat4 matrix(const NativeCameraBlock& c,size_t offset){Mat4 m;memcpy(m.m.data(),c.bytes.data()+offset,64);return m;}
void put(NativeCameraBlock& c,size_t offset,const Mat4& m){memcpy(c.bytes.data()+offset,m.m.data(),64);}
void putFloat(NativeCameraBlock& c,size_t offset,float f){memcpy(c.bytes.data()+offset,&f,4);}
bool close(const Mat4& a,const Mat4& b,float tolerance){for(size_t i=0;i<16;++i)if(!std::isfinite(a.m[i])||!std::isfinite(b.m[i])||std::abs(a.m[i]-b.m[i])>tolerance)return false;return true;}
circlevr::Quat quat(const XrQuaternionf& q){return {q.x,q.y,q.z,q.w};}
circlevr::Vec3 vec(const XrVector3f& v){return {v.x,v.y,v.z};}
void fitNativeRasterAspect(float& horizontalTan,float& verticalTan,const Mat4& sourceProjection){
 static const bool enabled=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_ANAMORPHIC_EYES",flag,2);return flag[0]!=L'1';}();
 if(!enabled)return;
 uint32_t width{},height{};
 float aspect=nativeSceneRenderExtent(width,height)?float(width)/height:std::abs(sourceProjection.m[5]/sourceProjection.m[0]);
 if(!std::isfinite(aspect)||aspect<.2f||aspect>5)return;
 // Preserve all requested rays, expanding only. Engine effects which derive
 // screen metrics from a single zoom value expect isotropic raster pixels.
 // XR receives this expanded, actual FOV and samples the headset-visible area.
 horizontalTan=std::max(horizontalTan,verticalTan*aspect);
 verticalTan=std::max(verticalTan,horizontalTan/aspect);
}
Mat4 frustum(const Mat4& depth,const XrFovf& f,float jitterX,float jitterY){
 Mat4 p=depth;
 float l=std::tan(f.angleLeft),r=std::tan(f.angleRight),d=std::tan(f.angleDown),u=std::tan(f.angleUp);
 // Native camera looks along +Z and uses -X for image-right. Keep the
 // game's finite/infinite depth rows instead of importing Vulkan depth math.
 p.m[0]=-2/(r-l);p.m[5]=2/(u-d);p.m[8]=-(r+l)/(r-l)+jitterX;p.m[9]=-(u+d)/(u-d)+jitterY;
 return p;
}
void firstPersonNearPlane(NativeCameraBlock& c){
 if(!alphaEnabled()||!alphaSettings().firstPerson||!firstPersonActive())return;
 float oldNear{},nearAux{},farDistance{};int64_t projectionFlags{};
 memcpy(&oldNear,c.bytes.data()+0x39c,4);memcpy(&nearAux,c.bytes.data()+0x3a0,4);
 memcpy(&farDistance,c.bytes.data()+0x3a4,4);memcpy(&projectionFlags,c.bytes.data()+0x3b0,8);
 const float nearDistance=alphaSettings().nearMetres*alphaSettings().scale;
 // Camera::Update tests the SIGN of flags+3b0 (jl at15a6303), not a
 // non-null pointer. Ordinary gameplay carries0x100c. A negative value
 // preserves a special projection; leave that path alone.
 if(projectionFlags<0||!std::isfinite(oldNear)||oldNear<=nearDistance||!std::isfinite(farDistance)||farDistance<10)return;
 auto p=matrix(c,0x80),inf=matrix(c,0x140),u=matrix(c,0x250),iu=matrix(c,0x2d0);
 // Confirm +Z, [0,1] standard depth, including both unjittered and infinite
 // variants. Reject an unfamiliar projection whole, without partial writes.
 auto matches=[&](const Mat4& m,bool infinite){
  float a=infinite?1.f:farDistance/(farDistance-oldNear);
  return close(m,m,0)&&std::abs(m.m[2])<.0001f&&std::abs(m.m[6])<.0001f&&
   std::abs(m.m[3])<.0001f&&std::abs(m.m[7])<.0001f&&std::abs(m.m[11]-1)<.0001f&&std::abs(m.m[15])<.0001f&&
   std::abs(m.m[10]-a)<.00001f&&std::abs(m.m[14]+oldNear*a)<.00001f;
 };
 if(!matches(p,false)||!matches(u,false)||!matches(inf,true)||!matches(iu,true))return;
 auto change=[&](Mat4& m,bool infinite){m.m[10]=infinite?1.f:farDistance/(farDistance-nearDistance);m.m[14]=-nearDistance*m.m[10];};
 change(p,false);change(u,false);change(inf,true);change(iu,true);
 auto view=matrix(c,0x40),relative=matrix(c,0x200);
 put(c,0x80,p);put(c,0xc0,p*view);put(c,0x100,inf*view);put(c,0x140,inf);
 put(c,0x1c0,p*relative);put(c,0x250,u);put(c,0x290,u*view);put(c,0x2d0,iu);put(c,0x310,u*relative);
 putFloat(c,0x39c,nearDistance);
 if(std::abs(nearAux-oldNear)<.00001f)putFloat(c,0x3a0,nearDistance);
 static std::atomic<unsigned> reports{};if(reports.fetch_add(1)<2)
  logf("ALPHA near plane native=%.6f->%.6f physicalMetres=%.3f far=%.1f; finite/infinite/jittered/unjittered depth and scalar fields coherent",oldNear,nearDistance,nearDistance/alphaSettings().scale,farDistance);
}
void auditNativeCamera(const NativeCameraBlock& eye,bool temporal){
 // Once on real gameplay camera data: verify our matrix convention against
 // the engine's own scalar-to-matrix builder. Scratch only; no frame replay.
 static bool done{};if(done)return;done=true;
 auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 const std::array<unsigned char,15> expected{0x4c,0x8b,0xdc,0x55,0x53,0x49,0x8d,0xab,0x58,0xfe,0xff,0xff,0x48,0x81,0xec};
 std::array<unsigned char,15> actual{};
 if(!readMemory(base+thief::gameRva(0x15a5b10,0x1691400),actual.data(),actual.size())||actual!=expected){logf("native eye matrix audit refused: Camera::Update signature");return;}
 NativeCameraBlock rebuilt=eye;float origin[4];memcpy(origin,eye.bytes.data()+0x240,16);
 rebuilt.bytes[0x3e3]=0;
 // Our raster camera is unjittered. Preserve scale (3c0/3c4), clear only
 // projection offsets/current+previous subpixel jitter in this scratch copy.
 if(!temporal)memset(rebuilt.bytes.data()+0x3c8,0,0x18);
 reinterpret_cast<void(*)(void*,const float*)>(base+thief::gameRva(0x15a5b10,0x1691400))(rebuilt.bytes.data(),origin);
 for(size_t offset:{size_t(0),size_t(0x40),size_t(0x80),size_t(0xc0),size_t(0x100),size_t(0x180),size_t(0x1c0),size_t(0x200),size_t(0x250)}){
  auto a=matrix(eye,offset),b=matrix(rebuilt,offset);float delta{};bool finite=true;
  for(unsigned i=0;i<16;++i){finite=finite&&std::isfinite(b.m[i]);delta=std::max(delta,std::abs(a.m[i]-b.m[i]));}
  logf("native eye matrix audit offset=%zx maxDelta=%.9g finite=%d",offset,delta,finite);
 }
}
}
bool removeNativeCameraJitter(NativeCameraBlock& c){
 const auto p=matrix(c,0x250),inf=matrix(c,0x2d0),view=matrix(c,0x40),relative=matrix(c,0x200);
 if(!close(p,p,0)||!close(inf,inf,0)||!close(view,view,0)||!close(relative,relative,0)||
    p.m[0]>=0||p.m[5]<=0||std::abs(p.m[11]-1)>.0001f||std::abs(p.m[15])>.0001f)return false;
 put(c,0x80,p);put(c,0xc0,p*view);put(c,0x100,inf*view);put(c,0x140,inf);put(c,0x1c0,p*relative);
 memset(c.bytes.data()+0x3c8,0,0x18);c.bytes[0x3e3]=1;
 return true;
}
bool rebaseNativeCameraOrigin(NativeCameraBlock& c,const float* origin){
 auto relative=matrix(c,0x350);
 for(unsigned i=0;i<3;++i){if(!std::isfinite(origin[i]))return false;relative.m[12+i]-=origin[i];}
 const auto view=circlevr::inverse(relative);if(!view)return false;
 const auto p=matrix(c,0x80),u=matrix(c,0x250);
 if(!close(p,p,0)||!close(u,u,0)||!close(*view,*view,0))return false;
 put(c,0x180,relative);put(c,0x200,*view);put(c,0x1c0,p**view);put(c,0x310,u**view);
 const float xyz[4]{origin[0],origin[1],origin[2],0};memcpy(c.bytes.data()+0x240,xyz,16);
 return true;
}
bool buildNativeInteractionCamera(NativeCameraBlock& c,const circlevr::Pose& pose){
 const auto oldWorld=matrix(c,0x350),oldView=matrix(c,0x40);
 auto p=matrix(c,0x250),inf=matrix(c,0x2d0);
 if(!close(oldView*oldWorld,Mat4::identity(),.003f)||!close(p,p,0)||
    p.m[0]>=0||p.m[5]<=0||std::abs(p.m[11]-1)>.0001f)return false;
 const auto world=circlevr::makeRigidTransform(pose.orientation,pose.position);
 const auto view=circlevr::inverse(world);if(!view)return false;
 float origin[4];memcpy(origin,c.bytes.data()+0x240,16);
 auto relative=world;
 for(unsigned a=0;a<3;++a){if(!std::isfinite(origin[a]))return false;relative.m[12+a]-=origin[a];}
 const auto rv=circlevr::inverse(relative);if(!rv)return false;
 const auto rig=stereoRig();
 if(!alphaFlatTestEnabled()&&rig.valid&&GetTickCount64()-rig.locatedAt<150){
  float h{},v{};
  for(const auto& eye:rig.views){const auto& f=eye.fov;
   h=std::max({h,std::abs(std::tan(f.angleLeft)),std::abs(std::tan(f.angleRight))});
   v=std::max({v,std::abs(std::tan(f.angleUp)),std::abs(std::tan(f.angleDown))});}
  fitNativeRasterAspect(h,v,p);
  if(!std::isfinite(h)||!std::isfinite(v)||h<=0||v<=0||h>5||v>5)return false;
  const XrFovf f{-std::atan(h),std::atan(h),std::atan(v),-std::atan(v)};
  p=frustum(p,f,0,0);inf=frustum(inf,f,0,0);
 }
 // This private block is consumed synchronously by the CPU HUD projector.
 // Preserve viewport, margins and floating origin. No GPU history or culling.
 put(c,0,world);put(c,0x350,world);put(c,0x40,*view);put(c,0x180,relative);put(c,0x200,*rv);
 put(c,0x80,p);put(c,0xc0,p**view);put(c,0x100,inf**view);put(c,0x140,inf);
 put(c,0x250,p);put(c,0x290,p**view);put(c,0x2d0,inf);put(c,0x1c0,p**rv);put(c,0x310,p**rv);
 return true;
}
bool widenNativeVisibilityCamera(NativeCameraBlock& c,const StereoRig& rig){
 // Film uses the native lens. This prepared block later becomes the source
 // for configureNativeCinemaRig, so headset culling FOV must never enter it.
 // Check session policy too: a transition can still carry a stale world rig.
 if(!rig.valid||rig.cinema||cinemaGame())return false;
 firstPersonNearPlane(c); // prepared private camera, before visibility/lighting
 auto view=matrix(c,0x40),relativeView=matrix(c,0x200),p=matrix(c,0x80),u=matrix(c,0x250);
 if(!close(view*matrix(c,0x350),Mat4::identity(),.003f)||p.m[0]>=0||p.m[5]<=0||std::abs(p.m[11]-1)>.0001f)return false;
 float horizontal=1/std::abs(p.m[0]),vertical=1/p.m[5];
 const float sourceH=horizontal,sourceV=vertical;
 float eyeH{},eyeV{};
 for(auto& eye:rig.views){auto& f=eye.fov;
  // Conservative symmetric union, including IPD/near-field and pose latency
  // margins. This feeds native visibility/cascade preparation, not XR projection.
  horizontal=std::max(horizontal,std::max(std::abs(std::tan(f.angleLeft)),std::abs(std::tan(f.angleRight)))+.35f);
  vertical=std::max(vertical,std::max(std::abs(std::tan(f.angleUp)),std::abs(std::tan(f.angleDown)))+.15f);
  eyeH=std::max({eyeH,std::abs(std::tan(f.angleLeft)),std::abs(std::tan(f.angleRight))});
  eyeV=std::max({eyeV,std::abs(std::tan(f.angleUp)),std::abs(std::tan(f.angleDown))});
 }
 fitNativeRasterAspect(horizontal,vertical,p);
 if(!std::isfinite(horizontal)||!std::isfinite(vertical)||horizontal>5||vertical>5)return false;
 static float lastH{},lastV{};
 if(std::abs(lastH-horizontal)>.01f||std::abs(lastV-vertical)>.01f){
  fitNativeRasterAspect(eyeH,eyeV,p);
  constexpr float degrees=114.591559f;
  logf("stereo culling audit sourceFov=%.2fx%.2f unionFov=%.2fx%.2f eyeRasterFov=%.2fx%.2f tangentAreaRatio=%.3f; native culling remains active, margins=.35/.15",degrees*std::atan(sourceH),degrees*std::atan(sourceV),degrees*std::atan(horizontal),degrees*std::atan(vertical),degrees*std::atan(eyeH),degrees*std::atan(eyeV),horizontal*vertical/(eyeH*eyeV));lastH=horizontal;lastV=vertical;
 }
 XrFovf unionFov{-std::atan(horizontal),std::atan(horizontal),std::atan(vertical),-std::atan(vertical)};
 auto inf=matrix(c,0x140),iu=matrix(c,0x2d0);
 auto p0=frustum(p,unionFov,p.m[8]-u.m[8],p.m[9]-u.m[9]);
 auto p1=frustum(inf,unionFov,inf.m[8]-iu.m[8],inf.m[9]-iu.m[9]);
 auto p2=frustum(u,unionFov,0,0),p3=frustum(iu,unionFov,0,0);
 put(c,0x80,p0);put(c,0xc0,p0*view);put(c,0x100,p1*view);put(c,0x140,p1);
 put(c,0x1c0,p0*relativeView);put(c,0x250,p2);put(c,0x290,p2*view);put(c,0x2d0,p3);put(c,0x310,p2*relativeView);
 putFloat(c,0x390,vertical/horizontal);putFloat(c,0x394,1/horizontal);putFloat(c,0x398,1/horizontal);
 return true;
}
bool configureNativeCinemaRig(const NativeCameraBlock& source,StereoRig& rig){
 if(!rig.cinema)return true;
 const auto p=matrix(source,0x250);
 if(!close(p,p,0)||p.m[0]>=-.001f||p.m[5]<=.001f||std::abs(p.m[11]-1)>.0001f)return false;
 // The engine publishes the authored film rectangle separately from the
 // portrait scene allocation. It normally crops this band in postpost.
 uint32_t extent[4]{};const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 if(!readMemory(base+thief::gameRva(0x6532f10,0x66e7050),extent,sizeof(extent))||!extent[2]||!extent[3]||
    extent[2]>extent[0]||extent[3]>extent[1])return false;
 // The physical screen and its UI have the same authored aspect. Integer
 // pixel rounding of the native band must not resize the screen at transitions.
 const float aspect=cinemaCanvasAspect;
 std::array<std::array<float,3>,2> positions{};
 for(unsigned i=0;i<2;++i){const auto& v=rig.views[i].pose.position;positions[i]={v.x,v.y,v.z};}
 const auto offsets=circle::motor::cinemaEyeOffsets(positions,false);if(!offsets)return false;
 const float tx=1/std::abs(p.m[0]),ty=tx/aspect;
 for(unsigned i=0;i<2;++i){
  const auto f=circle::motor::cinemaFrustum(tx,ty,rig.cinemaScreenWidth,(*offsets)[i],0);
  if(!f)return false;rig.views[i].fov={(*f)[0],(*f)[1],(*f)[2],(*f)[3]};
 }
 rig.cinemaAspect=aspect;
 static uint64_t reportedEpoch{};
 if(reportedEpoch!=rig.epoch){reportedEpoch=rig.epoch;logf("stereo cinema optics epoch=%llu controller=%p film=%ux%u aspect=%.5f authoredHorizontalFov=%.3f IPD=%.5f screenWidth=%.3f convergence=%.3f; native film lens, no headset culling FOV",rig.epoch,(void*)rig.cinemaController,extent[2],extent[3],aspect,2*std::atan(tx)*57.2957795f,(*offsets)[1]-(*offsets)[0],rig.cinemaScreenWidth,rig.cinemaScreenWidth/(2*tx));}
 return true;
}
bool buildNativeEyeCameras(const NativeCameraBlock& prepared,const StereoRig& rig,const XrPosef& reference,float scale,std::array<NativeCameraBlock,2>& out,bool dlssJitter){
 if(!rig.valid||!std::isfinite(scale)||scale<=0||scale>100)return false;
 if(!directEyeReconstructionReady())return false;
 NativeCameraBlock source=prepared;if(!rig.cinema)firstPersonNearPlane(source);
 auto world=matrix(source,0x350),view=matrix(source,0x40),projection=matrix(source,0x80),unjittered=matrix(source,0x250),infinite=matrix(source,0x140),infiniteUnjittered=matrix(source,0x2d0);
 if(!close(view*world,Mat4::identity(),.003f)||!close(projection*view,matrix(source,0xc0),.003f)||std::abs(projection.m[11]-1)>.0001f||std::abs(projection.m[15])>.0001f||projection.m[0]>=0||projection.m[5]<=0)return false;
 float origin[4];memcpy(origin,source.bytes.data()+0x240,16);
 for(float value:origin)if(!std::isfinite(value))return false;
 auto ref=circlevr::conjugate(quat(reference.orientation));
 // Direct gameplay uses the actual asymmetric runtime FOV. The SSR adapter
 // supplies its missing reconstruction offsets. Cinema keeps its authored
 // centered film raster/convergence crop; old packages keep their old policy.
 const bool centered=!directEyeRenderingRequested();
 float horizontal{},vertical{};
 for(const auto& v:rig.views){
  const auto& f=v.fov;
  float angles[]{f.angleLeft,f.angleRight,f.angleUp,f.angleDown};
  for(float a:angles)if(!std::isfinite(a)||std::abs(a)>=1.56f)return false;
  horizontal=std::max({horizontal,-f.angleLeft,f.angleRight});
  vertical=std::max({vertical,-f.angleDown,f.angleUp});
 }
 if(centered||rig.cinema){float h=std::tan(horizontal),v=std::tan(vertical);fitNativeRasterAspect(h,v,projection);horizontal=std::atan(h);vertical=std::atan(v);}
 std::array<std::array<float,3>,2> positions{};
 for(unsigned i=0;i<2;++i){const auto& p=rig.views[i].pose.position;positions[i]={p.x,p.y,p.z};}
 const auto cinemaOffsets=circle::motor::cinemaEyeOffsets(positions,false);
 if(rig.cinema&&!cinemaOffsets)return false;
 for(unsigned eye=0;eye<2;++eye){
  const auto& xr=rig.views[eye];const auto f=(centered||rig.cinema)?XrFovf{-horizontal,horizontal,vertical,-vertical}:xr.fov;
  float angles[]{f.angleLeft,f.angleRight,f.angleDown,f.angleUp};for(float a:angles)if(!std::isfinite(a)||std::abs(a)>=1.56f)return false;
  if(f.angleLeft>=0||f.angleRight<=0||f.angleDown>=0||f.angleUp<=0)return false;
  auto q=circlevr::normalize(ref*quat(xr.pose.orientation));auto p=circlevr::rotate(ref,vec(xr.pose.position)-vec(reference.position));
  if(rig.cinema){q={0,0,0,1};p={(*cinemaOffsets)[eye],0,0};}
  if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z))return false;
  auto eyeWorld=world*circlevr::makeRigidTransform({-q.x,q.y,-q.z,q.w},{-p.x*scale,p.y*scale,-p.z*scale});
  auto eyeView=circlevr::inverse(eyeWorld);if(!eyeView)return false;
  auto relativeWorld=eyeWorld;for(unsigned axis=0;axis<3;++axis)relativeWorld.m[12+axis]-=origin[axis];auto relativeView=circlevr::inverse(relativeWorld);if(!relativeView)return false;
  // Both eyes consume ONE prepared native jitter phase, matching Circle's
  // same-tick sampling rule. Its scalar shader offsets and matrices stay paired.
  bool taa=nativePerEyeTaaEnabled()||dlssJitter;
  float jx=taa?projection.m[8]-unjittered.m[8]:0,jy=taa?projection.m[9]-unjittered.m[9]:0;
  auto p0=frustum(unjittered,f,jx,jy);
  auto p1=frustum(infiniteUnjittered,f,jx,jy);
  auto p2=frustum(unjittered,f,0,0),p3=frustum(infiniteUnjittered,f,0,0);
  auto& camera=out[eye];camera=source;
  // Clear scalar offsets too: native shaders consume TiledScreenAdjustment
  // and ProjectionJitterOffsets even when the matrices are unjittered.
  if(!taa)memset(camera.bytes.data()+0x3c8,0,0x18);
  put(camera,0,eyeWorld);put(camera,0x40,*eyeView);put(camera,0x80,p0);put(camera,0xc0,p0**eyeView);put(camera,0x100,p1**eyeView);put(camera,0x140,p1);
  put(camera,0x180,relativeWorld);put(camera,0x1c0,p0**relativeView);put(camera,0x200,*relativeView);
  put(camera,0x250,p2);put(camera,0x290,p2**eyeView);put(camera,0x2d0,p3);put(camera,0x310,p2**relativeView);put(camera,0x350,eyeWorld);
  // MeshInstance::Update (178f015..178f08c) subtracts camera+380 from
  // ObjectToAltWorldMatrix. Its physical VS then uses AltWorldToScreen.
  // Keeping the center origin here applies the eye displacement TWICE to
  // native meshes, while prepared particles receive it once. Use the actual
  // eye for native geometry; ParticleEyeViews separately rebases its copies
  // to the origin used by the once-per-simulation particle preparation.
  if(!rebaseNativeCameraOrigin(camera,eyeWorld.m.data()+12))return false;
  putFloat(camera,0x390,std::abs(p0.m[0])/p0.m[5]);putFloat(camera,0x394,std::abs(p0.m[0]));putFloat(camera,0x398,std::abs(p0.m[0]));
  static bool extentReported{};
  if(!extentReported&&eye==0&&!rig.cinema){uint32_t w{},h{};if(nativeSceneRenderExtent(w,h)){extentReported=true;logf("eye raster aspect scene=%ux%u textureAspect=%.6f projectionAspect=%.6f pixelScaleRatio=%.6f directRuntimeFov=%d; actual raster FOV submitted to XR",w,h,float(w)/h,std::abs(p0.m[5]/p0.m[0]),std::abs(p0.m[0])*w/(p0.m[5]*h),!centered);}}
  // Protect the actual bound matrices too, not only BuildConstants' scratch
  // copy. Camera::Update otherwise reconstructs projection from scalar fields.
  camera.bytes[0x3e3]=1;
 }
 auditNativeCamera(out[0],nativePerEyeTaaEnabled()||dlssJitter);
 static float reportedScale{};
 if(reportedScale!=scale){
  auto left=matrix(out[0],0x350),right=matrix(out[1],0x350);float distance{};
  for(unsigned axis=12;axis<15;++axis)distance+=(left.m[axis]-right.m[axis])*(left.m[axis]-right.m[axis]);
  float nativeDistance=std::sqrt(distance);
  logf("ALPHA world scale audit unitsPerMetre=%.5f nativeEyeDistance=%.6f reconstructedMetres=%.6f cameraBasisLengths=(%.5f %.5f %.5f)",scale,nativeDistance,nativeDistance/scale,
   std::sqrt(world.m[0]*world.m[0]+world.m[1]*world.m[1]+world.m[2]*world.m[2]),
   std::sqrt(world.m[4]*world.m[4]+world.m[5]*world.m[5]+world.m[6]*world.m[6]),
   std::sqrt(world.m[8]*world.m[8]+world.m[9]*world.m[9]+world.m[10]*world.m[10]));reportedScale=scale;
 }
 return out[0].bytes!=out[1].bytes;
}
bool nativeEyeFov(const std::array<unsigned char,0x400>& camera,XrFovf& out){
 // The resolved image is unjittered; subpixel raster offsets must never become
 // OpenXR projection metadata (otherwise the compositor itself shakes it).
 float p[16];memcpy(p,camera.data()+0x250,sizeof(p));
 for(float v:p)if(!std::isfinite(v))return false;
 if(p[0]>=-.001f||p[5]<=.001f||std::abs(p[11]-1)>.0001f||std::abs(p[15])>.0001f)return false;
 XrFovf f{std::atan((-1-p[8])/-p[0]),std::atan((1-p[8])/-p[0]),std::atan((1-p[9])/p[5]),std::atan((-1-p[9])/p[5])};
 if(f.angleLeft>=0||f.angleRight<=0||f.angleDown>=0||f.angleUp<=0||f.angleLeft<=-1.56f||f.angleRight>=1.56f||f.angleDown<=-1.56f||f.angleUp>=1.56f)return false;
 out=f;return true;
}
void observeNativeEyeCameras(uintptr_t params){
 // A bounded check on REAL prepared camera data, not a synthetic renderer.
 static std::mutex mutex;static unsigned observations{};
 std::unique_lock lock(mutex,std::try_to_lock);if(!lock||observations>=3)return;
 auto rig=stereoRig();if(!rig.valid)return;
 uintptr_t camera{};uint64_t frame{};NativeCameraBlock source;std::array<NativeCameraBlock,2> eyes;
 if(!readField(params,frame)||!readField(params+thief::gameRva(0x108b0,0x10910),camera)||!readMemory(camera,source.bytes.data(),source.bytes.size()))return;
 bool valid=buildNativeEyeCameras(source,rig,rig.head,1,eyes);++observations;
 float distance{};if(valid){auto a=matrix(eyes[0],0x350),b=matrix(eyes[1],0x350);for(unsigned i=12;i<15;++i)distance+=(a.m[i]-b.m[i])*(a.m[i]-b.m[i]);distance=std::sqrt(distance);}
 logf("native eye camera build frame=%llu valid=%d distinctViewDistance=%.5f sameRig=%llu; private copies ONLY, not applied/rendered",frame,valid,distance,rig.serial);
}
}
