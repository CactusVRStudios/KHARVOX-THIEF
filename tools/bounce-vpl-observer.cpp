// Bounded diagnostic: hardware execution breakpoints only. No game code/data
// writes or function calls. Original debug registers restored before detach.
#include <windows.h>
#include <tlhelp32.h>
#include <map>
#include <cstdio>
#include <cstdlib>
#include <share.h>
struct Thread { HANDLE handle{}; CONTEXT saved{}; };
int wmain(int argc,wchar_t** argv){
 if(argc!=4)return 2;
 const DWORD pid=wcstoul(argv[1],nullptr,10);const auto base=_wcstoui64(argv[2],nullptr,16);
 HANDLE process=OpenProcess(PROCESS_VM_READ|PROCESS_QUERY_INFORMATION,FALSE,pid);if(!process)return 3;
 FILE* out{};out=_wfsopen(argv[3],L"w",_SH_DENYNO);if(!out){CloseHandle(process);return 4;}
 if(!DebugActiveProcess(pid)){fclose(out);CloseHandle(process);return 5;}
 DebugSetProcessKillOnExit(FALSE);std::map<DWORD,Thread> threads;
 auto read=[&](ULONG64 ptr,void* dst,size_t size){SIZE_T got{};return ReadProcessMemory(process,(void*)ptr,dst,size,&got)&&got==size;};
 auto arm=[&](DWORD tid){
  if(threads.count(tid))return;
  Thread t;t.handle=OpenThread(THREAD_GET_CONTEXT|THREAD_SET_CONTEXT|THREAD_SUSPEND_RESUME,FALSE,tid);if(!t.handle)return;
  t.saved.ContextFlags=CONTEXT_DEBUG_REGISTERS;
  if(!GetThreadContext(t.handle,&t.saved)||(t.saved.Dr7&0xff)){CloseHandle(t.handle);return;}
  CONTEXT c=t.saved;c.Dr0=base+0x156ca2a;c.Dr1=base+0x1895f13;c.Dr2=base+0x1894d9d;c.Dr3=0;c.Dr6=0;c.Dr7=0x15;
  if(!SetThreadContext(t.handle,&c)){CloseHandle(t.handle);return;}threads.emplace(tid,t);
 };
 bool initial=true,exited=false;unsigned hits[3]{};const auto end=GetTickCount64()+12000;
 fprintf(out,"{\"attachedPid\":%lu,\"base\":\"%llx\"}\n",pid,base);fflush(out);
 while(!exited&&GetTickCount64()<end){
  DEBUG_EVENT e{};if(!WaitForDebugEvent(&e,100))continue;DWORD status=DBG_CONTINUE;
  if(e.dwDebugEventCode==CREATE_PROCESS_DEBUG_EVENT){if(e.u.CreateProcessInfo.hFile)CloseHandle(e.u.CreateProcessInfo.hFile);}
  else if(e.dwDebugEventCode==LOAD_DLL_DEBUG_EVENT){if(e.u.LoadDll.hFile)CloseHandle(e.u.LoadDll.hFile);}
  else if(e.dwDebugEventCode==CREATE_THREAD_DEBUG_EVENT&&!initial)arm(e.dwThreadId);
  else if(e.dwDebugEventCode==EXIT_THREAD_DEBUG_EVENT){auto it=threads.find(e.dwThreadId);if(it!=threads.end()){CloseHandle(it->second.handle);threads.erase(it);}}
  else if(e.dwDebugEventCode==EXIT_PROCESS_DEBUG_EVENT)exited=true;
  else if(e.dwDebugEventCode==EXCEPTION_DEBUG_EVENT){
   status=DBG_EXCEPTION_NOT_HANDLED;const auto code=e.u.Exception.ExceptionRecord.ExceptionCode;
   if(initial&&code==EXCEPTION_BREAKPOINT){
    initial=false;status=DBG_CONTINUE;HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);THREADENTRY32 entry{sizeof(entry)};
    if(snapshot!=INVALID_HANDLE_VALUE){if(Thread32First(snapshot,&entry))do{if(entry.th32OwnerProcessID==pid)arm(entry.th32ThreadID);}while(Thread32Next(snapshot,&entry));CloseHandle(snapshot);}
    fprintf(out,"{\"armedThreads\":%zu,\"tick\":%llu}\n",threads.size(),GetTickCount64());fflush(out);
   }else if(code==EXCEPTION_SINGLE_STEP&&threads.count(e.dwThreadId)){
    auto& t=threads[e.dwThreadId];CONTEXT c{};c.ContextFlags=CONTEXT_FULL|CONTEXT_DEBUG_REGISTERS;
    if(GetThreadContext(t.handle,&c)){
     int slot=c.Rip==base+0x156ca2a?0:c.Rip==base+0x1895f13?1:c.Rip==base+0x1894d9d?2:-1;
     if(slot>=0){

      ULONG64 params{},cam{},frame{},mainCam{};
      if(slot==0){params=c.R8;cam=c.R9;read(params,&frame,8);read(params+0x108b0,&mainCam,8);}else if(slot==1)cam=c.Rbx;
      unsigned char camera[1024]{},mainCamera[1024]{},data[368]{};read(cam,camera,sizeof(camera));read(mainCam,mainCamera,sizeof(mainCamera));if(slot==1)read(c.Rax,data,224);if(slot==2)read(c.Rsp+0x290,data,sizeof(data));++hits[slot];
      auto hex=[&](const void* v,size_t n){for(size_t i=0;i<n;++i)fprintf(out,"%02x",((const unsigned char*)v)[i]);};
      fprintf(out,"{\"slot\":%d,\"frame\":%llu,\"camera\":\"%llx\",\"mainCamera\":\"%llx\",\"cameraHex\":\"",slot,frame,cam,mainCam);
      hex(camera,sizeof(camera));fprintf(out,"\",\"mainCameraHex\":\"");hex(mainCamera,sizeof(mainCamera));fprintf(out,"\",\"dataHex\":\"");hex(data,sizeof(data));fprintf(out,"\"}\n");fflush(out);
      // At most twelve samples per site; don't repeatedly stop the game.
      if(hits[slot]>=4)c.Dr7&=~(3ull<<(slot*2));
      c.Dr6=0;c.EFlags|=0x10000;SetThreadContext(t.handle,&c);status=DBG_CONTINUE;
     }
    }
   }
  }
  ContinueDebugEvent(e.dwProcessId,e.dwThreadId,status);
  if(hits[0]>=6&&(hits[1]>=6||hits[2]>=6))break;
 }
 // Suspend each owned thread while restoring only the registers we changed.
 for(auto& [tid,t]:threads){if(!exited&&SuspendThread(t.handle)!=DWORD(-1)){t.saved.ContextFlags=CONTEXT_DEBUG_REGISTERS;SetThreadContext(t.handle,&t.saved);ResumeThread(t.handle);}CloseHandle(t.handle);}
 if(!exited)DebugActiveProcessStop(pid);
 fprintf(out,"{\"detached\":true,\"tick\":%llu,\"hits\":[%u,%u,%u]}\n",GetTickCount64(),hits[0],hits[1],hits[2]);fclose(out);CloseHandle(process);return 0;
}
