#pragma once
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include "diagnostic_input.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <cmath>

namespace thief {
// Opt-in attribution test. The native shadow maps, light list, visibility and
// geometry remain intact. Change only the freshly allocated deferred CBV.
struct ColumnReflectionComparison {
 inline static std::atomic<bool> neutral{};
 inline static std::atomic<unsigned> reports[2]{};
 static void constants(safetyhook::Context& c){
  uintptr_t params{},camera{};NativeTemporalSample sample{};
  if(!readField(c.rbp-0x60,params)||!nativeEyeTemporalSample(params,sample)||sample.eye>1||
     !readField(params+0x108b0,camera)||!camera)return;
  // Poll once per stereo pair, so both eyes always use the same choice.
  if(sample.eye==0){
   static bool down{};const bool pressed=debugHotkeyDown(VK_F12);
   if(pressed&&!down&&diagnosticGameFocused()){
    const bool next=!neutral.load();neutral.store(next);
    logf("column reflection comparison: reflected-light contribution %s; ALL SHADOWS RETAINED; F12 toggles",next?"neutralized":"native");
   }
   down=pressed;
  }
  if(!neutral.load())return;
  // CS deferred cb0 byte540=m_iblScale (used for the reflected-light term).
  // 18ea7b0 has just copied the native source into this draw's upload.
  float original{},source{};std::array<float,4> eye{},uploaded{};
  if(!readField(c.rbx+540,original)||!readField(c.r13+540,source)||
     original!=source||!std::isfinite(original)||original<0||original>16||
     !readField(camera+0x380,eye)||!readField(c.rbx+16,uploaded)||eye!=uploaded)return;
  const float zero=0;memcpy(reinterpret_cast<void*>(c.rbx+540),&zero,4);
  if(reports[sample.eye].fetch_add(1)<2)
   logf("column reflection comparison applied frame=%llu eye=%u reflectionScale=%.3f->0; native direct lighting and shadows unchanged",sample.frame,sample.eye,original);
 }
 static void install(uintptr_t base){
  wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_COLUMN_REFLECTION_COMPARE",flag,2);if(flag[0]!=L'1')return;
  const std::array<unsigned char,5> expected{0xe8,0x63,0x4d,0,0};std::array<unsigned char,5> code{};
  if(!readField(base+0x18e5a48,code)||code!=expected){logf("column reflection comparison refused: upload signature");return;}
  auto* h=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x18e5a4d),constants));
  logf("column reflection comparison installed=%d; F12 toggles reflected-light term only; all native shadows retained",bool(*h));
 }
};
}
