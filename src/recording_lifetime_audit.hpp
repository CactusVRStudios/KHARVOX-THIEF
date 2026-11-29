#pragma once
#include "transport.hpp"
#include <atomic>
#include <mutex>
#include <map>

// One bounded observation, with the existing per-eye GPU waits intact.
// Command-list Reset alone is legal while an older recording executes; Reset
// of its command ALLOCATOR is not. Distinguish these before overlapping eyes.
class RecordingLifetimeAudit {
 struct Use {unsigned eyes{},listResets{},allocatorResets{},rightResetsAfterLeft{};};
 std::mutex mutex;
 std::atomic<unsigned> phase{}; // 0 off, 1 first eye, 2 second eye
 std::map<ID3D12CommandAllocator*,Use> uses;
 uint64_t frame{};std::atomic<bool> done{};unsigned resets[2]{},allocResets[2]{},failed{},overflow{};
public:
 static RecordingLifetimeAudit& instance(){static auto* p=new RecordingLifetimeAudit;return *p;}
 static bool requested(){static bool enabled=[] {wchar_t value[2]{};GetEnvironmentVariableW(L"THIEF_RECORDING_LIFETIME_AUDIT",value,2);return value[0]==L'1';}();return enabled;}
 bool active()const{return phase.load(std::memory_order_acquire)!=0;}
 void begin(uint64_t current){if(!requested()||done)return;std::lock_guard lock(mutex);if(done)return;done=true;frame=current;phase.store(1,std::memory_order_release);}
 void second(uint64_t current){if(!active())return;std::lock_guard lock(mutex);if(frame==current)phase.store(2,std::memory_order_release);}
 void listReset(ID3D12CommandAllocator* allocator,HRESULT result){
  if(!active())return;std::lock_guard lock(mutex);unsigned eye=phase.load();if(!eye)return;
  if(FAILED(result)){++failed;return;}if(uses.size()>=512&&!uses.contains(allocator)){++overflow;return;}
  auto& u=uses[allocator];u.eyes|=1u<<(eye-1);++u.listResets;++resets[eye-1];
 }
 void allocatorReset(ID3D12CommandAllocator* allocator,HRESULT result){
  if(!active())return;std::lock_guard lock(mutex);unsigned eye=phase.load();if(!eye)return;
  if(FAILED(result)){++failed;return;}if(uses.size()>=512&&!uses.contains(allocator)){++overflow;return;}
  auto& u=uses[allocator];++u.allocatorResets;++allocResets[eye-1];
  if(eye==2&&(u.eyes&1))++u.rightResetsAfterLeft;
 }
 void finish(uint64_t current){
  if(!active())return;std::lock_guard lock(mutex);if(frame!=current)return;phase=0;
  unsigned shared{},hazards{};for(auto& [allocator,u]:uses){shared+=u.eyes==3;if(u.rightResetsAfterLeft){++hazards;if(hazards<=6)logf("recording allocator reuse frame=%llu allocator=%p rightResetsAfterLeft=%u",frame,allocator,u.rightResetsAfterLeft);}}
  logf("recording lifetime audit frame=%llu allocators=%zu shared=%u listResets=(%u %u) allocatorResets=(%u %u) rightResetOfLeftAllocator=%u failed=%u overflow=%u; existing GPU waits retained, zero is not proof for descriptors/uploads",frame,uses.size(),shared,resets[0],resets[1],allocResets[0],allocResets[1],hazards,failed,overflow);
 }
};
