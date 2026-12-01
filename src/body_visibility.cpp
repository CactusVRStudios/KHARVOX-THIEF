#include "body_visibility.hpp"
#include "self_visibility_props.hpp"
#include "body_visibility_policy.hpp"
#include "native_reload_part.hpp"
#include "alpha_settings.hpp"
#include "scene_state.hpp"
#include "native_identity.hpp"
#include "common/pose.hpp"
#include <safetyhook.hpp>
#include <d3d12.h>
#include <wrl/client.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <functional>
#include <cstring>

namespace thief {namespace {
using Microsoft::WRL::ComPtr;
using circlevr::Pose;
using circlevr::Vec3;
struct Local {float scale[4];circlevr::Quat rotation;Vec3 position;float padding;};
struct Tree {uint32_t flags;int parent,child,sibling;};
struct Part {
 uintptr_t instance{},mesh{},descriptor{};
 uintptr_t records{},slot{},drawable{};
 std::array<unsigned char,0xb0> signature{};
 std::vector<uint16_t> indices;
 unsigned originalCount{};bool supported{};
 std::mutex mutex;ComPtr<ID3D12Resource> buffer;ComPtr<ID3D12Device> device;D3D12_INDEX_BUFFER_VIEW view{};
};
struct Profile {
 uintptr_t handle{},mesh{},skeleton{},asset{};uint32_t generation{};
 uint64_t retryAfter{};
 BodyVisibilityRegion region;
 std::unordered_map<uintptr_t,std::shared_ptr<Part>> parts;
 std::unordered_set<uintptr_t> handDrawables;
 std::vector<uintptr_t> layout;
};
std::atomic<std::shared_ptr<const Profile>> profile;
std::mutex preparationMutex;
std::shared_ptr<const Profile> prepared;
uintptr_t imageBase{};bool installed{};
struct BodyMeshLayout {uintptr_t count,descriptor,owner,table,parts,batchCaller;};
constexpr BodyMeshLayout u4Body{0,0x3e0,0x3e8,0x188,0x1c0,0x1787314};
constexpr BodyMeshLayout tllBody{0xa4,0x3d8,0x3e0,0x190,0x188,0x187decc};
BodyMeshLayout bodyLayout=u4Body;
// Never reclaim a buffer while an already recorded eye can still reference
// it. Bounded process-lifetime retirement avoids per-draw fences/waits.
std::mutex resourcesMutex;
std::vector<ComPtr<ID3D12Resource>> resources;
size_t resourceBytes{};
constexpr size_t resourceBudget=64*1024*1024;

bool regionFor(uintptr_t skeleton,uintptr_t asset,BodyVisibilityRegion& out){
 uint32_t count{},section{},treeOffset{},poseOffset{};uint16_t total{},stored{};uintptr_t names{};
 if(!readField(skeleton+0x34,count)||count<32||count>2048||!readField(skeleton+0x58,names)||!names||
    !readField(asset+0x10,total)||total!=count||!readField(asset+0x12,stored)||!stored||stored>total||
    !readField(asset+0x3c,section)||!section||section>0x1000000||
    !readField(asset+section+0x14,treeOffset)||!treeOffset||treeOffset>0x1000000||
    !readField(asset+0x20,poseOffset)||!poseOffset||poseOffset>0x1000000)return false;
 std::vector<Tree> tree(count);std::vector<Local> locals(stored);std::vector<std::array<uint32_t,4>> labels(count);
 if(!readMemory(asset+section+treeOffset,tree.data(),tree.size()*sizeof(Tree))||
    !readMemory(asset+poseOffset,locals.data(),locals.size()*sizeof(Local))||!readMemory(names,labels.data(),count*16))return false;
 std::vector<int> compact(count,-1);unsigned next{};
 for(unsigned i=0;i<count;++i)if(!(tree[i].flags&0x40000000))compact[i]=int(next++);
 if(next!=stored)return false;
 std::vector<Pose> poses(count);std::vector<unsigned char> visited(count);
 std::function<bool(unsigned)> build=[&](unsigned i){
  if(i>=count||compact[i]<0||unsigned(compact[i])>=stored||visited[i]==1)return false;
  if(visited[i]==2)return true;visited[i]=1;
  const auto& p=locals[compact[i]];
  const auto q=p.rotation;const float n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
  if(!std::isfinite(n)||std::abs(n-1)>.01f||!std::isfinite(circlevr::length(p.position))||circlevr::length(p.position)>4)return false;
  for(unsigned k=0;k<3;++k)if(!std::isfinite(p.scale[k])||std::abs(p.scale[k]-1)>.001f)return false;
  poses[i]={q,p.position};const int parent=tree[i].parent;
  if(parent>=0){if(!build(unsigned(parent)))return false;poses[i]=circlevr::compose(poses[parent],poses[i]);}
  visited[i]=2;return true;
 };
 constexpr uint32_t hashes[2][4]={{0x756e4e81,0x56f87b24,0x57f325c7,0x81dc7b7e},{0x43cd3726,0x64819adf,0x658ac43c,0xb42df599}};
 for(unsigned h=0;h<2;++h){Vec3 positions[4]{};unsigned joints[4]{};
  for(unsigned j=0;j<4;++j){unsigned i{};for(;i<count&&labels[i][0]!=hashes[h][j];++i){}if(!build(i))return false;positions[j]=poses[i].position;joints[j]=i;}
  // Same anatomical names on each playable rig, no character/outfit whitelist.
  for(unsigned j=1;j<4;++j)if(tree[joints[j]].parent!=int(joints[j-1]))return false;
  out.arms[h]={positions[0],positions[1],positions[2],positions[3]};
 }
 unsigned hip{};for(;hip<count&&labels[hip][0]!=0x5c11c590;++hip){}
 if(!build(hip))return false;out.pelvis=poses[hip].position;
 return out.valid();
}
template<class T>T field(const std::array<unsigned char,0xb0>& bytes,size_t offset){T t{};memcpy(&t,bytes.data()+offset,sizeof(t));return t;}
std::shared_ptr<Part> makePart(uintptr_t instance,uintptr_t mesh,uintptr_t descriptor,const BodyVisibilityRegion& region){
 auto p=std::make_shared<Part>();p->instance=instance;p->mesh=mesh;p->descriptor=descriptor;
 if(!readMemory(descriptor,p->signature.data(),p->signature.size()))return p;
 const auto vertices=field<uint32_t>(p->signature,0x24),indices=field<uint32_t>(p->signature,0x28),streams=field<uint32_t>(p->signature,0x2c);
 const auto streamTable=field<uintptr_t>(p->signature,0x38),indexData=field<uintptr_t>(p->signature,0x48);
 p->originalCount=indices;
 if(alphaSettings().bodyVisibility==BodyVisibility::HandsOnly){
  const auto material=field<uintptr_t>(p->signature,0x50);uintptr_t name{};char path[384]{};
  if(!material||!readField(material,name)||!name||!readMemory(name,path,sizeof(path))||!memchr(path,0,sizeof(path)))return p;
  if(!handSkinMaterial(path)){p->supported=true;return p;}
  if(!region.valid())return p;
 }
 uint32_t nativeCount{};if(!readField(instance+bodyLayout.count,nativeCount)||nativeCount!=indices||!vertices||vertices>65536||indices>1000000||indices%3||!streams||streams>16||!streamTable||!indexData)return p;
 const auto namePtr=field<uintptr_t>(p->signature,8);char label[384]{};
 if(namePtr&&readMemory(namePtr,label,sizeof(label))&&memchr(label,0,sizeof(label))){
  std::string_view leaf(label);auto pos=leaf.rfind('|');if(pos!=leaf.npos)leaf.remove_prefix(pos+1);
  if(bodyGearBone(leaf)||leaf.starts_with("rope_attachment_fma_lod")){p->supported=true;return p;}
 }
 if(alphaSettings().bodyVisibility==BodyVisibility::FullBody)return p;
 // Native default streams: 24-byte records, format/stride/bytes then
 // attribute declaration and CPU data. POSITION0 float3 is 00 00 0c 06.
 uintptr_t positions{};
 for(unsigned i=0;i<streams;++i){const auto s=streamTable+i*24;uint16_t stride{};uint32_t size{},attribute{};uintptr_t declaration{},data{};
  if(!readField(s+2,stride)||!readField(s+4,size)||!readField(s+8,declaration)||!readField(s+16,data)||!readField(declaration,attribute))return p;
  if(attribute==0x060c0000&&stride==12&&size==vertices*12){if(positions)return p;positions=data;}
 }
 if(!positions)return p;
 std::vector<Vec3> v(vertices);std::vector<uint16_t> in(indices);
 if(!readMemory(positions,v.data(),v.size()*sizeof(Vec3))||!readMemory(indexData,in.data(),in.size()*sizeof(uint16_t)))return p;
 for(auto x:v)if(!std::isfinite(circlevr::length(x))||circlevr::length(x)>8)return p;
 p->supported=selectBodyTriangles(region,alphaSettings().bodyVisibility,v,in,p->indices);
 return p;
}
bool upload(Part& p,ID3D12GraphicsCommandList* list){
 std::lock_guard lock(p.mutex);
 const size_t bytes=p.indices.size()*2;if(!bytes)return false;
 ComPtr<ID3D12Device> device;if(FAILED(list->GetDevice(IID_PPV_ARGS(&device))))return false;
 if(p.buffer&&p.device.Get()==device.Get())return true;
 std::lock_guard resourceLock(resourcesMutex);if(bytes>resourceBudget-resourceBytes)return false;
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
 D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=bytes;desc.Height=1;desc.DepthOrArraySize=1;desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
 ComPtr<ID3D12Resource> buffer;
 if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&buffer))))return false;
 void* mapped{};D3D12_RANGE empty{0,0};if(FAILED(buffer->Map(0,&empty,&mapped)))return false;
 memcpy(mapped,p.indices.data(),bytes);D3D12_RANGE written{0,bytes};buffer->Unmap(0,&written);
 p.view={buffer->GetGPUVirtualAddress(),UINT(bytes),DXGI_FORMAT_R16_UINT};p.buffer=buffer;p.device=device;resources.push_back(buffer);resourceBytes+=bytes;
 return true;
}
void drawOwned(safetyhook::Context& c,uintptr_t submesh,uintptr_t originalView,const char* path){
 if(c.r8==1&&!c.r9&&suppressReloadPartDraw(submesh,c.rdx)){c.rip+=3;return;}
 const auto state=profile.load(std::memory_order_acquire);if(!state)return;
 const auto found=state->parts.find(submesh);if(found==state->parts.end())return;
 auto& part=*found->second;
 const bool handsOnly=alphaSettings().bodyVisibility==BodyVisibility::HandsOnly;
 if(!handsOnly&&(!part.supported||part.indices.size()==part.originalCount))return;
 const auto player=resolveNativeIdentity({state->handle,state->generation},[](uintptr_t p,auto& v){return readField(p,v);});
 uintptr_t mesh{},owner{},descriptor{},records{},drawable{},instance{};uint32_t nativeCount{},baseVertex{},startInstance{};
 if(!player||!readField(player+0x198,mesh)||mesh!=state->mesh||
    !readField(mesh+8,records)||records!=part.records||!readField(part.slot,drawable)||drawable!=part.drawable||
    !readField(drawable+0x1d0,instance)||instance!=part.mesh||
    !readField(submesh+bodyLayout.owner,owner)||owner!=part.mesh||c.r8!=1)return;
 // After proving live single-player ownership, an unverified draw must not
 // expose the original outfit while a material, LOD or GPU buffer is loading.
 auto unverified=[&]{if(handsOnly)c.rip+=3;};
 if(!readField(submesh+bodyLayout.descriptor,descriptor)||descriptor!=part.descriptor||
    !part.supported||!readField(submesh+bodyLayout.count,nativeCount)||nativeCount!=part.originalCount||c.rdx!=part.originalCount||c.r9||
    !readField(c.rsp+0x20,baseVertex)||baseVertex||!readField(c.rsp+0x28,startInstance)||startInstance){unverified();return;}
 if(part.indices.empty()){c.rip+=3;return;}
 // The normal SubMeshInstance renderer has just bound the original index
 // view. Only this owned instance's final draw is replaced, never shared
 // resource descriptors, skeleton uploads or another actor's geometry.
 D3D12_INDEX_BUFFER_VIEW original{};
 if(!readMemory(originalView,&original,sizeof(original))||!original.BufferLocation||original.Format!=DXGI_FORMAT_R16_UINT||original.SizeInBytes<part.originalCount*2){unverified();return;}
 if(part.indices.size()==part.originalCount)return;
 auto* list=reinterpret_cast<ID3D12GraphicsCommandList*>(c.rcx);
 if(!upload(part,list)){unverified();return;}
 list->IASetIndexBuffer(&part.view);
 list->DrawIndexedInstanced(UINT(part.indices.size()),1,0,0,0);
 list->IASetIndexBuffer(&original);
 // Context::rip points into SafetyHook's relocated instructions. Skip only
 // the three-byte FF 50 68 call there; the following instructions must run.
 // Returning to native site+3 lands inside the hook's overwritten bytes and
 // drops the stack-cookie load (normal path) / epilogue setup (short path).
 c.rip+=3;
 static std::atomic<unsigned> reports{};if(reports.fetch_add(1)<12)
  logf("ALPHA body visibility draw mode=%u path=%s submesh=%p indices=%u/%u; private indices, original bones and collision",unsigned(alphaSettings().bodyVisibility),path,(void*)submesh,unsigned(part.indices.size()),part.originalCount);
}
void draw(safetyhook::Context& c){
 // 1787b06..1787b26 builds/binds the view at RBP+38. RBX at the draw
 // is a PSO wrapper: vtable slot 25 is SetPipelineState, not index binding.
 drawOwned(c,c.r12,c.rbp+0x38,"submesh");
}
void drawBatched(safetyhook::Context& c){
 // SubMeshInstance's short path (1787150) binds its view at caller RSP+30
 // then calls the normal draw wrapper 15b0210, which installs the PSO.
 // Intercept the final GPU draw, preserving that wrapper's native setup.
 // Its 68-byte stack frame plus return address puts the caller at RSP+70;
 // the submesh in caller RSI is saved at wrapper RSP+88.
 uintptr_t caller{},submesh{};
 // These are slots in this thread's proven native call frame, not streamed
 // game assets. Avoid ReadProcessMemory on every unrelated batched draw.
 memcpy(&caller,reinterpret_cast<void*>(c.rsp+0x68),sizeof(caller));
 if(caller!=imageBase+bodyLayout.batchCaller)return;
 memcpy(&submesh,reinterpret_cast<void*>(c.rsp+0x88),sizeof(submesh));
 drawOwned(c,submesh,c.rsp+0xa0,"batched");
}
}
void clearBodyVisibility(){profile.store({},std::memory_order_release);}
bool hasPreparedHands(uintptr_t mesh,uintptr_t drawable){
 const auto state=profile.load(std::memory_order_acquire);
 return state&&state->mesh==mesh&&state->handDrawables.contains(drawable);
}
void prepareBodyVisibility(uintptr_t player,uintptr_t handle,uint32_t generation,uintptr_t mesh){
 if(!installed)return;
 std::lock_guard preparationLock(preparationMutex);
 // A transient streaming/animation miss must not flash the torso back on.
 // Retain only the same live owner/mesh; every draw still checks current LOD
 // membership. An unrelated character never inherits this publication.
 auto preserveOrClear=[&]{const auto old=profile.load();
  if(!old||old->handle!=handle||old->generation!=generation||old->mesh!=mesh)clearBodyVisibility();
 };
 uintptr_t anim{},skeleton{},asset{},records{};uint32_t groups{};
 const bool handsOnly=alphaSettings().bodyVisibility==BodyVisibility::HandsOnly;
 if(!readField(mesh+8,records)||!readField(mesh+0x14,groups)||!records||!groups||groups>128){preserveOrClear();return;}
 if((!readField(player+0x1a8,anim)||!anim||!readField(anim+0x18,skeleton)||!readField(anim+0xf8,asset))&&!handsOnly){preserveOrClear();return;}
 auto previous=prepared;
 const bool sameRig=previous&&previous->handle==handle&&previous->generation==generation&&previous->skeleton==skeleton&&previous->asset==asset;
 std::vector<uintptr_t> layout;std::vector<std::array<uintptr_t,5>> parts;
 std::vector<uintptr_t> incomplete;
 for(unsigned i=0;i<groups;++i){unsigned char lods{};const auto group=records+i*0x250;
  if(!readField(group+0x242,lods)||!lods||lods>12)continue;
  for(unsigned j=0;j<lods;++j){uintptr_t fg{},instance{},table{};uint32_t count{};
   if(!readField(group+j*32,fg)||!fg||!readField(fg+0x1d0,instance)||!instance||!readField(instance+bodyLayout.table,table)||!table||!readField(instance+bodyLayout.parts,count))continue;
   count&=0x7fffffff;if(!count||count>256)continue;
   const auto first=parts.size();
   if(handsOnly)layout.insert(layout.end(),{fg,table,count});
   for(unsigned n=0;n<count;++n){const auto submesh=table+n*0x400;uintptr_t descriptor{},owner{};
    if(!readField(submesh+bodyLayout.owner,owner)||owner!=instance)continue;
    std::array<unsigned char,0xb0> signature{};
    if((!readField(submesh+bodyLayout.descriptor,descriptor)||!descriptor||!readField(descriptor,signature))&&!handsOnly)continue;
    layout.insert(layout.end(),{submesh,instance,descriptor,records,group+j*32,fg});
    for(unsigned offset:{8u,0x24u,0x38u,0x48u,0x50u})layout.push_back(field<uintptr_t>(signature,offset));
    parts.push_back({submesh,instance,descriptor,group+j*32,fg});
   }
   if(handsOnly&&parts.size()-first!=count)incomplete.push_back(fg);
  }
 }
 const auto now=GetTickCount64();
 if(sameRig&&previous->mesh==mesh&&previous->layout==layout&&(!previous->retryAfter||now<previous->retryAfter)){profile.store(previous,std::memory_order_release);return;}
 auto next=std::make_shared<Profile>();next->handle=handle;next->generation=generation;next->mesh=mesh;next->skeleton=skeleton;next->asset=asset;next->layout=std::move(layout);
 if(sameRig&&previous->region.valid())next->region=previous->region;
 else if(alphaSettings().bodyVisibility!=BodyVisibility::FullBody&&(!skeleton||!asset||!regionFor(skeleton,asset,next->region))){
  if(!handsOnly){clearBodyVisibility();return;}
  next->retryAfter=now+500;
 }
 unsigned supported{},kept{},total{};
 for(const auto& entry:parts){std::shared_ptr<Part> part;
  if(sameRig){const auto it=previous->parts.find(entry[0]);std::array<unsigned char,0xb0> signature{};
   if(it!=previous->parts.end()&&(!handsOnly||it->second->supported)&&it->second->mesh==entry[1]&&it->second->descriptor==entry[2]&&it->second->slot==entry[3]&&it->second->drawable==entry[4]&&it->second->records==records&&readField(entry[2],signature)&&signature==it->second->signature)part=it->second;
  }
  if(!part){part=makePart(entry[0],entry[1],entry[2],next->region);part->records=records;part->slot=entry[3];part->drawable=entry[4];}
  if(handsOnly&&!part->supported)next->retryAfter=now+500;
  if(handsOnly&&part->supported&&!part->indices.empty())next->handDrawables.insert(entry[4]);
  supported+=part->supported;kept+=unsigned(part->indices.size());total+=part->originalCount;next->parts.emplace(entry[0],part);
 }
 for(auto drawable:incomplete)next->handDrawables.erase(drawable);
 // Revalidate current owner after the bounded asset reads.
 uintptr_t current{},currentMesh{};uint32_t gen{};
 if(!readField(handle+8,current)||!current||!readField(current+0xbc,gen)||gen!=generation||!readField(current+0x198,currentMesh)||currentMesh!=mesh){clearBodyVisibility();return;}
 prepared=next;profile.store(next,std::memory_order_release);
 logf("ALPHA body visibility prepared mode=%u parts=%u supported=%u indices=%u/%u handle=%p generation=%u; current playable rig",unsigned(alphaSettings().bodyVisibility),unsigned(parts.size()),supported,kept,total,(void*)handle,generation);
}
void installBodyVisibility(){
 // The same qualified draw sites also remove rigid duplicate magazines.
 imageBase=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 bodyLayout=lostLegacy()?tllBody:u4Body;
 const std::array<unsigned char,10> expected{0x45,0x33,0xc9,0x8b,0xd7,0xff,0x50,0x68,0x48,0x8b};
 std::array<unsigned char,10> actual{};
 if(!readField(imageBase+gameRva(0x1787e57,0x187ea3b),actual)||actual!=expected){logf("ALPHA body visibility rejected: native indexed draw signature");return;}
 const std::array<unsigned char,7> batchExpected{0xff,0x50,0x68,0x4c,0x8d,0x5c,0x24};
 std::array<unsigned char,7> batchActual{};
 if(!readField(imageBase+gameRva(0x15b02cd,0x169bb9d),batchActual)||batchActual!=batchExpected){logf("ALPHA body visibility rejected: batched indexed draw signature");return;}
 auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(imageBase+gameRva(0x1787e5c,0x187ea40)),draw));
 auto* batchHook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(imageBase+gameRva(0x15b02cd,0x169bb9d)),drawBatched));
 installed=bool(*hook)&&bool(*batchHook);
 if(!installed){hook->reset();batchHook->reset();}
 logf("ALPHA body visibility installed=%d mode=%u",installed,unsigned(alphaSettings().bodyVisibility));
}
}
