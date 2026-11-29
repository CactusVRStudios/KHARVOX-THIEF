// Attach to one explicitly supplied test PID. Observe fatal exceptions without
// memory writes, injected breakpoints or swallowing application exceptions.
#include <windows.h>
#include <dbghelp.h>
#include <cstdio>
#include <cstdlib>

int wmain(int argc,wchar_t** argv){
 if(argc!=3)return 2;
 const DWORD pid=wcstoul(argv[1],nullptr,10);
 HANDLE process=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ,FALSE,pid);
 if(!process)return 3;
 if(!DebugActiveProcess(pid)){CloseHandle(process);return 4;}
 DebugSetProcessKillOnExit(FALSE);
 FILE* log{};_wfopen_s(&log,argv[2],L"w");
 if(!log){DebugActiveProcessStop(pid);CloseHandle(process);return 5;}
 SymSetOptions(SYMOPT_DEFERRED_LOADS|SYMOPT_UNDNAME|SYMOPT_FAIL_CRITICAL_ERRORS);
 bool symbols=false,initialBreak=true,done=false;
 const auto deadline=GetTickCount64()+180000;
 fprintf(log,"attached pid=%lu; no application exceptions handled\n",pid);fflush(log);
 while(!done&&GetTickCount64()<deadline){
  DEBUG_EVENT event{};if(!WaitForDebugEvent(&event,250))continue;
  DWORD status=DBG_CONTINUE;
  if(event.dwDebugEventCode==CREATE_PROCESS_DEBUG_EVENT){
   auto& e=event.u.CreateProcessInfo;
   fprintf(log,"game base=%p\n",e.lpBaseOfImage);
   if(e.hFile)CloseHandle(e.hFile);
   // Debug handles delivered by the OS are closed on EXIT_PROCESS.
  }else if(event.dwDebugEventCode==LOAD_DLL_DEBUG_EVENT){
   auto& e=event.u.LoadDll;wchar_t path[1024]{};
   if(e.hFile){GetFinalPathNameByHandleW(e.hFile,path,1024,0);CloseHandle(e.hFile);}
   fprintf(log,"module %p %ls\n",e.lpBaseOfDll,path);
  }else if(event.dwDebugEventCode==EXCEPTION_DEBUG_EVENT){
   auto& e=event.u.Exception;const auto code=e.ExceptionRecord.ExceptionCode;
   status=DBG_EXCEPTION_NOT_HANDLED;
   if(initialBreak&&code==EXCEPTION_BREAKPOINT){initialBreak=false;status=DBG_CONTINUE;}
   else if(code==0xc0000409||!e.dwFirstChance){
    fprintf(log,"fatal code=%08lx firstChance=%lu tid=%lu pc=%p info0=%llx\n",code,e.dwFirstChance,event.dwThreadId,e.ExceptionRecord.ExceptionAddress,e.ExceptionRecord.ExceptionInformation[0]);
    HANDLE thread=OpenThread(THREAD_GET_CONTEXT|THREAD_QUERY_INFORMATION,FALSE,event.dwThreadId);
    CONTEXT c{};c.ContextFlags=CONTEXT_FULL;
    if(thread&&GetThreadContext(thread,&c)){
     fprintf(log,"rip=%llx rsp=%llx rbp=%llx rcx=%llx rdx=%llx rax=%llx\n",c.Rip,c.Rsp,c.Rbp,c.Rcx,c.Rdx,c.Rax);
     if(!symbols)symbols=SymInitialize(process,"",TRUE)!=FALSE;
     STACKFRAME64 f{};f.AddrPC.Offset=c.Rip;f.AddrPC.Mode=AddrModeFlat;
     f.AddrStack.Offset=c.Rsp;f.AddrStack.Mode=AddrModeFlat;f.AddrFrame.Offset=c.Rbp;f.AddrFrame.Mode=AddrModeFlat;
     for(unsigned i=0;i<32;++i){
      DWORD64 base=SymGetModuleBase64(process,f.AddrPC.Offset);
      fprintf(log,"frame%u pc=%llx module=%llx rva=%llx sp=%llx\n",i,f.AddrPC.Offset,base,f.AddrPC.Offset-base,f.AddrStack.Offset);
      if(!StackWalk64(IMAGE_FILE_MACHINE_AMD64,process,thread,&f,&c,nullptr,SymFunctionTableAccess64,SymGetModuleBase64,nullptr)||!f.AddrPC.Offset)break;
     }
    }
    if(thread)CloseHandle(thread);
    fflush(log);
   }
  }else if(event.dwDebugEventCode==EXIT_PROCESS_DEBUG_EVENT){
   fprintf(log,"exit=%08lx\n",event.u.ExitProcess.dwExitCode);done=true;
  }
  ContinueDebugEvent(event.dwProcessId,event.dwThreadId,status);
 }
 if(!done){fprintf(log,"timeout; detached\n");DebugActiveProcessStop(pid);}
 if(symbols)SymCleanup(process);fclose(log);CloseHandle(process);return 0;
}
