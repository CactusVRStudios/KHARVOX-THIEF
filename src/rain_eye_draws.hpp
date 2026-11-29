#pragma once
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include "native_eye_camera.hpp"
#include <safetyhook.hpp>
#include <array>
#include <mutex>

namespace thief {
// RainMgr also draws camera-volume specks below water. Unlike ParticleRenderer,
// its render-list builder consumes RainUnit::drawPending (+0xf). SetupRain sets
// this once per simulation frame, so an unmodified second eye gets no draw.
class RainEyeDraws {
 struct EyeHistory {
  uint64_t frame{},epoch{};uintptr_t drawable{};
  std::array<float,16> view{},previousView{};
  std::array<float,4> position{},previousPosition{};
 };
 struct Unit {
  uint64_t frame{};uintptr_t drawable{};unsigned eyes{};bool pending{};
  unsigned reports{},drawReports[2]{},viewReports[2]{};
  std::array<EyeHistory,2> history{};
 };
 inline static std::array<Unit,2> units{};
 inline static std::mutex mutex;
 static void constants(safetyhook::Context& c){
  uint64_t frame{};unsigned eye{};if(!nativeEyeProfilingTag(frame,eye))return;
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  const auto start=base+gameRva(0x6428f80,0x65d4500);
  // 158f44f: RainUnit::Update has just populated its fresh 0x920-byte
  // constant allocation. This runs before the native GPU upload/VS dispatch.
  if(c.rdi<start||(c.rdi-start)%0x1280||(c.rdi-start)/0x1280>=units.size())return;
  const unsigned index=unsigned((c.rdi-start)/0x1280);
  uintptr_t drawable{},vtable{},buffer{},camera{};
  if(!readField(c.rdi+0x1210,drawable)||!readField(drawable,vtable)||vtable!=base+gameRva(0x2975db0,0x2ac99b8)||
     !readField(drawable+0x20,buffer))return;
  const auto params=reinterpret_cast<uintptr_t(*)()>(base+gameRva(0x1520fc0,0x160c120))();
  NativeTemporalSample sample{};NativeCameraBlock view{};
  if(!nativeEyeTemporalSample(params,sample)||sample.frame!=frame||sample.eye!=eye||
     !readField(params+gameRva(0x108b0,0x10910),camera)||!readMemory(camera,view.bytes.data(),view.bytes.size()))return;
  std::array<float,16> world{},worldToView{},vp{},preparedVp{},originalVp{},projection{};
  memcpy(world.data(),view.bytes.data(),64);memcpy(worldToView.data(),view.bytes.data()+0x40,64);
  memcpy(vp.data(),view.bytes.data()+0x290,64);memcpy(projection.data(),view.bytes.data()+0x250,64);
  if(!readField(c.rdi+0x220,preparedVp)||!readField(buffer+0xf0,originalVp)||preparedVp!=originalVp)return;
  for(unsigned i=0;i<16;++i)if(!std::isfinite(world[i])||!std::isfinite(worldToView[i])||
    !std::isfinite(vp[i])||!std::isfinite(originalVp[i]))return;
  if(projection[0]>=0||projection[5]<=0||std::abs(projection[11]-1)>.0001f)return;
  std::array<float,4> position{world[12],world[13],world[14],0};
  // The native Rain builder uses NEGATED camera forward/right. Keep this
  // convention: the shader crosses them to construct its billboard up axis.
  const std::array<float,4> direction{-world[8],-world[9],-world[10],0};
  const std::array<float,4> right{-world[0],-world[1],-world[2],0};
  std::array<float,16> shaderVp{};float delta{};
  for(unsigned row=0;row<4;++row)for(unsigned col=0;col<4;++col){
   const auto i=row*4+col;shaderVp[i]=vp[col*4+row];delta=std::max(delta,std::abs(shaderVp[i]-originalVp[i]));
  }
  std::lock_guard lock(mutex);auto& saved=units[index];auto& history=saved.history[eye];
  if(history.frame!=frame||history.epoch!=sample.epoch||history.drawable!=drawable){
   const bool continuous=sample.previousViewValid&&history.frame&&history.frame<frame&&
    history.epoch==sample.epoch&&history.drawable==drawable;
   history.previousView=continuous?history.view:worldToView;
   history.previousPosition=continuous?history.position:position;
   history.view=worldToView;history.position=position;history.frame=frame;
   history.epoch=sample.epoch;history.drawable=drawable;
  }
  // Verified layout from the game's actual Vs_Rain shader. World-space
  // particles require the absolute VP, not the floating-origin mesh VP.
  // Leave time, random seeds, cells, m_mWorld and lighting unchanged.
  auto* out=reinterpret_cast<unsigned char*>(buffer);
  memcpy(out+0xb0,position.data(),16);memcpy(out+0xc0,history.previousPosition.data(),16);
  memcpy(out+0xd0,direction.data(),16);memcpy(out+0xe0,right.data(),16);
  memcpy(out+0xf0,shaderVp.data(),64);memcpy(out+0x170,world.data(),64);
  memcpy(out+0x1b0,history.previousView.data(),64);memcpy(out+0x1f0,worldToView.data(),64);
  if(++saved.viewReports[eye]<=4||saved.viewReports[eye]%1800==0)
   logf("rain stereo view refreshed frame=%llu eye=%u unit=%u vpDelta=%.6f position=(%.6f %.6f %.6f) buffer=%p; absolute eye VP, native billboard axes, per-eye previous view",
    frame,eye,index,delta,position[0],position[1],position[2],(void*)buffer);
 }
 static void prepare(safetyhook::Context& c){
  uint64_t frame{};unsigned eye{};
  if(!nativeEyeProfilingTag(frame,eye))return;
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  const auto start=base+gameRva(0x6428f80,0x65d4500);
  // Active inlined builder in 1775c20: RBX = RainUnit+0xf. The standalone
  // 158e9f0 has no callers in this executable and must not be used as a hook.
  if(c.rbx<start+0xf)return;
  const auto offset=c.rbx-(start+0xf);
  if(offset%0x1280||offset/0x1280>=units.size())return;
  const unsigned index=unsigned(offset/0x1280);
  const auto unit=c.rbx-0xf;
  unsigned char pending{};uintptr_t drawable{},vtable{};uint32_t id{};
  if(!readField(unit,id)||id!=index||!readField(unit+0xf,pending)||pending>1||
     !readField(unit+0x1210,drawable)||!drawable||!readField(drawable,vtable)||vtable!=base+gameRva(0x2975db0,0x2ac99b8))return;
  std::lock_guard lock(mutex);auto& saved=units[index];const unsigned bit=1u<<eye;
  if(saved.frame!=frame||saved.drawable!=drawable){
   saved.frame=frame;saved.drawable=drawable;saved.eyes=bit;saved.pending=pending!=0;return;
  }
  if(saved.eyes&bit)return;
  saved.eyes|=bit;
  if(!saved.pending||pending)return;
  // Re-enable only draw-list construction for the matching prepared pair.
  // 158ead0 uploads existing RainUnit geometry/constants into fresh frame-owned
  // allocations; the simulation job (158e3e0 -> 1a0f110) is NOT rerun.
  *reinterpret_cast<unsigned char*>(unit+0xf)=1;
  if(++saved.reports<=4||saved.reports%1800==0)
   logf("rain stereo draw rearmed frame=%llu eye=%u unit=%u originalPending=%u; same simulation, native per-eye uploads",frame,eye,index,pending);
 }
 // At this instruction ECX is the local shader permutation, NOT a unit
 // index. Type 2 stretches flakes in screen space using camera motion;
 // type 1 constructs their motion in world space and still uses the eye VP.
 static void stereoSnowShader(safetyhook::Context& c){
  if(c.rcx!=2)return;
  uint64_t frame{};unsigned eye{};
  if(!nativeEyeProfilingTag(frame,eye))return;
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  uintptr_t vt{};if(!readField(c.r13,vt)||vt!=base+gameRva(0x2975db0,0x2ac99b8))return;
  const auto params=reinterpret_cast<uintptr_t(*)()>(base+gameRva(0x1520fc0,0x160c120))();
  NativeTemporalSample sample{};
  if(nativeEyeTemporalSample(params,sample)&&sample.frame==frame&&sample.eye==eye&&!sample.cinema)c.rcx=1;
 }
 static void draw(safetyhook::Context& c){
  uint64_t frame{};unsigned eye{};if(!nativeEyeProfilingTag(frame,eye))return;
  // 1590f81: immediately before the actual indexed/instanced draw, RSI=this.
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  uintptr_t vtable{};uint32_t index{},count{};
  if(!readField(c.rsi,vtable)||vtable!=base+gameRva(0x2975db0,0x2ac99b8)||!readField(c.rsi+8,index)||index>=2||
     !readField(c.rsi+0xc,count)||count>3000)return;
  std::lock_guard lock(mutex);auto& saved=units[index];
  if(++saved.drawReports[eye]>4&&saved.drawReports[eye]%1800!=0)return;
  uintptr_t cpu{};uint64_t hash=14695981039346656037ull;
  std::array<unsigned char,64*32> sample{};
  const auto bytes=std::min(size_t(count)*64,sample.size());
  bool read=readField(c.rsi+0x30,cpu)&&readMemory(cpu,sample.data(),bytes);
  // Only 56 bytes are initialized in each native 64-byte cell; padding is
  // not simulation state and differs between otherwise identical uploads.
  if(read)for(size_t i=0;i<bytes;++i)if(i%64<56)hash=(hash^sample[i])*1099511628211ull;
  logf("rain stereo native draw frame=%llu eye=%u unit=%u instances=%u indices=%u sampleBytes=%zu sampleRead=%d sampleHash=%016llx drawable=%p",
   frame,eye,index,unsigned(c.r8),unsigned(c.rdx),bytes,read,hash,(void*)c.rsi);
 }
public:
 static void install(uintptr_t base){
  const std::array<unsigned char,8> gate{0x80,0x3b,0,0x74,0x72,0xc6,0x03,0};
  const auto drawSite=lostLegacy()?std::array<unsigned char,9>{0xe8,0xa,0xf4,0x1,0x0,0x33,0xc0,0x4c,0x89}:std::array<unsigned char,9>{0xe8,0xda,0xf3,0x01,0,0x33,0xc0,0x4c,0x89};
  const std::array<unsigned char,9> constantSite{0xc5,0xf8,0x28,0xbc,0x24,0x90,0x09,0,0};
  std::array<unsigned char,8> a{};std::array<unsigned char,9> b{},d{};
  if(!readMemory(base+gameRva(0x1776471,0x186d0f1),a.data(),a.size())||a!=gate||
     !readMemory(base+gameRva(0x1590f81,0x167c821),b.data(),b.size())||b!=drawSite||
     !readMemory(base+gameRva(0x158f44f,0x167acef),d.data(),d.size())||d!=constantSite){logf("rain stereo hooks refused: native signatures");return;}
  // Check the dispatch (2 -> 2D with camera motion, 1 -> 3D without)
  // independently: an unknown selector must not disable the ordinary eye fixes.
  const std::array<unsigned char,30> selector{0x41,0x8b,0x4d,0x08,0x85,0xc9,0x0f,0x84,0xde,0x01,0,0,0x83,0xe9,1,0x0f,0x84,0x42,1,0,0,0x83,0xe9,1,0x0f,0x84,0x9a,0,0,0};
  decltype(selector)::value_type bytes[selector.size()]{};
  if(readMemory(base+gameRva(0x15902f0,0x167bb90),bytes,sizeof(bytes))&&!memcmp(bytes,selector.data(),sizeof(bytes))){
   auto* snow=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x15902f4,0x167bb94)),stereoSnowShader));
   logf("VR world-space snowfall shader installed=%d",bool(*snow));
  }
  auto* views=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x158f44f,0x167acef)),constants));
  auto* audit=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x1590f81,0x167c821)),draw));
  auto* rearm=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x1776471,0x186d0f1)),prepare));
  logf("rain stereo draw hooks installed=%d audit=%d views=%d; paired draw eligibility and private eye constants, simulation unchanged",bool(*rearm),bool(*audit),bool(*views));
 }
};
}
