// Exercise the actual draw adapter's ownership and state guards without a GPU.
#include "../src/body_visibility.cpp"
#include <cassert>
#include "body-draw-hook-fixture.hpp"
#include "body-asset-fixture.hpp"
void logf(const char*,...){}
namespace thief {bool magazineDrawTest{};bool suppressReloadPartDraw(uintptr_t,uint64_t){return magazineDrawTest;}}
static unsigned nativeCalls{};
static void nativeDraw(void*,unsigned count,unsigned instances,unsigned start,int base,unsigned first){assert(count==6&&instances==1&&!start&&!base&&!first);++nativeCalls;}
template<size_t N,class T>void put(std::array<unsigned char,N>& b,size_t offset,T v){assert(offset+sizeof(v)<=N);memcpy(b.data()+offset,&v,sizeof(v));}
int main(int argc,char** argv){
 using namespace thief;
 bodyLayout=argc>1&&std::string_view(argv[1])=="tll"?tllBody:u4Body;
 SetEnvironmentVariableA("THIEF_BODY_VISIBILITY","hands_only");
 if(argc==6&&std::string_view(argv[2])=="--assets"){checkBodyAssets(argv[3],argv[4],argv[5]);return 0;}
 std::array<unsigned char,0x200> actor{};std::array<unsigned char,32> handle{},mesh{},stack{};
 std::array<unsigned char,0xb0> arguments{};std::array<unsigned char,8> slot{};
 std::array<unsigned char,0x50> slowFrame{};
 std::array<unsigned char,0x200> drawable{};std::array<unsigned char,0x400> submesh{};
 const uintptr_t ownerMesh=0x12345000,records=0x23456000,descriptor=0x34567000;
 put(handle,8,reinterpret_cast<uintptr_t>(actor.data()));put(actor,0xbc,uint32_t(17));put(actor,0x198,reinterpret_cast<uintptr_t>(mesh.data()));
 put(mesh,8,records);put(slot,0,reinterpret_cast<uintptr_t>(drawable.data()));put(drawable,0x1d0,ownerMesh);
 put(submesh,0,uint32_t(6));put(submesh,bodyLayout.count,6u);put(submesh,bodyLayout.owner,ownerMesh);put(submesh,bodyLayout.descriptor,descriptor);
 auto state=std::make_shared<Profile>();state->handle=reinterpret_cast<uintptr_t>(handle.data());state->generation=17;state->mesh=reinterpret_cast<uintptr_t>(mesh.data());
 auto p=std::make_shared<Part>();p->supported=true;p->originalCount=6;p->mesh=ownerMesh;p->descriptor=descriptor;p->records=records;p->slot=reinterpret_cast<uintptr_t>(slot.data());p->drawable=reinterpret_cast<uintptr_t>(drawable.data());
 state->parts.emplace(reinterpret_cast<uintptr_t>(submesh.data()),p);profile.store(state);
 D3D12_INDEX_BUFFER_VIEW view{0x12340000,12,DXGI_FORMAT_R16_UINT};imageBase=0x100000;
 // Real call-frame locations recovered from the shipped executable. RBX
 // is deliberately invalid as an index-view source: the R026 bug must fail.
 auto relocated=actor;
 for(bool batched:{false,true}){
  put(handle,8,reinterpret_cast<uintptr_t>(actor.data()));profile.store(state);
  put(slowFrame,0x38,view);put(arguments,0xa0,view);
  put(arguments,0x68,imageBase+bodyLayout.batchCaller);put(arguments,0x88,reinterpret_cast<uintptr_t>(submesh.data()));
  safetyhook::Context c{};c.r12=reinterpret_cast<uintptr_t>(submesh.data());c.rdx=6;c.r8=1;c.rsp=reinterpret_cast<uintptr_t>(arguments.data());c.rbp=reinterpret_cast<uintptr_t>(slowFrame.data());c.rbx=0xdeadc0de;c.rip=99;
  auto run=[&]{if(batched)drawBatched(c);else draw(c);};
  const auto resume=102u; // Three bytes forward within the trampoline.
  auto writeView=[&]{put(slowFrame,0x38,view);put(arguments,0xa0,view);};
  run();assert(c.rip==resume); // Owned torso has no selected triangles.
  c.rip=99;put(actor,0xbc,uint32_t(18));run();assert(c.rip==99);put(actor,0xbc,uint32_t(17));
  put(submesh,bodyLayout.owner,uintptr_t(0x99990000));run();assert(c.rip==99);put(submesh,bodyLayout.owner,ownerMesh);
  put(slot,0,uintptr_t(0));run();assert(c.rip==99);put(slot,0,p->drawable);
  put(mesh,8,uintptr_t(0));run();assert(c.rip==99);put(mesh,8,records);
  c.r8=2;run();assert(c.rip==99);c.r8=1;
  p->supported=false;run();assert(c.rip==resume);c.rip=99;p->supported=true;
  p->indices={0,1,2};view.Format=DXGI_FORMAT_R32_UINT;writeView();run();assert(c.rip==resume);c.rip=99;view.Format=DXGI_FORMAT_R16_UINT;
  view.SizeInBytes=10;writeView();run();assert(c.rip==resume);c.rip=99;view.SizeInBytes=12;writeView();
  put(arguments,0x20,uint32_t(1));run();assert(c.rip==resume);c.rip=99;put(arguments,0x20,uint32_t(0));
  p->indices.clear();
  if(batched){put(arguments,0x68,imageBase+0x198b039);run();assert(c.rip==99);put(arguments,0x68,imageBase+bodyLayout.batchCaller);}
  put(handle,8,reinterpret_cast<uintptr_t>(relocated.data()));run();assert(c.rip==resume);
  clearBodyVisibility();c.rip=99;run();assert(c.rip==99);
 }
 installed=true;profile.store(state);
 prepareBodyVisibility(reinterpret_cast<uintptr_t>(relocated.data()),state->handle,17,state->mesh);
 assert(profile.load()==state); // Incomplete animation streaming, same owner.
 prepareBodyVisibility(reinterpret_cast<uintptr_t>(relocated.data()),state->handle,18,state->mesh);
 assert(!profile.load()); // A new generation must never inherit hidden parts.
 put(handle,8,reinterpret_cast<uintptr_t>(actor.data()));
 std::array<uintptr_t,14> vtable{};vtable[13]=reinterpret_cast<uintptr_t>(&nativeDraw);auto* object=vtable.data();
 for(bool batch:{false,true}){
  BodyDrawHookFixture fixture(batch,imageBase+bodyLayout.batchCaller,batch?drawBatched:draw);
  profile.store(state);nativeCalls=0;
  for(unsigned i=0;i<128;++i)assert(fixture.run(reinterpret_cast<uintptr_t>(submesh.data()),&object,&view)==0x12345678);
  assert(nativeCalls==0); // Empty mask skips only the GPU call, not the epilogue.
  clearBodyVisibility();assert(fixture.run(reinterpret_cast<uintptr_t>(submesh.data()),&object,&view)==0x12345678);
  assert(nativeCalls==1); // Native path still works when visibility is disarmed.
  magazineDrawTest=true;
  for(unsigned i=0;i<128;++i)assert(fixture.run(reinterpret_cast<uintptr_t>(submesh.data()),&object,&view)==0x12345678);
  assert(nativeCalls==1); // Magazine filter also works with Full Body/no body mask.
  magazineDrawTest=false;
  assert(fixture.run(reinterpret_cast<uintptr_t>(submesh.data()),&object,&view)==0x12345678);assert(nativeCalls==2);
 }
 puts("Installed-hook checks passed: both native epilogues execute after an empty mask, 256 calls, native passthrough remains intact.");
 puts("Native body draw guards passed on both native paths: real stack index views, unrelated batched caller, actor relocation, generation reuse, detached LOD, foreign mesh, index format/range, cinema disarm.");
}
