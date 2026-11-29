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
  CONTEXT c=t.saved;c.Dr0=base+0x156e4ed;c.Dr1=0;c.Dr2=0;c.Dr3=0;c.Dr6=0;c.Dr7=1;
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
     int slot=c.Rip==base+0x156e4ed?0:c.Rip==base+0x19083e8?1:c.Rip==base+0x18bc924?2:-1;
     if(slot>=0){


      ULONG64 params{},cam{},provider{},table{},entries{}; unsigned n{};
      read(c.R14+0xa8,&params,8);read(params+0x108b0,&cam,8);read(c.Rsp+0x118,&provider,8);read(c.R14+0x68,&table,8);
      unsigned char camera[1024]{},viewport[1072]{},header[48]{};
      read(cam,camera,sizeof(camera));read(provider,viewport,sizeof(viewport));read(table,header,sizeof(header));
      memcpy(&n,header+0x10,4);memcpy(&entries,header+0x18,8);
      auto hex=[&](const void* p,size_t n){for(size_t i=0;i<n;++i)fprintf(out,"%02x",((const unsigned char*)p)[i]);};
      auto mapped=[&](ULONG64 address)->ULONG64{
       unsigned total{};read(base+0x62bb110,&total,4);if(total>2048)return 0;
       const auto kind=address>>59;
       if(kind>=1&&kind<=14){const auto index=(address>>48)&0x7ff;ULONG64 pool{},memory{};if(index<total&&read(base+0x62ba110+index*8,&pool,8)&&read(pool+0x20,&memory,8)&&memory)return memory+(address&0xffffffffffff);return 0;}
       for(unsigned i=1;i<total&&i<15;++i){ULONG64 pool{},type{},memory{},gpu{};unsigned bytes{};
        if(read(base+0x62ba110+i*8,&pool,8)&&pool&&read(pool,&type,8)&&read(type+8,&bytes,4)&&read(pool+0x20,&memory,8)&&read(pool+0x28,&gpu,8)&&memory){
         if(gpu&&address>=gpu&&address-gpu<bytes)return memory+address-gpu;
         if(address>=memory&&address-memory<bytes)return address;
        }}return 0;
      };
      if(camera[0x3e3]==1&&n<=64){++hits[slot];
       ULONG64 frame{};unsigned face{};unsigned char shadow[1024]{};
       read(params,&frame,8);read(c.R14+0xc4,&face,4);read(c.Rbp,shadow,sizeof(shadow));
       fprintf(out,"{\"frame\":%llu,\"face\":%u,\"shadowHex\":\"",frame,face);hex(shadow,sizeof(shadow));fprintf(out,"\"}\n");
       fprintf(out,"{\"slot\":0,\"camera\":\"%llx\",\"cameraHex\":\"",cam);hex(camera,sizeof(camera));
       fprintf(out,"\",\"viewportHex\":\"");hex(viewport,sizeof(viewport));fprintf(out,"\",\"tableHex\":\"");hex(header,sizeof(header));fprintf(out,"\",\"entries\":[");
       for(unsigned i=0;i<n;++i){unsigned char entry[40]{},bytes[4096]{};ULONG64 addr{},layout{};unsigned size{};read(entries+i*40,entry,40);memcpy(&addr,entry,8);memcpy(&layout,entry+8,8);read(layout+0xc,&size,4);
        if(size>4096)size=0;const auto memory=mapped(addr);if(!memory||!read(memory,bytes,size))size=0;
        fprintf(out,"%s{\"entry\":\"",i?",":"");hex(entry,40);fprintf(out,"\",\"data\":\"");hex(bytes,size);fprintf(out,"\"}");
       }fprintf(out,"]}\n");fflush(out);
      }
      // At most twelve samples per site; don't repeatedly stop the game.
      if(hits[slot]>=12)c.Dr7&=~(3ull<<(slot*2));
      c.Dr6=0;c.EFlags|=0x10000;SetThreadContext(t.handle,&c);status=DBG_CONTINUE;
     }
    }
   }
  }
  ContinueDebugEvent(e.dwProcessId,e.dwThreadId,status);
  if(hits[0]>=12)break;
 }
 // Suspend each owned thread while restoring only the registers we changed.
 for(auto& [tid,t]:threads){if(!exited&&SuspendThread(t.handle)!=DWORD(-1)){t.saved.ContextFlags=CONTEXT_DEBUG_REGISTERS;SetThreadContext(t.handle,&t.saved);ResumeThread(t.handle);}CloseHandle(t.handle);}
 if(!exited)DebugActiveProcessStop(pid);
 fprintf(out,"{\"detached\":true,\"tick\":%llu,\"hits\":[%u,%u,%u]}\n",GetTickCount64(),hits[0],hits[1],hits[2]);fclose(out);CloseHandle(process);return 0;
}
