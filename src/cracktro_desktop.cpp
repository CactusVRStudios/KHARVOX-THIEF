#include "cracktro2.hpp"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cstdio>

namespace thief {
namespace {
using Clock=std::chrono::steady_clock;
struct DesktopIntro {
 Cracktro2 intro;
 HANDLE launcher;
 Clock::time_point started;
 void paint(HWND window,HDC dc){
  RECT client{};
  GetClientRect(window,&client);
  const int width=client.right,height=client.bottom;
  if(!width||!height)return;
  const int w=std::min(width,height*4/3),h=w*3/4;
  const int x=(width-w)/2,y=(height-h)/2;
  int saved=SaveDC(dc);
  ExcludeClipRect(dc,x,y,x+w,y+h);
  FillRect(dc,&client,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
  RestoreDC(dc,saved);

  BITMAPV4HEADER format{};
  format.bV4Size=sizeof(format);
  format.bV4Width=Cracktro2::width;
  format.bV4Height=-static_cast<LONG>(Cracktro2::height);
  format.bV4Planes=1;
  format.bV4BitCount=32;
  format.bV4V4Compression=BI_BITFIELDS;
  format.bV4RedMask=0xff;format.bV4GreenMask=0xff00;format.bV4BlueMask=0xff0000;
  const double seconds=std::chrono::duration<double>(Clock::now()-started).count();
  SetStretchBltMode(dc,COLORONCOLOR);
  StretchDIBits(dc,x,y,w,h,0,0,Cracktro2::width,Cracktro2::height,intro.render(seconds),
                reinterpret_cast<BITMAPINFO*>(&format),DIB_RGB_COLORS,SRCCOPY);
 }
};
LRESULT CALLBACK desktopProc(HWND window,UINT msg,WPARAM wp,LPARAM lp){
 auto* state=reinterpret_cast<DesktopIntro*>(GetWindowLongPtrW(window,GWLP_USERDATA));
 switch(msg){
 case WM_NCCREATE:{
  auto* create=reinterpret_cast<CREATESTRUCTW*>(lp);
  SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(create->lpCreateParams));
  return DefWindowProcW(window,msg,wp,lp);
 }
 case WM_ERASEBKGND:return 1;
 case WM_TIMER:
  if(WaitForSingleObject(state->launcher,0)!=WAIT_TIMEOUT)DestroyWindow(window);
  else if(!IsIconic(window))InvalidateRect(window,nullptr,FALSE);
  return 0;
 case WM_PRINTCLIENT:state->paint(window,reinterpret_cast<HDC>(wp));return 0;
 case WM_PAINT:{
  PAINTSTRUCT paint{};HDC dc=BeginPaint(window,&paint);
  state->paint(window,dc);EndPaint(window,&paint);return 0;
 }
 case WM_KEYDOWN:
 case WM_LBUTTONDOWN:
 case WM_MBUTTONDOWN:
 case WM_RBUTTONDOWN:
 case WM_XBUTTONDOWN:
  DestroyWindow(window);return 0;
 case WM_DESTROY:PostQuitMessage(0);return 0;
 }
 return DefWindowProcW(window,msg,wp,lp);
}
}
int runDesktopCracktro(const wchar_t* assets,DWORD launcherPid){
 HANDLE launcher=OpenProcess(SYNCHRONIZE,FALSE,launcherPid);
 if(!launcher)return 1;
 struct CloseLauncher {HANDLE handle;~CloseLauncher(){CloseHandle(handle);}} close{launcher};
 try{
  DesktopIntro state{Cracktro2(assets),launcher};
  WNDCLASSW wc{};wc.lpfnWndProc=desktopProc;wc.hInstance=GetModuleHandleW(nullptr);
  wc.lpszClassName=L"KharvoxThiefCracktro";wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
  wc.style=CS_HREDRAW|CS_VREDRAW;
  if(!RegisterClassW(&wc))return 1;
  const DWORD style=WS_OVERLAPPEDWINDOW;
  RECT rect{0,0,800,600};AdjustWindowRect(&rect,style,FALSE);
  POINT pointer{};GetCursorPos(&pointer);MONITORINFO monitor{sizeof(monitor)};
  GetMonitorInfoW(MonitorFromPoint(pointer,MONITOR_DEFAULTTOPRIMARY),&monitor);
  const RECT work=monitor.rcWork;
  int w=std::min(rect.right-rect.left,work.right-work.left);
  int h=std::min(rect.bottom-rect.top,work.bottom-work.top);
  HWND window=CreateWindowExW(0,wc.lpszClassName,L"Cracktro",style,
    (work.left+work.right-w)/2,(work.top+work.bottom-h)/2,w,h,nullptr,nullptr,wc.hInstance,&state);
  if(!window)return 1;
  if(!SetTimer(window,1,16,nullptr)){DestroyWindow(window);return 1;}
  state.started=Clock::now();ShowWindow(window,SW_SHOWNORMAL);UpdateWindow(window);
  state.intro.startMusic();
  MSG msg{};BOOL result;
  while((result=GetMessageW(&msg,nullptr,0,0))>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
  return result<0?1:0;
 }catch(const std::exception& e){fprintf(stderr,"Desktop Cracktro: %s\n",e.what());return 1;}
}
}
