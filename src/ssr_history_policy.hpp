#pragma once
#include <cstdint>

namespace thief {
struct SsrHistoryKey {
 uint64_t epoch{},source{},width{};
 uint32_t height{},format{};
 friend bool operator==(const SsrHistoryKey&,const SsrHistoryKey&)=default;
};
struct SsrHistoryStamp {
 SsrHistoryKey key{};
 uint64_t frame{};
 unsigned eye{};
 bool verified{};
 bool reusable(unsigned nextEye,uint64_t nextFrame,const SsrHistoryKey& nextKey,bool previousViewValid)const {
  return verified&&previousViewValid&&nextEye<2&&eye==nextEye&&frame<UINT64_MAX&&
   frame+1==nextFrame&&key==nextKey;
 }
};
}
