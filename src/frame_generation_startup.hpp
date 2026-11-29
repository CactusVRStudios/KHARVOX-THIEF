#pragma once
#include "framegen/dlssg.hpp"
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <utility>
namespace thief {
constexpr bool frameGenerationMayStart(bool requested,bool stereoRoute,bool completePair,bool interactiveMenu){
 return requested&&stereoRoute&&completePair&&!interactiveMenu;
}
// Starts only after native rendering has produced a complete real pair.
// The XR thread never waits for driver/model initialization. A detached task
// owns its arguments and result until finished, even if the XR session ends.
struct FrameGenerationStartup {
 circle::fg::Capability capability{};
 std::string error;
 std::atomic<bool> done{};
 template<class Initialize> static std::shared_ptr<FrameGenerationStartup> begin(Initialize initialize){
  auto work=std::make_shared<FrameGenerationStartup>();
  std::thread([work,initialize=std::move(initialize)]{
   try{work->capability=initialize();}
   catch(const std::exception& e){work->error=e.what();}
   catch(...){work->error="Frame Generation startup failed";}
   work->done.store(true,std::memory_order_release);
  }).detach();
  return work;
 }
};
}
