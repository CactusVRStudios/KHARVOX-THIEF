#pragma once
#include <windows.h>
#include <openxr/openxr.h>
#include <dxgi1_4.h>
#include <Xinput.h>
#include <string>
#include <stdexcept>

namespace thief {
struct CinemaTracking {
 XrView eyes[2]{};
 XrTime time{};
 XrDuration period{};
 uint64_t tick{};
 XINPUT_STATE framePad{};bool frameConnected{};int activePad{-1};
 XINPUT_STATE pad[4]{};bool padConnected[4]{};
 bool valid{},focused{},visible{};
};
struct CinemaPanel {
 uint32_t surface{};
 XrRect2Di rect{};
 XrExtent2Df size{};
 XrEyeVisibility eye{};
 XrCompositionLayerFlags flags{};
 XrPosef pose{};bool viewSpace{};
};
struct CinemaExchange {
 LUID adapter{};
 DXGI_FORMAT format{};
 XrViewConfigurationView recommendations[2]{};
 CinemaTracking tracking{};
 DWORD producer{};
 uint64_t serial{},ack{},published{};
 unsigned count{};
 CinemaPanel panels[8]{};
};
class CinemaChannel {
 HANDLE mapping{},mutex{};
public:
 std::wstring name;
 CinemaExchange* data{};
 CinemaChannel()=default;
 CinemaChannel(const CinemaChannel&)=delete;
 ~CinemaChannel(){if(data)UnmapViewOfFile(data);if(mapping)CloseHandle(mapping);if(mutex)CloseHandle(mutex);}
 bool open(const std::wstring& n,bool host){
  name=n;if(!n.starts_with(L"Local\\KHARVOX-Room-")||n.size()>160)return false;
  auto section=n+L".cinema.frames",lock=n+L".cinema.mutex";
  mutex=host?CreateMutexW(nullptr,FALSE,lock.c_str()):OpenMutexW(SYNCHRONIZE|MUTEX_MODIFY_STATE,FALSE,lock.c_str());
  mapping=host?CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(CinemaExchange),section.c_str()):OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,section.c_str());
  if(mapping)data=static_cast<CinemaExchange*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(CinemaExchange)));
  return mutex&&data;
 }
 struct Guard {
  HANDLE handle;
  Guard(HANDLE h,DWORD timeout):handle(h){auto result=WaitForSingleObject(h,timeout);if(result!=WAIT_OBJECT_0&&result!=WAIT_ABANDONED)handle=nullptr;}
  Guard(const Guard&)=delete;
  ~Guard(){if(handle)ReleaseMutex(handle);}
  explicit operator bool()const{return handle!=nullptr;}
 };
 Guard lock(DWORD timeout=0){return Guard(mutex,timeout);}
 std::wstring surface(DWORD pid,unsigned id)const{return name+L".surface."+std::to_wstring(pid)+L"."+std::to_wstring(id);}
};
}
