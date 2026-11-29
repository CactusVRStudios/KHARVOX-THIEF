#include "ngx_runtime_guard.hpp"
#include "frame_generation_startup.hpp"
#include <future>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <stdexcept>
using namespace std::chrono_literals;
void check(bool value,const char* message){if(!value){fprintf(stderr,"FAILED: %s\n",message);std::exit(1);}}
void completed(const std::shared_ptr<thief::FrameGenerationStartup>& work){
 auto deadline=std::chrono::steady_clock::now()+5s;
 while(!work->done.load(std::memory_order_acquire)&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
 check(work->done.load(std::memory_order_acquire),"startup completion bounded in fixture");
}
int main(){
 using namespace thief;
 check(!frameGenerationMayStart(false,true,true,false),"disabled FG never initializes");
 check(!frameGenerationMayStart(true,false,true,false),"loading/mono panel does not initialize");
 check(!frameGenerationMayStart(true,true,false,false),"incomplete stereo does not initialize");
 check(!frameGenerationMayStart(true,true,true,true),"interactive menu does not initialize");
 check(frameGenerationMayStart(true,true,true,false),"world and cinema stereo may initialize after real pair");
 std::atomic<int> active{},overlaps{},calls{};
 std::promise<void> entered,release;auto ready=entered.get_future();auto allow=release.get_future();
 auto game=std::thread([&]{NgxRuntimeLock outer(ngxRuntimeMutex());NgxRuntimeLock recursive(ngxRuntimeMutex());++active;entered.set_value();allow.wait();--active;});
 check(ready.wait_for(5s)==std::future_status::ready,"native initialization entered");
 auto work=FrameGenerationStartup::begin([&]{NgxRuntimeLock guard(ngxRuntimeMutex());if(active.fetch_add(1))++overlaps;++calls;--active;return circle::fg::Capability{true,1,1,"fixture"};});
 check(!work->done.load(std::memory_order_acquire),"XR caller returns while native init owns NGX");
 release.set_value();game.join();completed(work);
 check(overlaps==0&&calls==1&&work->capability.available,"mod waits without overlapping native init");
 auto stress=[&]{for(int i=0;i<2000;++i){NgxRuntimeLock lock(ngxRuntimeMutex());if(active.fetch_add(1))++overlaps;std::this_thread::yield();--active;}};
 std::thread sr(stress),fg(stress);sr.join();fg.join();check(overlaps==0,"SR/FG operations serialize under contention");
 auto failed=FrameGenerationStartup::begin([]()->circle::fg::Capability{throw std::runtime_error("fixture failure");});completed(failed);
 check(!failed->capability.available&&failed->error=="fixture failure","startup failure retains real stereo result");
 std::promise<void> held,finish;auto heldFuture=held.get_future();auto finishFuture=finish.get_future();
 auto life=std::make_shared<int>(42);std::weak_ptr<int> weak=life;
 auto abandoned=FrameGenerationStartup::begin([life,&held,&finishFuture]{held.set_value();finishFuture.wait();return circle::fg::Capability{};});
 check(heldFuture.wait_for(5s)==std::future_status::ready,"lifetime task started");
 auto observer=abandoned;life.reset();abandoned.reset();check(!weak.expired(),"worker retains device/arguments after owner shutdown");
 finish.set_value();completed(observer);
 auto deadline=std::chrono::steady_clock::now()+5s;while(!weak.expired()&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();check(weak.expired(),"worker releases arguments after completion");
 puts("PASS: startup route gating, nonblocking XR handoff, nested NGX init, concurrent game/FG exclusion, failure fallback and worker lifetime. No game/GPU/runtime calls.");
}
