#include "gameplay_observer.hpp"
#include "scene_state.hpp"
#include "common/quat.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <mutex>
#include <cstdio>
#include <string>
namespace thief {
namespace {
uintptr_t base(){return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}
uintptr_t ptr(uintptr_t address){uintptr_t p{};readField(address,p);return p;}
uintptr_t processHandle(uintptr_t address,uint32_t& generation){
 uintptr_t node{},object{};uint32_t check{};
 if(!readField(address,node)||!readField(address+8,generation)||!node||!generation||!readField(node+8,object)||!readField(object+0xbc,check)||check!=generation)return 0;
 return object;
}
void typeName(uintptr_t object,char (&out)[80]){
 const auto vt=ptr(object),b=base();if(vt<b||vt>b+0x3500000)return;
 const auto col=ptr(vt-8);uint32_t fields[6]{};
 if(!readMemory(col,fields,sizeof(fields))||fields[0]!=1||col!=b+fields[5]||fields[3]>0x3800000)return;
 readMemory(b+fields[3]+16,out,sizeof(out)-1);out[79]=0;
}
bool locatorPosition(uintptr_t locator,float (&out)[3],float (&rotation)[4],bool& rotationValid,NativeParentSample* carrier=nullptr){
 // Locator::GetPoint RVA144430: parent handle then cached parent/local poses.
 std::array<unsigned char,0x50> loc{};if(!readMemory(locator,loc.data(),loc.size()))return false;
 uint32_t index{},generation{};memcpy(&index,loc.data()+8,4);memcpy(&generation,loc.data()+12,4);
 float parent[8]{},local[4]{};memcpy(parent,loc.data()+0x10,sizeof(parent));memcpy(local,loc.data()+0x30,sizeof(local));
 uintptr_t liveParent{};
 if(index<0x100000){const auto p=ptr(base()+gameRva(0x36d4080,0x386fd00)+index*8);uint32_t check{};
  if(p&&readField(p+0x50,check)&&check==generation){
   if(!readMemory(p,parent,sizeof(parent)))return false;
   liveParent=p;
  }}
 for(float v:parent)if(!std::isfinite(v))return false;
 for(unsigned i=0;i<3;++i)if(!std::isfinite(local[i])||fabsf(local[i])>1e6f)return false;
 circlevr::Quat q{parent[4],parent[5],parent[6],parent[7]};
 const float norm=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;if(norm<.9f||norm>1.1f)return false;
 auto p=circlevr::rotate(q,{local[0],local[1],local[2]});
 out[0]=parent[0]+p.x;out[1]=parent[1]+p.y;out[2]=parent[2]+p.z;
 // Locator::GetWorldRotation RVA16dae0 composes parent(+20) with local(+40).
 // Use the same validated parent snapshot as position; no lazy native call.
 circlevr::Quat localRotation;memcpy(&localRotation,loc.data()+0x40,sizeof(localRotation));
 const auto& l=localRotation;const float n=l.x*l.x+l.y*l.y+l.z*l.z+l.w*l.w;
 rotationValid=std::isfinite(n)&&n>.9f&&n<1.1f;
 if(rotationValid){const auto world=circlevr::normalize(q*localRotation);memcpy(rotation,&world,sizeof(world));}
 if(carrier&&liveParent){
  uint64_t binding{};uint32_t check{};
  const uint64_t expected=(uint64_t(generation)<<32)|index;
  if(!readField(locator+8,binding)||binding!=expected||!readField(liveParent+0x50,check)||check!=generation)return false;
  carrier->binding=binding;memcpy(carrier->position,parent,12);memcpy(carrier->rotation,parent+4,16);
  memcpy(carrier->local,local,12);carrier->valid=true;
 }
 return true;
}
enum Probe {PostAnim,PostBlend,AimReticle,ArmIK,WeaponIK,Fire,JointRead,Count};
const char* names[]{"post-anim","post-blend","aim-reticle","arm-ik","weapon-ik","fire","joint-cache"};
std::array<std::atomic<uint64_t>,Count> calls{};
std::array<safetyhook::MidHook,Count>* hooks{};
std::atomic<uintptr_t> observedPlayer{};
void dump(const char* tag,unsigned n,uintptr_t address,size_t size){
 std::array<unsigned char,0x800> bytes{};if(size>bytes.size()||!readMemory(address,bytes.data(),size))return;
 wchar_t path[32768]{};if(!GetEnvironmentVariableW(L"THIEF_LOG",path,32768))return;
 std::wstring file=path;file+=L".gameplay-";for(const char* t=tag;*t;++t)file+=wchar_t(*t);file+=L"-"+std::to_wstring(n)+L".bin";
 FILE* f{};if(!_wfopen_s(&f,file.c_str(),L"wb")){fwrite(bytes.data(),1,size,f);fclose(f);}
}
void event(Probe id,safetyhook::Context& c){
 const auto player=observedPlayer.load(std::memory_order_relaxed);if(!player)return;
 uintptr_t owner{};
 if(id==PostAnim||id==PostBlend)owner=c.rcx;
 else if(id==AimReticle||id==Fire)owner=ptr(c.rcx+0x108);
 else owner=c.rdx;
 if(owner!=player)return;
 const auto n=++calls[id];
 if(n<=3){logf("gameplay hook=%s count=%llu this=%p rdx=%p r8=%p thread=%lu",names[id],n,(void*)c.rcx,(void*)c.rdx,(void*)c.r8,GetCurrentThreadId());
  if(id==AimReticle)dump("aim-locator",unsigned(n),c.r8,0x50);
  if(id==ArmIK)dump("arm-ik",unsigned(n),c.rcx,0x180);
  if(id==WeaponIK)dump("weapon-ik",unsigned(n),c.rcx,0x180);
  if(id==Fire)dump("fire-args",unsigned(n),c.rdx,0x180);
 }
}
void postAnim(safetyhook::Context& c){event(PostAnim,c);}
void postBlend(safetyhook::Context& c){event(PostBlend,c);}
void aimReticle(safetyhook::Context& c){event(AimReticle,c);}
void armIK(safetyhook::Context& c){event(ArmIK,c);}
void weaponIK(safetyhook::Context& c){event(WeaponIK,c);}
void fire(safetyhook::Context& c){event(Fire,c);}
void jointRead(safetyhook::Context& c){
 // Mid-hook after native GetJointCache locator evaluation (RVA159c596).
 // RBX = AnimData+0x30, RDI = index, RAX = native evaluated world locator.
 // Never call the lazy evaluator ourselves, and never retain its pointer.
 const auto player=observedPlayer.load(std::memory_order_relaxed);
 if(!player||ptr(player+0x1a8)+0x30!=c.rbx||c.rdi>=1024)return;
 const auto skeleton=ptr(c.rbx-0x30+0x18);uint32_t count{},hash{};
 if(!readField(skeleton+0x38,count)||c.rdi>=count||!readField(ptr(skeleton+0x58)+c.rdi*16,hash))return;
 const char* joint=nullptr;
 switch(hash){case 0xdd9b8d86:joint="neck";break;case 0x756e4e81:joint="l_shoulder";break;case 0x43cd3726:joint="r_shoulder";break;case 0x57f325c7:joint="l_wrist";break;case 0x658ac43c:joint="r_wrist";break;case 0xa7479ec2:joint="l_hand_prop_attachment";break;case 0x05fc3888:joint="r_hand_prop_attachment";break;default:return;}
 ++calls[JointRead];static std::array<std::atomic<unsigned>,1024> samples{};
 if(samples[c.rdi].fetch_add(1)>=2)return;
 float pose[8]{};if(!readMemory(c.rax,pose,sizeof(pose)))return;
 logf("gameplay native-joint name=%s index=%llu cache=%p pose=(%.4f %.4f %.4f) quaternion=(%.4f %.4f %.4f %.4f)",joint,c.rdi,(void*)c.rbx,pose[0],pose[1],pose[2],pose[4],pose[5],pose[6],pose[7]);
}
}
NativePlayerSample observeNativePlayer(){
 return observeNativePlayer(observeScene().manager);
}
NativePlayerSample observeNativePlayer(uintptr_t manager,bool detailed){
 NativePlayerSample s;if(!manager)return s;s.handle=ptr(manager+0x3c0);
 s.player=processHandle(manager+0x3c0,s.generation);
 if(!s.player||ptr(s.player)!=base()+gameRva(0x28fd958,0x2a4bfe8))return {};
 if(detailed&&!lostLegacy()){s.aim=ptr(s.player+0x1b30);s.weapon=ptr(s.player+0x1b28);s.fire=ptr(s.player+0x1b38);
 s.hands=ptr(s.player+0x1b68);s.climbing=ptr(s.player+0x1b40);s.boat=ptr(s.player+0x1d68);s.drive=ptr(s.player+0x1d88);
 s.cover=ptr(s.player+0x1b58);s.crouch=ptr(s.player+0x1d30);s.melee=ptr(s.player+0x1d00);
 s.anim=ptr(s.player+0x1a8);s.joints=ptr(s.player+0x40a0);
 typeName(ptr(s.player+0x3c50),s.moveMode);}
 if(lostLegacy()){
  if(detailed){
   const auto weapon=ptr(s.player+0x1d88),aim=ptr(s.player+0x1d90),fire=ptr(s.player+0x1d98);
   if(weapon&&ptr(weapon)==base()+0x2a47f90&&ptr(weapon+0x108)==s.player)s.weapon=weapon;
   if(aim&&ptr(aim)==base()+0x2a0b1f8&&ptr(aim+0x108)==s.player)s.aim=aim;
   if(fire&&ptr(fire)==base()+0x2a23568&&ptr(fire+0x108)==s.player)s.fire=fire;
  }
  const auto current=ptr(s.player+0x4a70);
  if(current&&ptr(current+8)==s.player){
   typeName(current,s.state);
   if(ptr(s.player+0x4a70)!=current)s.state[0]=0;
  }
  if(detailed){s.anim=ptr(s.player+0x1a8);typeName(ptr(s.player+0x3eb0),s.moveMode);}
 }else typeName(ptr(s.player+0x4740),s.state);
 s.rootValid=locatorPosition(s.player+0x100,s.root,s.rootRotation,s.rootRotationValid,&s.parent);
 s.body=classifyNativeBody(s.state);
 uint32_t check{};if(processHandle(manager+0x3c0,check)!=s.player||check!=s.generation||ptr(manager+0x3c0)!=s.handle)return {};
 return s;
}
bool readClimbContact(const NativePlayerSample& p,ClimbContactSample& out){
 // PlayerEdgeController::GetReference (1275e20) consumes these two native
 // Locators through144430/159a320. +170 is LOCAL translation, not a world
 // point: resolve both live parent handles, including moving attachments.
 // Do not use this controller's stale contact cache in rope/flight states.
 if(!p.rootValid||(strcmp(p.state,".?AVEdge@Player@@")&&strcmp(p.state,".?AVOverHeadSwing@Player@@")))return false;
 const auto edge=ptr(p.player+gameRva(0x1b40,0x1da0));
 if(!edge||ptr(edge)!=base()+gameRva(0x2924980,0x2a73b90)||ptr(edge+0x108)!=p.player)return false;
 uint64_t first{},second{};
 if(!readField(edge+0x148,first)||!readField(edge+0x198,second)||first!=second)return false;
 float a[3]{},b[3]{},otherRotation[4]{};bool validA{},validB{};
 if(!locatorPosition(edge+0x140,a,out.rotation,validA)||!locatorPosition(edge+0x190,b,otherRotation,validB)||!validA||!validB)return false;
 const circlevr::Vec3 left{a[0],a[1],a[2]},right{b[0],b[1],b[2]},root{p.root[0],p.root[1],p.root[2]};
 const auto center=(left+right)*.5f;
 if(circlevr::length(left-right)>2.f||circlevr::length(center-root)>3.f)return false;
 // Reject a parent replacement during the snapshot; no native evaluator.
 if(ptr(edge+0x148)!=first||ptr(edge+0x198)!=second)return false;
 memcpy(out.position,&center,sizeof(out.position));out.attachment=first;out.halfSpan=circlevr::length(left-right)*.5f;return true;
}
bool flatGameplayProbeEnabled(){static bool enabled=[] {wchar_t v[2]{};GetEnvironmentVariableW(L"THIEF_GAMEPLAY_PROBE",v,2);return v[0]==L'1';}();return enabled;}
void installGameplayProbe(){
 if(!flatGameplayProbeEnabled())return;static std::once_flag once;
 std::call_once(once,[]{
  struct Target {uintptr_t rva;const char* bytes;size_t n;void(*callback)(safetyhook::Context&);};
  const Target targets[]{
   {0x10592f0,"\x48\x8b\xc4\x55\x41\x54\x41\x55",8,postAnim},
   {0x105b410,"\x48\x8b\xc4\x57\x48\x81\xec\xc0\x04\x00\x00",11,postBlend},
   {0xc314d0,"\x4c\x8b\xdc\x49\x89\x5b\x18",7,aimReticle},
   {0xc014e0,"\x4c\x8b\xdc\x41\x54\x41\x56",7,armIK},
   {0x1009f60,"\x48\x89\x5c\x24\x08\x57\x48\x83\xec\x20",10,weaponIK},
   {0xd9ed70,"\x40\x55\x56\x57\x41\x54\x41\x55",8,fire},
   {0x159c596,"\x48\x8b\x5c\x24\x30\x48\x83\xc4\x20",9,jointRead}};
  hooks=new std::array<safetyhook::MidHook,Count>();
  for(unsigned i=0;i<Count;++i){unsigned char actual[16]{};const auto& t=targets[i];
   if(!readMemory(base()+t.rva,actual,t.n)||memcmp(actual,t.bytes,t.n)){logf("gameplay hook %s rejected: signature mismatch",names[i]);continue;}
   (*hooks)[i]=safetyhook::create_mid((void*)(base()+t.rva),t.callback);
   logf("gameplay hook %s installed=%d rva=%llx; observation only",names[i],bool((*hooks)[i]),t.rva);
  }
 });
}
void pollGameplayProbe(){
 if(!flatGameplayProbeEnabled())return;static uint64_t next{},lastPrint{};static uintptr_t last{};static std::string state,camera;
 const auto now=GetTickCount64();if(now<next)return;next=now+250;
 const auto s=observeNativePlayer();observedPlayer.store(s.player,std::memory_order_relaxed);const auto scene=observeScene();
 if(now-lastPrint<5000&&s.player==last&&state==s.state&&camera==scene.name)return;
 lastPrint=now;last=s.player;state=s.state;camera=scene.name;
 logf("gameplay context=%s cover=%p crouch=%p melee=%p; diagnostic only",bodyContextName(s.body),(void*)s.cover,(void*)s.crouch,(void*)s.melee);
 logf("gameplay player=%p generation=%u state=%s mode=%s camera=%s dt=%.4f rootValid=%d root=(%.3f %.3f %.3f) aim=%p weapon=%p fire=%p anim=%p joints=%p hooks=%llu/%llu/%llu/%llu/%llu/%llu",(void*)s.player,s.generation,s.state,s.moveMode,scene.name,scene.dt,s.rootValid,s.root[0],s.root[1],s.root[2],(void*)s.aim,(void*)s.weapon,(void*)s.fire,(void*)s.anim,(void*)s.joints,calls[0].load(),calls[1].load(),calls[2].load(),calls[3].load(),calls[4].load(),calls[5].load());
}
}
