#include "stereo_bridge.hpp"
#include "stereo_seq/eye_pairing.hpp"
#include "cinema_trace.hpp"
#include <mutex>
#include <cmath>
namespace thief {
namespace {
std::mutex mutex;
StereoRig rig;
circlevr::stereo_seq::EyePairing pairing;
StereoEye pending;
std::shared_ptr<const StereoPair> latest;
uint64_t pairSerial{};
bool finiteView(const XrView& v){
 const auto& p=v.pose;const auto& q=p.orientation;const auto& f=v.fov;
 float values[]{p.position.x,p.position.y,p.position.z,q.x,q.y,q.z,q.w,f.angleLeft,f.angleRight,f.angleUp,f.angleDown};
 for(float x:values)if(!std::isfinite(x))return false;
 float norm=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
 return norm>.99f&&norm<1.01f&&f.angleLeft<0&&f.angleRight>0&&f.angleDown<0&&f.angleUp>0&&f.angleLeft>-1.56f&&f.angleRight<1.56f&&f.angleDown>-1.56f&&f.angleUp<1.56f;
}
void resetPair(){pairing.leftNotStored();pending={};latest.reset();}
}
void updateStereoRig(const XrView* views,const XrPosef& head,XrTime time,bool valid,float cinemaScreenWidth){
 const bool trackingUnavailable=!valid;
 auto scene=observeScene();
 const bool cinema=stereoCinemaScene(scene);
 const uintptr_t controller=cinema?scene.controller:0;
 valid=valid&&std::isfinite(cinemaScreenWidth)&&cinemaScreenWidth>0&&stereoScene(scene)&&views&&finiteView(views[0])&&finiteView(views[1]);
 if(valid){auto& a=views[0].pose.position;auto& b=views[1].pose.position;
  float d=(a.x-b.x)*(a.x-b.x)+(a.y-b.y)*(a.y-b.y)+(a.z-b.z)*(a.z-b.z);valid=d>.0004f&&d<.0225f;
 }
 std::lock_guard lock(mutex);
 rig.cinemaScreenWidth=cinemaScreenWidth;
 const bool retain=trackingUnavailable&&retainVrPresentation()&&rig.valid&&stereoScene(scene)&&
  stereoRoute(scene)==stereoRoute(rig);
 if(retain){rig.displayTime=time;rig.locatedAt=GetTickCount64();++rig.serial;return;}
 const bool changed=stereoRouteChanged(valid,rig.valid,stereoRoute(scene),stereoRoute(rig));
 if(changed||controller!=rig.cinemaController){
  CinemaEvent e;e.kind=CinemaEventKind::Rig;e.epoch=rig.epoch+unsigned(changed);e.object=controller;e.related=rig.cinemaController;
  e.flags=unsigned(valid)|(unsigned(cinema)<<1);e.reason=unsigned(valid!=rig.valid)|(unsigned(scene.manager!=rig.cameraOwner)<<1)|(unsigned(scene.generation!=rig.generation)<<2)|(unsigned(stereoPresentation(scene)!=rig.presentation)<<3);cinemaTrace(e);
 }
 if(changed){++rig.epoch;resetPair();logf("stereo route epoch=%llu valid=%d scene=%s cinema=%d controller=%p; complete same-state pairs only",rig.epoch,valid,sceneName(scene.kind),cinema,(void*)controller);}
 rig.presentation=stereoPresentation(scene);
 rig.cinema=cinema;rig.cinemaController=controller;
 rig.valid=valid;rig.cameraOwner=scene.manager;rig.generation=scene.generation;
 rig.head=head;rig.displayTime=time;rig.locatedAt=GetTickCount64();++rig.serial;
 if(valid){rig.views={views[0],views[1]};rig.views[0].next=nullptr;rig.views[1].next=nullptr;
  static bool reported=false;if(!reported){reported=true;const auto& a=views[0].pose.position;const auto& b=views[1].pose.position;logf("XR stereo rig located: eye distance=%.4fm fovL=(%.3f %.3f %.3f %.3f) fovR=(%.3f %.3f %.3f %.3f)",std::sqrt((a.x-b.x)*(a.x-b.x)+(a.y-b.y)*(a.y-b.y)+(a.z-b.z)*(a.z-b.z)),views[0].fov.angleLeft,views[0].fov.angleRight,views[0].fov.angleUp,views[0].fov.angleDown,views[1].fov.angleLeft,views[1].fov.angleRight,views[1].fov.angleUp,views[1].fov.angleDown);}
 }
}
StereoRig stereoRig(){std::lock_guard lock(mutex);return rig;}
bool publishStereoEye(StereoEye eye){
 using namespace circlevr::stereo_seq;
 std::lock_guard lock(mutex);
 auto reject=[&]{pairing.leftNotStored();pending={};return false;};
 if(eye.eye>1||!eye.color||!eye.fence||!eye.readyValue||!eye.renderFrame||(!eye.historyIdentity&&!eye.historyReset&&!eye.beforeTemporal)||!eye.nativeViewApplied||!eye.frozenStateVerified||!rig.valid||!eye.rig.valid||eye.rig.epoch!=rig.epoch||eye.rig.cameraOwner!=rig.cameraOwner||eye.rig.generation!=rig.generation)return reject();
 auto rasterView=eye.rig.views[eye.eye];rasterView.fov=eye.renderedFov;
 if(!finiteView(rasterView))return reject();
 const auto& requested=eye.rig.views[eye.eye].fov;const auto& rendered=eye.renderedFov;
 constexpr float epsilon=.0002f;
 if(rendered.angleLeft>requested.angleLeft+epsilon||rendered.angleRight<requested.angleRight-epsilon||rendered.angleDown>requested.angleDown+epsilon||rendered.angleUp<requested.angleUp-epsilon)return reject();
 // Only transfer ownership of completed copies. The native producer retains
 // unfinished GPU work and retries publication later, without waiting in XR.
 auto completed=eye.fence->GetCompletedValue();if(completed==UINT64_MAX||completed<eye.readyValue)return false;
 auto d=eye.color->GetDesc();if(d.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||d.DepthOrArraySize!=1||d.MipLevels!=1||d.SampleDesc.Count!=1||!d.Width||!d.Height)return reject();
 PresentMatch match;match.tagged=true;match.tag.eye=eye.eye?Eye::Right:Eye::Left;match.tag.tick=eye.renderFrame;match.tag.viewApplied=true;match.tag.pairInTick=true;
 auto step=pairing.onPresent(match);
 if(step.abandoned)pending={};
 if(step.action==PairAction::StartPair){pending=std::move(eye);return true;}
 if(step.action!=PairAction::CompletePair)return false;
 bool historyCompatible=pending.historyReset&&eye.historyReset;
 if(!historyCompatible)historyCompatible=!pending.historyReset&&!eye.historyReset&&pending.historyIdentity&&eye.historyIdentity&&pending.historyIdentity!=eye.historyIdentity;
 if(pending.beforeTemporal||eye.beforeTemporal)historyCompatible=pending.beforeTemporal&&eye.beforeTemporal&&!pending.historyIdentity&&!eye.historyIdentity&&!pending.historyReset&&!eye.historyReset;
 if(!pending.color||pending.color.Get()==eye.color.Get()||!historyCompatible||pending.rig.serial!=eye.rig.serial||pending.rig.epoch!=eye.rig.epoch||pending.renderFrame!=eye.renderFrame){pairing.rightNotStored();return reject();}
 auto pair=std::make_shared<StereoPair>();pair->eyes={std::move(pending),std::move(eye)};pair->serial=++pairSerial;pair->createdAt=GetTickCount64();latest=std::move(pair);return true;
}
std::shared_ptr<const StereoPair> completedStereoPair(){
 std::lock_guard lock(mutex);
 if(!rig.valid||GetTickCount64()-rig.locatedAt>150||!latest||latest->eyes[0].rig.epoch!=rig.epoch||GetTickCount64()-latest->createdAt>150||GetTickCount64()-latest->eyes[0].rig.locatedAt>150)return {};
 for(auto& eye:latest->eyes){auto value=eye.fence->GetCompletedValue();if(value==UINT64_MAX||value<eye.readyValue)return {};}
 return latest;
}
void clearStereoBridge(){std::lock_guard lock(mutex);rig.valid=false;++rig.epoch;resetPair();}
uint64_t stereoPairsProduced(){std::lock_guard lock(mutex);return pairSerial;}
}
