#pragma once
#include <array>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>
namespace thief {
enum class CinemaEventKind:unsigned {Scene=1,Rig,Render,Dlss,FrameGen,Xr,WaitInvalidated,History};
struct CinemaEvent {
 uint64_t tick{},frame{},epoch{},object{},related{};
 CinemaEventKind kind{};unsigned flags{},reason{};std::array<double,8> value{};
};
// Fixed-capacity memory recorder shared by the real recorder and offline tests.
// No per-frame allocation or disk access. Capture windows never extend on churn.
struct CinemaTraceBuffer {
 static constexpr size_t capacity=8192,preCapacity=512;
 std::array<CinemaEvent,preCapacity> pre{};size_t head{},count{};
 std::vector<CinemaEvent> clip;uint64_t start{},deadline{};unsigned route{},sequence{},dropped{};bool active{};
 CinemaTraceBuffer(){clip.reserve(capacity);}
 bool observe(unsigned next,uint64_t now){
  const bool film=next==2||next==4,wasFilm=route==2||route==4;
  const bool trigger=next!=route&&(film||wasFilm);route=next;
  if(!trigger||active||sequence>=32)return false;
  ++sequence;active=true;start=now;deadline=now+8000;dropped=0;clip.clear();
  for(size_t i=0;i<count;++i){const auto& e=pre[(head+preCapacity-count+i)%preCapacity];if(now>=e.tick&&now-e.tick<=500)clip.push_back(e);}
  return true;
 }
 void record(CinemaEvent e){
  pre[head]=e;head=(head+1)%preCapacity;count=std::min(count+1,preCapacity);
  if(active&&e.tick<=deadline){if(clip.size()<capacity)clip.push_back(e);else ++dropped;}
 }
 bool take(uint64_t now,bool force,std::vector<CinemaEvent>& out){
  if(!active||(!force&&now<deadline))return false;
  out.clear();clip.swap(out);active=false;return true;
 }
};
void startCinemaTrace();
void stopCinemaTrace();
void cinemaTrace(CinemaEvent);
void cinemaTraceScene(unsigned route,CinemaEvent);
struct CinemaTraceSession {CinemaTraceSession(){startCinemaTrace();}~CinemaTraceSession(){stopCinemaTrace();}};
}
