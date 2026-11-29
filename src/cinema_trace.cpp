#include "cinema_trace.hpp"
#include "alpha_settings.hpp"
#include "transport.hpp"
#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <thread>
namespace thief {namespace {
struct TraceState {
 std::mutex mutex;std::condition_variable changed;CinemaTraceBuffer buffer;
 std::thread writer;std::filesystem::path prefix;bool stopping{};
 std::atomic<bool> accepting{};
};
TraceState& state(){static auto* s=new TraceState;return *s;}
void writeClip(TraceState& s,const std::vector<CinemaEvent>& events,unsigned id,unsigned dropped,uint64_t started){
 auto path=s.prefix;path+=L"-cinema-"+std::to_wstring(id)+L"-"+std::to_wstring(started)+L".csv";
 std::ostringstream out;out.imbue(std::locale::classic());
 out<<"# KHARVOX cinema trace v1; metadata only; window=8000ms preroll<=500ms dropped="<<dropped<<"\n";
 out<<"# kinds:1=scene 2=rig 3=render 4=dlss 5=framegen 6=xr 7=wait-invalidated 8=history; schema: tools/CINEMA-TRACE.txt\n";
 out<<"tick,event,frame,epoch,object,related,flags,reason,v0,v1,v2,v3,v4,v5,v6,v7\n";
 out.precision(10);
 for(const auto& e:events){out<<e.tick<<','<<unsigned(e.kind)<<','<<e.frame<<','<<e.epoch<<','<<e.object<<','<<e.related<<','<<e.flags<<','<<e.reason;for(double v:e.value)out<<','<<v;out<<'\n';}
 auto text=out.str();HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
 if(file==INVALID_HANDLE_VALUE){logf("cinema trace write failed id=%u error=%lu",id,GetLastError());return;}
 DWORD written{};const bool ok=WriteFile(file,text.data(),DWORD(text.size()),&written,nullptr)&&written==text.size();CloseHandle(file);
 logf("cinema trace saved id=%u start=%llu events=%zu dropped=%u success=%d file=%ls; metadata only, asynchronous disk write",id,started,events.size(),dropped,ok,path.c_str());
}
void writer(TraceState& s){
 try{
  std::vector<CinemaEvent> output;output.reserve(CinemaTraceBuffer::capacity);
  for(;;){
   std::unique_lock lock(s.mutex);
   s.changed.wait_for(lock,std::chrono::milliseconds(100),[&]{return s.stopping||(s.buffer.active&&GetTickCount64()>=s.buffer.deadline);});
   const bool stop=s.stopping;const auto id=s.buffer.sequence,dropped=s.buffer.dropped;const auto started=s.buffer.start;
   const bool ready=s.buffer.take(GetTickCount64(),stop,output);lock.unlock();
   if(ready)writeClip(s,output,id,dropped,started);
   if(stop)break;
  }
 }catch(const std::exception& e){s.accepting=false;logf("cinema trace disabled: %s",e.what());}
}
}
void startCinemaTrace(){
 if(!alphaFlag("THIEF_CINEMA_TRACE",true))return;
 try{auto& s=state();if(s.writer.joinable())return;
  wchar_t path[32768]{};const auto n=GetEnvironmentVariableW(L"THIEF_LOG",path,32768);if(!n||n>=32768)return;
  s.prefix=std::filesystem::path(path).replace_extension();s.stopping=false;
  s.writer=std::thread([&s]{writer(s);});s.accepting=true;
  logf("cinema trace armed: automatic entry/exit, 8-second windows, 500ms preroll, max32 files; no GPU capture");
 }catch(const std::exception& e){logf("cinema trace unavailable: %s",e.what());}
}
void stopCinemaTrace(){auto& s=state();s.accepting=false;{std::lock_guard lock(s.mutex);s.stopping=true;}s.changed.notify_all();if(s.writer.joinable())s.writer.join();}
void cinemaTrace(CinemaEvent e){auto& s=state();if(!s.accepting)return;if(!e.tick)e.tick=GetTickCount64();std::lock_guard lock(s.mutex);if(s.accepting)s.buffer.record(e);}
void cinemaTraceScene(unsigned route,CinemaEvent e){auto& s=state();if(!s.accepting)return;if(!e.tick)e.tick=GetTickCount64();std::lock_guard lock(s.mutex);if(s.accepting){s.buffer.observe(route,e.tick);s.buffer.record(e);}}
}
