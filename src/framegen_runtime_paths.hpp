#pragma once
#include <nvsdk_ngx_defs.h>
#include <array>
#include <cwchar>
namespace thief {
// Call-local path overlay. The game keeps priority, logging and internal data;
// older NGX callers expose only the fields belonging to their API version.
struct FramegenRuntimePaths {
 NVSDK_NGX_FeatureCommonInfo copy{};
 std::array<const wchar_t*,65> paths{};
 const NVSDK_NGX_FeatureCommonInfo* append(const NVSDK_NGX_FeatureCommonInfo* source,
     NVSDK_NGX_Version version,const wchar_t* directory){
  if(!directory||!*directory||version>NVSDK_NGX_Version_API)return source;
  const unsigned count=source?source->PathListInfo.Length:0;
  if(count>64||(count&& !source->PathListInfo.Path))return source;
  for(unsigned i=0;i<count;++i){
   paths[i]=source->PathListInfo.Path[i];
   if(paths[i]&&!_wcsicmp(paths[i],directory))return source;
  }
  if(source){
   if(version>=0x13)copy.InternalData=source->InternalData;
   if(version>=0x14)copy.LoggingInfo=source->LoggingInfo;
  }
  paths[count]=directory;copy.PathListInfo={paths.data(),count+1};
  return &copy;
 }
};
}
