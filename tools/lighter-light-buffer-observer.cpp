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
  CONTEXT c=t.saved;c.Dr0=base+0x18e61d2;c.Dr1=0;c.Dr2=0;c.Dr3=0;c.Dr6=0;c.Dr7=1;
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
     int slot=c.Rip==base+0x18e61d2?0:-1;
     if(slot>=0){

      ULONG64 params{},cam{},frame{},prepared{},packed{},resource{};
      read(c.Rbp-0x60,&params,8);read(params,&frame,8);read(params+0x108b0,&cam,8);read(c.Rbp-0x68,&prepared,8);read(prepared+0xd8,&packed,8);read(c.Rcx,&resource,8);
      unsigned char camera[1024]{},prep[0x488]{},data[664]{},res[128]{};unsigned count{};
      read(cam,camera,sizeof(camera));read(prepared,prep,sizeof(prep));read(prepared+0x3e0,&count,4);read(packed,data,sizeof(data));read(resource,res,sizeof(res));
      if(camera[0x3e3]==1){++hits[0];
       auto hex=[&](const void* v,size_t n){for(size_t i=0;i<n;++i)fprintf(out,"%02x",((const unsigned char*)v)[i]);};
       fprintf(out,"{\"frame\":%llu,\"camera\":\"%llx\",\"prepared\":\"%llx\",\"count\":%u,\"resource\":\"%llx\",\"cameraHex\":\"",frame,cam,prepared,count,resource);hex(camera,sizeof(camera));
       fprintf(out,"\",\"prepHex\":\"");hex(prep,sizeof(prep));fprintf(out,"\",\"dataHex\":\"");hex(data,sizeof(data));fprintf(out,"\",\"resourceHex\":\"");hex(res,sizeof(res));
       ULONG64 context{};read(c.R14+0x120,&context,8);unsigned entries{},states{};read(context+0xa8+0x2000,&entries,4);read(context+0xa8+0xc008,&states,4);
       fprintf(out,"\",\"trackerCount\":%u,\"stateCount\":%u,\"bufferStates\":[",entries,states);
       for(unsigned j=0;j<4;++j){ULONG64 target{};
        if(j<3)read(prepared+0x78+j*32,&target,8);
        else {ULONG64 pool{},type{};read(base+0x62ba110+7*8,&pool,8);read(pool,&type,8);read(type,&target,8);}
        bool found=false;
        fprintf(out,"%s{\"resource\":\"%llx\"",j?",":"",target);
        if(entries==states&&entries<=1024)for(unsigned i=0;i<entries;++i){ULONG64 candidate{};read(context+0xa8+i*8,&candidate,8);if(candidate!=target)continue;
         unsigned char st[40]{};read(context+0xa8+0x2008+i*40,st,40);fprintf(out,",\"stateHex\":\"");hex(st,40);fprintf(out,"\"");found=true;break;}
        fprintf(out,",\"found\":%s}",found?"true":"false");
       }
       ULONG64 lighting{};read(prepared,&lighting,8);unsigned char lightInputs[0x630]{},rootArgs[48]{},stateCache[0x90]{};
       read(lighting,lightInputs,sizeof(lightInputs));read(c.Rbp-0x58,rootArgs,sizeof(rootArgs));read(c.R14+0xb0,stateCache,sizeof(stateCache));
       fprintf(out,"],\"lightingHex\":\"");hex(lightInputs,sizeof(lightInputs));fprintf(out,"\",\"rootArgsHex\":\"");hex(rootArgs,sizeof(rootArgs));fprintf(out,"\",\"stateCacheHex\":\"");hex(stateCache,sizeof(stateCache));
       fprintf(out,"\"}\n");fflush(out);
      }
      // At most twelve samples per site; don't repeatedly stop the game.
      if(hits[slot]>=4)c.Dr7&=~(3ull<<(slot*2));
      c.Dr6=0;c.EFlags|=0x10000;SetThreadContext(t.handle,&c);status=DBG_CONTINUE;
     }
    }
   }
  }
  ContinueDebugEvent(e.dwProcessId,e.dwThreadId,status);
  if(hits[0]>=4)break;
 }
 // Suspend each owned thread while restoring only the registers we changed.
 for(auto& [tid,t]:threads){if(!exited&&SuspendThread(t.handle)!=DWORD(-1)){t.saved.ContextFlags=CONTEXT_DEBUG_REGISTERS;SetThreadContext(t.handle,&t.saved);ResumeThread(t.handle);}CloseHandle(t.handle);}
 if(!exited)DebugActiveProcessStop(pid);
 fprintf(out,"{\"detached\":true,\"tick\":%llu,\"hits\":[%u,%u,%u]}\n",GetTickCount64(),hits[0],hits[1],hits[2]);fclose(out);CloseHandle(process);return 0;
}
