#pragma once
#include <mutex>
namespace thief {
// NGX is process-wide and its API is not thread safe (nvsdk_ngx.h).
// All THIEF FG entry points and the intercepted game Init/DLSS calls share
// this lock. Always acquire it before the FG capability or SR feature lock.
// Recursive because the SDK frontend re-enters our driver Init hooks.
inline std::recursive_mutex& ngxRuntimeMutex(){
 static auto* mutex=new std::recursive_mutex;
 return *mutex; // NGX callbacks/features may outlive normal static teardown.
}
using NgxRuntimeLock=std::lock_guard<std::recursive_mutex>;
}
