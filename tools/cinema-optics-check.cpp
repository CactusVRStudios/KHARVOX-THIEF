// Production camera regression with R092 optics. No game or OpenXR access.
#include <windows.h>
#include <cstdint>
#include <cstring>
static uint32_t filmExtent[]{2432,1368,2432,1368};
static BOOL WINAPI fixtureRead(HANDLE,LPCVOID address,LPVOID result,SIZE_T bytes,SIZE_T* done){
 if(uintptr_t(address)!=uintptr_t(GetModuleHandleW(nullptr))+0x6532f10||bytes!=sizeof(filmExtent))return FALSE;
 memcpy(result,filmExtent,bytes);if(done)*done=bytes;return TRUE;
}
#define ReadProcessMemory fixtureRead
#include "../src/native_eye_camera.cpp"
#undef ReadProcessMemory
#include <cstdio>
#include <stdexcept>
void logf(const char*,...){}
bool nativeSceneRenderExtent(uint32_t& w,uint32_t& h){w=filmExtent[0];h=filmExtent[1];return true;}
bool nativePerEyeTaaEnabled(){return false;}
namespace thief {
bool firstPersonActive(){return false;}
bool directEyeReconstructionReady(){return true;}
StereoRig stereoRig(){return {};}
}
namespace {
unsigned checks;
void need(bool b,const char* why){++checks;if(!b)throw std::runtime_error(why);}
thief::NativeCameraBlock camera(float tx){
 using namespace circlevr;using namespace thief;
 NativeCameraBlock c;auto world=makeRigidTransform({0,0,0,1},{4,2,8});auto view=*inverse(world);
 Mat4 p{};p.m[0]=-1/tx;p.m[5]=cinemaCanvasAspect/tx;p.m[10]=1000.f/999.9f;p.m[11]=1;p.m[14]=-.1f*p.m[10];
 auto inf=p;inf.m[10]=1;inf.m[14]=-.1f;
 for(size_t o:{size_t(0),size_t(0x180),size_t(0x350)})put(c,o,world);
 put(c,0x40,view);put(c,0x200,view);put(c,0x80,p);put(c,0x250,p);
 put(c,0x140,inf);put(c,0x2d0,inf);put(c,0xc0,p*view);put(c,0x290,p*view);
 put(c,0x100,inf*view);put(c,0x1c0,p*view);put(c,0x310,p*view);
 return c;
}
thief::StereoRig rig(bool cinema){
 thief::StereoRig r;r.valid=true;r.cinema=cinema;r.epoch=1;r.head.orientation.w=1;
 r.views[0].pose.orientation.w=r.views[1].pose.orientation.w=1;
 r.views[0].pose.position.x=-.03188f;r.views[1].pose.position.x=.03188f;
 r.views[0].fov={-.942f,.698f,.768f,-.960f};r.views[1].fov={-.698f,.942f,.768f,-.960f};return r;
}
}
int main(int argc,char** argv){try{
 const bool cinemaSession=argc>1&&!strcmp(argv[1],"--cinema");
 SetEnvironmentVariableA("THIEF_GAME_MODE",cinemaSession?"cinema_game":"full_vr");
 SetEnvironmentVariableA("THIEF_DIRECT_EYE_RENDERING","1");SetEnvironmentVariableA("THIEF_ANAMORPHIC_EYES","0");
 using namespace thief;const float tx=.75f;
 auto original=camera(tx),worldCamera=original;auto worldRig=rig(false);
 const bool widened=widenNativeVisibilityCamera(worldCamera,worldRig);
 if(cinemaSession){need(!widened&&worldCamera.bytes==original.bytes,"cinema session rejects even stale immersive rig without writes");}
 else{
  need(widened,"immersive visibility expansion retained");XrFovf f{};need(nativeEyeFov(worldCamera.bytes,f),"expanded FOV valid");
  const float degrees=(f.angleRight-f.angleLeft)*57.2957795f;
  need(degrees>140&&degrees<142,"recorded 73.73 to 140.76 degree bug reproduced in headset culling path");
 }
 // Preserve zoom/cutscene lenses without an arbitrary FOV clamp.
 for(float lens:{.36f,.50f,.75f,1.1f})for(float width:{3.2f,7.f}){
  original=camera(lens);auto prepared=original;auto film=rig(true);film.cinemaScreenWidth=width;
  need(!widenNativeVisibilityCamera(prepared,film)&&prepared.bytes==original.bytes,"film rejects headset culling before camera mutation");
  need(configureNativeCinemaRig(prepared,film),"production film optics configured");
  need(prepared.bytes==original.bytes,"authored center camera untouched");
  std::array<NativeCameraBlock,2> eyes;
  need(buildNativeEyeCameras(prepared,film,film.head,1,eyes),"production private eyes built");
  for(unsigned i=0;i<2;++i){const auto f=film.views[i].fov;const float l=std::tan(f.angleLeft),r=std::tan(f.angleRight);
   need(std::abs((r-l)-2*lens)<1e-5f,"authored horizontal FOV preserved independent of headset");
   const float eye=i?.03188f:-.03188f;
   need(std::abs((r+l)*.5f+eye/(width/(2*lens)))<1e-5f,"convergence uses actual quad width, room and void");
   auto p=matrix(eyes[i],0x350);need(std::abs(p.m[13]-2)<1e-6f&&std::abs(p.m[14]-8)<1e-6f,"camera never retreats from character");
   need(std::abs(p.m[12]-(4-eye))<1e-6f,"only fixed horizontal IPD displacement");
   XrFovf raster{};need(nativeEyeFov(eyes[i].bytes,raster),"rendered FOV metadata valid");
   need(raster.angleLeft<=f.angleLeft+1e-6f&&raster.angleRight>=f.angleRight-1e-6f,"centered reserve encloses exact film rays");
  }
 }
 const float buggyTan=std::tan(140.765f/114.591559f);
 need(buggyTan/tx>3.7f&&buggyTan/tx<3.8f,"recorded apparent-distance regression quantified");
 std::printf("PASS %u production cinema optics checks (%s): native lenses, stale-rig guard, room/void convergence, fixed camera position, immersive culling\n",checks,cinemaSession?"Cinema Game":"Full VR");return 0;
}catch(const std::exception& e){std::printf("FAIL %s\n",e.what());return 1;}}
