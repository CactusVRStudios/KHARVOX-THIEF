#pragma once
#include <windows.h>
#include <string>
#include <cstdint>
#include <array>
#include <cmath>
namespace thief {
// Named objects are unique per launch and live only while the launcher owns
// their handles. No files, shared global names, or cached game addresses.
struct RoomBootstrapInfo {
 uint32_t version{2},format{},width[2]{},height[2]{},maxWidth[2]{},maxHeight[2]{};
 uint32_t anchorValid{};float head[4]{},screen[4]{}; // xyz + yaw, final tracked helper frame
};
inline float roomYaw(float x,float y,float z,float w){
 const float fx=2*(x*z+w*y),fz=1-2*(x*x+y*y);
 return std::hypot(fx,fz)<.001f?0.f:std::atan2(fx,fz);
}
inline std::array<float,4> rebaseRoomAnchor(const RoomBootstrapInfo& previous,const std::array<float,4>& head){
 const float delta=head[3]-previous.head[3],c=std::cos(delta),s=std::sin(delta);
 const float x=previous.screen[0]-previous.head[0],z=previous.screen[2]-previous.head[2];
 return {head[0]+c*x+s*z,head[1]+previous.screen[1]-previous.head[1],head[2]-s*x+c*z,previous.screen[3]+delta};
}
class RoomBootstrapLink {
 HANDLE ready{},stop{},closed{},mapping{};
 RoomBootstrapInfo* info{};
public:
 ~RoomBootstrapLink(){if(info)UnmapViewOfFile(info);for(auto h:{ready,stop,closed,mapping})if(h)CloseHandle(h);}
 bool open(const std::wstring& name,bool producer=false){
  if(name.empty()||name.size()>160||!name.starts_with(L"Local\\KHARVOX-Room-"))return false;
  ready=OpenEventW(EVENT_MODIFY_STATE|SYNCHRONIZE,FALSE,(name+L".ready").c_str());
  stop=OpenEventW(EVENT_MODIFY_STATE|SYNCHRONIZE,FALSE,(name+L".stop").c_str());
  closed=OpenEventW(EVENT_MODIFY_STATE|SYNCHRONIZE,FALSE,(name+L".closed").c_str());
  mapping=producer?CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(RoomBootstrapInfo),(name+L".state").c_str()):
   OpenFileMappingW(FILE_MAP_READ,FALSE,(name+L".state").c_str());
  if(mapping)info=static_cast<RoomBootstrapInfo*>(MapViewOfFile(mapping,producer?FILE_MAP_ALL_ACCESS:FILE_MAP_READ,0,0,sizeof(RoomBootstrapInfo)));
  return ready&&stop&&closed&&info;
 }
 const RoomBootstrapInfo* state()const{return info;}
 void publish(const RoomBootstrapInfo& value){*info=value;}
 void pose(const std::array<float,4>& head,const std::array<float,4>& screen){
  for(unsigned i=0;i<4;++i){info->head[i]=head[i];info->screen[i]=screen[i];}info->anchorValid=1;
 }
 void markReady(){SetEvent(ready);}
 void markClosed(){if(closed)SetEvent(closed);}
 bool stopped()const{return stop&&WaitForSingleObject(stop,0)==WAIT_OBJECT_0;}
 bool isClosed()const{return closed&&WaitForSingleObject(closed,0)==WAIT_OBJECT_0;}
 bool handoff(DWORD timeout){return stop&&SetEvent(stop)&&WaitForSingleObject(closed,timeout)==WAIT_OBJECT_0;}
};
int runRoomBootstrap(const wchar_t* loader,const wchar_t* name,DWORD parent);
}
