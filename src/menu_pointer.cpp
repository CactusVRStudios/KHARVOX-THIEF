#include "menu_pointer.hpp"
#include "menu_pointer_policy.hpp"
#include <mutex>
#include <deque>

namespace thief {
namespace {
std::mutex mutex;
HWND window{};bool installed{};
struct Target {bool allowed{},hit{};float u{},v{};uint64_t tick{};};
Target target,polled;
std::deque<bool> edges;
bool desiredDown{},nativeDown{};
MenuTrigger trigger;
uint64_t lastEpoch{},lastSession{},lastAnchor{};
SceneSample pointerScene{};
bool foreground(){DWORD pid{};return window&&IsWindow(window)&&!IsIconic(window)&&GetWindowThreadProcessId(window,&pid)&&pid==GetCurrentProcessId()&&GetForegroundWindow()==window;}
bool menuContext(const SceneSample& scene){
 CURSORINFO cursor{sizeof(CURSORINFO)};
 const bool shown=!(lostLegacy()&&scene.dt>0&&!strcmp(scene.name,"CameraControlStrafe"))&&scene.kind==NativeScene::Unknown&&GetCursorInfo(&cursor)&&(cursor.flags&CURSOR_SHOWING);
 return menuPointerContext(scene,shown);
}
bool fresh(const Target& t,uint64_t now){return t.allowed&&t.tick&&now>=t.tick&&now-t.tick<=100;}
bool permitted(const Target& t){const auto h=hands::latest();const auto now=GetTickCount64();return fresh(t,now)&&h.tick&&now>=h.tick&&now-h.tick<=100&&h.focused&&h.hands[1].aimTracked&&h.session==lastSession&&h.bindingsEpoch==lastEpoch&&foreground();}
bool point(const Target& t,POINT* out){RECT client{};if(!out||!t.hit||!GetClientRect(window,&client)||client.right<=0||client.bottom<=0)return false;
 auto p=circlevr::menu::cursorPixel(t.u,t.v,client.right,client.bottom);POINT screen{p.x,p.y};if(!ClientToScreen(window,&screen))return false;*out=screen;return true;}
void clearTarget(){target={};polled={};edges.clear();desiredDown=false;}
circlevr::Pose pose(XrPosef p){return {{p.orientation.x,p.orientation.y,p.orientation.z,p.orientation.w},{p.position.x,p.position.y,p.position.z}};}
}
void menuInputReady(bool ready){std::lock_guard lock(mutex);installed=ready;if(!ready)clearTarget();}
void menuGameWindow(HWND w){std::lock_guard lock(mutex);if(window!=w){clearTarget();window=w;trigger={};}}
void clearMenuPointer(){std::lock_guard lock(mutex);clearTarget();trigger={};}
MenuPointerVisual updateMenuPointer(const XrCompositionLayerQuad* panel,const XrPosef& head,const hands::Snapshot& sample,const SceneSample& scene,uint64_t anchorSerial,uint32_t imageWidth,uint32_t imageHeight){
 std::lock_guard lock(mutex);MenuPointerVisual visual;const auto now=GetTickCount64();
 const bool boundary=lastEpoch!=sample.bindingsEpoch||lastSession!=sample.session||!sameMenuPointerScene(pointerScene,scene)||lastAnchor!=anchorSerial;
 if(boundary){clearTarget();trigger={};lastEpoch=sample.bindingsEpoch;lastSession=sample.session;pointerScene=scene;lastAnchor=anchorSerial;}
 const auto& hand=sample.hands[1];
 const bool context=menuContext(scene);
 bool allowed=alphaEnabled()&&alphaSettings().menuPointer&&installed&&panel&&panel->space&&sample.focused&&sample.tick&&now>=sample.tick&&now-sample.tick<=100&&hand.aimTracked&&foreground()&&context;
 static int lastContext=-1;static unsigned contextReports{};
 if(lastContext!=int(context)){lastContext=int(context);if(contextReports++<40)logf("ALPHA menu pointer context=%d scene=%s camera=%s; verified title/pause ownership, no image-wait debounce",context,sceneName(scene.kind),scene.name);}
 // The actual screen has already been anchored. A second250ms dwell on each
 // missed render/tracking sample only made the ray disappear. MenuTrigger
 // independently requires release before a new press after every boundary.
 bool hit=false;float u{},v{};
 if(allowed){
  const circlevr::menu::Panel geometry{pose(panel->pose),panel->size.width,panel->size.height};
  const auto aim=pose(hand.aim);auto intersect=circlevr::menu::intersectPanel(geometry,aim);
  visual.visible=true;visual.from=aim.position;visual.eye=pose(head).position;
  visual.to=intersect?intersect->point:aim.position+circlevr::rotate(aim.orientation,{0,0,-2});
  if(intersect){
   const auto& r=panel->subImage.imageRect;
   u=circle::motor::imageCoordinate(intersect->u,float(r.offset.x),float(r.extent.width),float(imageWidth));
   v=circle::motor::imageCoordinate(intersect->v,float(r.offset.y),float(r.extent.height),float(imageHeight));
   hit=std::isfinite(u)&&std::isfinite(v)&&u>=0&&u<=1&&v>=0&&v<=1;
   visual.hit=hit;visual.dot=circlevr::menu::dotPose(geometry,intersect->u,intersect->v,.003f);
  }
 }
 const int edge=trigger.update(allowed,hit,hand.trigger,sample.session,sample.bindingsEpoch,anchorSerial);
 // Losing the target cancels pending presses, rather than replaying a short
 // click after focus/scene changes. Releasing is handled at the native poll.
 if(!allowed||!hit){edges.clear();desiredDown=false;}
 else if(edge){desiredDown=edge>0;if(edges.size()<4)edges.push_back(desiredDown);else{edges.clear();desiredDown=false;trigger={};}if(edge>0)hands::requestHaptic(1,.12f,20);}
 target={allowed,hit,u,v,now};return visual;
}
void menuKeyboardState(BYTE* keys){
 if(!keys)return;
 {std::lock_guard lock(mutex);if(!target.allowed&&!polled.allowed)return;}
 // Validate once per native keyboard/cursor poll, OUTSIDE the shared lock.
 // Cursor/warp/clip queries reuse this route instead of traversing player,
 // document and FMENU memory repeatedly while the XR thread needs the lock.
 const auto scene=observeScene();const bool context=menuContext(scene);
 std::lock_guard lock(mutex);
 if(!context||!sameMenuPointerScene(pointerScene,scene)||!permitted(target)||!target.hit){
  edges.clear();desiredDown=false;polled={};
  target={};trigger={};
  nativeDown=false; // Original OS state already releases our virtual button.
  return;
 }
 // Native GetKeyboardState -> GetCursorPos occur in this order in 14c29d0.
 // Latch the same target for the rest of that input poll, even if XR advances.
 polled=target;
 if(!edges.empty()){nativeDown=edges.front();edges.pop_front();}else nativeDown=desiredDown;
 keys[VK_LBUTTON]|=nativeDown?0x80:0; // Keep a real mouse usable in menus.
 static unsigned reports{};static NativeScene reportedScene=NativeScene::Unknown;
 if(!reports||reportedScene!=scene.kind){reportedScene=scene.kind;if(reports++<20)logf("ALPHA menu pointer reached native keyboard poll scene=%s camera=%s; virtual cursor and trigger active",sceneName(scene.kind),scene.name);}
}
bool menuCursorPosition(POINT* out){std::lock_guard lock(mutex);const auto& t=fresh(polled,GetTickCount64())?polled:target;return permitted(t)&&point(t,out);}
bool menuPointerOwnsCursor(){POINT p{};return menuCursorPosition(&p);}
}
