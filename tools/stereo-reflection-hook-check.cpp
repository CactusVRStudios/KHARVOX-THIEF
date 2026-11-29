#include "stereo_reflection_fallback.hpp"

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <limits>
void logf(const char*,...){}
namespace {
NativeTemporalSample current{};
bool activeEye{};
constexpr uintptr_t parameters=0x12345678;
unsigned checks{};
void need(bool value,const char* why){++checks;if(!value)throw std::runtime_error(why);}
std::array<float,60> nativeConstants(){
 std::array<float,60> c{};c[15]=1;c[36]=-1.1f;c[37]=1.2f;c[42]=.13f;c[43]=.2f;
 c[56]=1448;c[57]=1559;c[58]=1/c[56];c[59]=1/c[57];
 const uint32_t steps=8;memcpy(&c[47],&steps,4);return c;
}
void checkPass(bool active,bool cinema,bool baseline,unsigned eye,bool expected){
 activeEye=active;current={};current.frame=42;current.epoch=3;current.eye=eye;current.cinema=cinema;current.baseline=baseline;
 auto data=nativeConstants(),before=data;
 safetyhook::Context context{};context.rbp=parameters;context.rax=context.rbx=reinterpret_cast<uintptr_t>(data.data());
 thief::StereoReflectionFallback::constants(context);
 need(data[43]==(expected?-1:before[43]),"production hook routes world/cinema eyes consistently and excludes mono/baseline");
 for(unsigned i=0;i<data.size();++i)if(i!=43)need(data[i]==before[i],"only SSR hit acceptance changed; matrices/material/light fields retained");
}
}
bool nativeEyeTemporalSample(uintptr_t params,NativeTemporalSample& out){
 if(!activeEye||params!=parameters)return false;out=current;return true;
}
int main(){try{
 // Exercise the production hook itself: the former early cinema return would
 // fail these cases even with an otherwise-correct pure constants helper.
 for(unsigned eye:{0u,1u}){
  checkPass(true,false,false,eye,true);
  checkPass(true,true,false,eye,true);
  checkPass(false,true,false,eye,false);
  checkPass(false,false,false,eye,false);
  checkPass(true,true,true,eye,false);
  checkPass(true,false,true,eye,false);
 }
 checkPass(true,true,false,2,false);
 // TLL places the texture dimensions four floats earlier.
 activeEye=true;current={};current.eye=1;
 const auto full=nativeConstants();
 std::array<float,56> legacyConstants{};std::copy_n(full.begin(),48,legacyConstants.begin());
 std::copy_n(full.begin()+56,4,legacyConstants.begin()+52);
 const auto original=legacyConstants;
 safetyhook::Context legacy{};legacy.r14=parameters;legacy.rax=legacy.rbx=reinterpret_cast<uintptr_t>(legacyConstants.data());
 thief::StereoReflectionFallback::apply<56>(legacy,legacy.r14);
 need(legacyConstants[43]==-1,"TLL reflection accepts the smaller native constant allocation");
 legacyConstants[43]=original[43];need(legacyConstants==original,"TLL preserves every other reflection constant");

 activeEye=true;current={};current.cinema=true;
 auto data=nativeConstants(),before=data;
 safetyhook::Context context{};context.rbp=parameters;context.rbx=reinterpret_cast<uintptr_t>(data.data());context.rax=context.rbx+4;
 thief::StereoReflectionFallback::constants(context);need(data==before,"unconfirmed fresh allocation rejected");
 context.rax=context.rbx;context.rbp=parameters+8;
 thief::StereoReflectionFallback::constants(context);need(data==before,"other render parameters rejected");
 context.rbp=parameters;data[36]=std::numeric_limits<float>::quiet_NaN();before=data;
 thief::StereoReflectionFallback::constants(context);need(!memcmp(data.data(),before.data(),sizeof(data)),"invalid shader constants never partially modified");
 std::printf("PASS %u production reflection hook checks: both cinema/world eyes, mono/baseline exclusions and native allocation guards\n",checks);return 0;
}catch(const std::exception& e){std::printf("FAIL %s\n",e.what());return 1;}}
