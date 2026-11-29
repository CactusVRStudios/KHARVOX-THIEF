#include "exception_probe.hpp"
#include "transport.hpp"
#include "game_binary.hpp"
#include <atomic>
namespace {
HANDLE output=INVALID_HANDLE_VALUE;
std::atomic<unsigned> count{};
std::atomic<uint64_t> frame{};
std::atomic<uint32_t> phase{};
struct Record {
 uint32_t magic{0x31584554},size{sizeof(Record)},pid{},tid{};
 uint64_t tick{},gameBase{},faultModule{},renderFrame{};
 uint32_t renderPhase{},stackBytes{};
 EXCEPTION_RECORD exception{};
 CONTEXT context{};
 unsigned char stack[4096]{};
};
Record records[4];
struct DumpRequest {LONG ready;DWORD thread;EXCEPTION_POINTERS* pointers;};
DumpRequest* request{};
HANDLE doneEvent{};
std::atomic<uint64_t> lastDeath{};
std::atomic_flag claimed=ATOMIC_FLAG_INIT;
bool lostLegacyProbe{};
EXCEPTION_RECORD dumpException{};
CONTEXT dumpContext{};
EXCEPTION_POINTERS dumpPointers{&dumpException,&dumpContext};
void requestDeathDump(EXCEPTION_POINTERS* info){
 const auto& e=*info->ExceptionRecord;
 if(!request||e.ExceptionCode!=EXCEPTION_ACCESS_VIOLATION||e.NumberParameters<2)return;
 if(!lostLegacyProbe&&e.ExceptionInformation[1]>=65536)return;
 const auto death=lastDeath.load();
 if(!death||GetTickCount64()-death>60000||claimed.test_and_set())return;
 dumpException=e;dumpContext=*info->ContextRecord;
 request->thread=GetCurrentThreadId();request->pointers=&dumpPointers;
 InterlockedExchange(&request->ready,1);
 WaitForSingleObject(doneEvent,15000);
}
LONG CALLBACK observe(EXCEPTION_POINTERS* info){
 requestDeathDump(info);
 auto code=info->ExceptionRecord->ExceptionCode;
 const bool alwaysRecord=code==EXCEPTION_BREAKPOINT||code==EXCEPTION_INT_DIVIDE_BY_ZERO;
 if(!alwaysRecord&&(!phase.load()||(code!=EXCEPTION_ACCESS_VIOLATION&&code!=EXCEPTION_ILLEGAL_INSTRUCTION&&code!=EXCEPTION_IN_PAGE_ERROR)))return EXCEPTION_CONTINUE_SEARCH;
 unsigned i=count.fetch_add(1);if(i>=4||output==INVALID_HANDLE_VALUE)return EXCEPTION_CONTINUE_SEARCH;
 auto& r=records[i];r.pid=GetCurrentProcessId();r.tid=GetCurrentThreadId();r.tick=GetTickCount64();
 r.renderFrame=frame.load();r.renderPhase=phase.load();r.gameBase=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 r.exception=*info->ExceptionRecord;r.context=*info->ContextRecord;
 MEMORY_BASIC_INFORMATION memory{};
 if(VirtualQuery(info->ExceptionRecord->ExceptionAddress,&memory,sizeof(memory)))r.faultModule=reinterpret_cast<uintptr_t>(memory.AllocationBase);
 SIZE_T done{};ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(r.context.Rsp),r.stack,sizeof(r.stack),&done);r.stackBytes=static_cast<uint32_t>(done);
 DWORD written{};WriteFile(output,&r,sizeof(r),&written,nullptr);FlushFileBuffers(output);
 // First-chance observation only: never swallow, retry, or alter the exception.
 return EXCEPTION_CONTINUE_SEARCH;
}
}
void markPlayerDeathForDump(){lastDeath.store(GetTickCount64());}
void markRenderProbe(uint64_t f,uint32_t p){frame=f;phase=p;}
void installExceptionProbe(){
 wchar_t path[32768]{};auto n=GetEnvironmentVariableW(L"THIEF_LOG",path,32768);
 if(!n||n+27>=32768)return;
 static std::atomic_flag installed=ATOMIC_FLAG_INIT;
 if(installed.test_and_set())return;
 lostLegacyProbe=thief::lostLegacy();
 const DWORD pid=GetCurrentProcessId();
 swprintf_s(path+n,32768-n,L".%lu.exceptions.bin",pid);
 output=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
 wchar_t channel[160]{};
 auto length=GetEnvironmentVariableW(L"THIEF_DUMP_CHANNEL",channel,160);
 if(length&&length<140){
  swprintf_s(channel+length,160-length,L"-%lu",pid);
  HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,64,channel);
  if(mapping){
   wcscat_s(channel,L"-done");doneEvent=CreateEventW(nullptr,TRUE,FALSE,channel);
   if(doneEvent)request=static_cast<DumpRequest*>(MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,sizeof(DumpRequest)));
   CloseHandle(mapping);
  }
 }
 if(!request&&output==INVALID_HANDLE_VALUE)return;
 logf("death dump channel pid=%lu ready=%d access=%s; first-chance within 60s of death",pid,request!=nullptr,lostLegacyProbe?"any":"near-null");
 auto handler=AddVectoredExceptionHandler(1,observe);
 logf("exception observer installed=%d recordBytes=%zu; max4 first-chance records, never handles exception",handler!=nullptr,sizeof(Record));
}
