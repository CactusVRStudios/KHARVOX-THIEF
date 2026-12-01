#include "native_eye_read_state.hpp"
#include "head_asset_cache.hpp"
#include "self_visibility_props.hpp"
#include <array>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>
#include <unordered_map>

int main(){
 bool ok=true;auto expect=[&](bool value,const char* text){if(!value){std::printf("FAIL %s\n",text);ok=false;}};
 thief::NativeEyeReadState state;thief::NativeEyeReadSample sample{};
 constexpr uintptr_t params=0x100000,camera=0x200000;uint64_t nativeFrame=71;uintptr_t nativeCamera=camera;unsigned reads{};
 auto read=[&](uintptr_t address,void* out,size_t size){++reads;if(size!=8)return false;if(address==params){std::memcpy(out,&nativeFrame,8);return true;}if(address==params+0x108b0){std::memcpy(out,&nativeCamera,8);return true;}return false;};
 expect(!state.validated(params,sample,read)&&reads==0,"inactive state performs no native reads");
 thief::NativeEyeReadSample published{0,nativeFrame,17,params,camera,0,true,false,true,true};state.publish(published);
 expect(state.validated(params,sample,read)&&sample.eye==0&&sample.previousViewValid&&sample.epoch==17,"left-eye identity and history preserved");
 reads=0;expect(!state.validated(params+8,sample,read)&&reads==0,"unrelated effect rejected without memory access");
 ++nativeFrame;expect(!state.validated(params,sample,read),"changed native frame rejected");--nativeFrame;
 ++nativeCamera;expect(!state.validated(params,sample,read),"temporary reflection camera rejected even inside same eye");--nativeCamera;
 published.baseline=true;state.publish(published);
 expect(state.validated(params,sample,read)&&!state.validated(params,sample,read,true),"baseline temporal/active distinction preserved");
 published.baseline=false;published.eye=1;published.previousViewValid=false;published.cinema=true;state.publish(published);
 expect(state.validated(params,sample,read)&&sample.eye==1&&!sample.previousViewValid&&sample.cinema,"right eye retains its history and cinema identity");
 published.cinema=false;published.nativeHandFocus=true;state.publish(published);
 expect(state.validated(params,sample,read)&&!sample.cinema&&sample.nativeHandFocus,"gameplay focus does not inherit cinema flag");
 unsigned stage{};auto changingRead=[&](uintptr_t a,void* p,size_t n){const bool result=read(a,p,n);if(++stage==2){published.active=false;state.publish(published);}return result;};
 expect(!state.validated(params,sample,changingRead),"eye ends during native reads: no stale effect authorization");
 expect(!state.validated(params,sample,read),"end/allocation failure invalidates readers immediately");
 published.active=true;published.eye=2;state.publish(published);expect(!state.validated(params,sample,read),"invalid eye rejected");
 published.eye=0;state.publish(published);expect(!state.validated(params,sample,[](auto,auto,auto){return false;}),"failed native reads fail closed");

 // The TLL draw worker reads only the two published words of its live FrameParams.
 constexpr size_t cameraOffset=0x10910;
 std::vector<unsigned char> frameParams(cameraOffset+sizeof(uintptr_t));
 auto local=published;local.params=reinterpret_cast<uintptr_t>(frameParams.data());
 std::memcpy(frameParams.data(),&local.frame,sizeof(local.frame));
 std::memcpy(frameParams.data()+cameraOffset,&local.camera,sizeof(local.camera));
 state.publish(local);
 auto bound=[&]{return state.validated(local.params,sample,thief::readBoundEyeWord,false,cameraOffset);};
 expect(bound(),"TLL eye frame and camera accepted from the actual field offsets");
 ++frameParams[cameraOffset];expect(!bound(),"camera substitution rejected");--frameParams[cameraOffset];
 ++frameParams[0];expect(!bound(),"stale frame rejected");--frameParams[0];
 const auto inaccessible=VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_NOACCESS);
 uint64_t word=123;
 expect(inaccessible&&!thief::readBoundEyeWord(reinterpret_cast<uintptr_t>(inaccessible),&word,sizeof(word))&&word==123,"unreadable frame field rejected");
 if(inaccessible)VirtualFree(inaccessible,0,MEM_RELEASE);
 expect(!thief::readBoundEyeWord(local.params,&word,1),"different field width rejected");
 auto processRead=[](uintptr_t address,void* out,size_t size){
  SIZE_T n{};return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),out,size,&n)&&n==size;
 };
 constexpr unsigned iterations=25000;
 auto timeReads=[&](auto reader){
  const auto start=std::chrono::steady_clock::now();unsigned valid{};
  for(unsigned i=0;i<iterations;++i)valid+=state.validated(local.params,sample,reader,false,cameraOffset);
  auto elapsed=std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count();
  expect(valid==iterations,"every benchmark lookup checked the same eye");return elapsed/iterations;
 };
 std::array<double,5> processTime{},boundTime{};
 for(unsigned i=0;i<processTime.size();++i){
  if(i%2){boundTime[i]=timeReads(thief::readBoundEyeWord);processTime[i]=timeReads(processRead);}
  else{processTime[i]=timeReads(processRead);boundTime[i]=timeReads(thief::readBoundEyeWord);}
 }
 std::sort(processTime.begin(),processTime.end());std::sort(boundTime.begin(),boundTime.end());
 std::printf("TLL two-field eye validation, median ns/query: process read %.1f, bound read %.1f\n",processTime[2],boundTime[2]);

 // Concurrent worker readers must never observe a torn identity. GPU resource
 // ownership isn't in this publication and cannot be authorized by these tests.
 thief::NativeEyeReadState concurrent;std::atomic<bool> start{},done{};std::atomic<unsigned> mixed{};std::atomic<uint64_t> accepted{};
 std::vector<std::thread> workers;
 for(unsigned i=0;i<4;++i)workers.emplace_back([&]{while(!start.load())std::this_thread::yield();do{
  thief::NativeEyeReadSample s{};if(concurrent.read(s)&&s.frame){++accepted;const auto n=s.frame;
   if(s.epoch!=n+1000||s.params!=n+2000||s.camera!=n+3000||s.eye!=(n&1)||s.active!=bool(n&1)||s.baseline!=bool(n&2)||s.stream!=bool(n&4)||s.previousViewValid!=bool(n&8)||s.cinema!=bool(n&16)||s.nativeHandFocus!=bool(n&32))++mixed;}
 }while(!done.load());});
 start=true;
 for(uint64_t n=1;n<=100000;++n)concurrent.publish({0,n,n+1000,uintptr_t(n+2000),uintptr_t(n+3000),unsigned(n&1),bool(n&1),bool(n&2),bool(n&4),bool(n&8),bool(n&16),bool(n&32)});
 done=true;for(auto& worker:workers)worker.join();expect(accepted>0&&mixed==0,"concurrent publications never mix eyes/frames/flags");

 thief::HeadAssetCache assets;
 std::array<unsigned char,0x210> drawable{};std::array<unsigned char,0x190> instance{};std::array<unsigned char,0x50> resource{};
 std::array<char,96> assetName{};std::memcpy(assetName.data(),"prison-wall",12);
 constexpr uintptr_t draw=0x1000,inst=0x2000,res=0x3000,name=0x4000;
 std::memcpy(drawable.data()+0x1b0,&res,8);std::memcpy(drawable.data()+0x1d0,&inst,8);
 std::memcpy(instance.data()+0x178,&name,8);std::memcpy(resource.data()+0x38,&name,8);
 unsigned calls{},nameReads{};bool failName{};
 auto memory=[&](uintptr_t a,void* out,size_t n){++calls;
  auto region=[&](uintptr_t base,const auto& bytes){if(a<base||n>bytes.size()||a-base>bytes.size()-n)return false;std::memcpy(out,bytes.data()+a-base,n);return true;};
  if(a==name){++nameReads;if(failName)return false;}
  return region(draw,drawable)||region(inst,instance)||region(res,resource)||region(name,assetName);
 };
 std::array<uint32_t,256> table{};for(unsigned i=0;i<table.size();++i)table[i]=i*2654435761u;
 auto crc=[&]()->const auto&{return table;};uint32_t hash{};char text[96]{};
 expect(!assets.lookup(draw,1,memory,crc,hash,text)&&calls==4&&nameReads==1,"foreign mesh cold lookup combines pointer reads");
 calls=0;expect(!assets.lookup(draw,1,memory,crc,hash,text)&&calls==3&&nameReads==1,"foreign mesh cache hit still checks all pointer aliases");
 // Reused native address next invocation: no negative result survives.
 assetName={};std::memcpy(assetName.data(),"young-nathan-head",18);
 expect(assets.lookup(draw,2,memory,crc,hash,text)&&std::strcmp(text,"young-nathan-head")==0,"new head at reused address identified next draw invocation");
 uint32_t expected{};for(unsigned char ch:std::string_view("young-nathan-head"))expected=(expected<<8)^table[((expected>>24)^ch)&255];
 expect(hash==expected,"native asset hash preserved");
 const auto nameCalls=nameReads;expect(assets.lookup(draw,2,memory,crc,hash,text)&&nameReads==nameCalls,"positive classification cache preserves hash/name");
 const uintptr_t otherName=name+16;std::memcpy(resource.data()+0x38,&otherName,8);
 expect(!assets.lookup(draw,2,memory,crc,hash,text),"resource-name alias change rejected even on cache hit");
 std::memcpy(resource.data()+0x38,&name,8);failName=true;
 expect(!assets.lookup(draw,3,memory,crc,hash,text),"inaccessible asset does not reuse previous pass");failName=false;
 expect(assets.lookup(draw,3,memory,crc,hash,text),"transient read failure never poisons cache");
 const auto before=nameReads;expect(assets.lookup(draw,0,memory,crc,hash,text)&&assets.lookup(draw,0,memory,crc,hash,text)&&nameReads==before+2,"outside render scope classification stays uncached");
 std::memset(instance.data()+0x178,0,8);std::memcpy(instance.data()+0x170,&name,8);
 uint64_t legacyPass=100;
 for(const auto& [asset,hidden]:std::array<std::pair<const char*,bool>,5>{{
    {"chloe-head",true},{"chloe-hair-cloth",true},{"chloe-messy-hair-cloth",true},
    {"chloe-scarf-cloth",false},{"chloe-srilanka-kurta-cloth",false}}}){
  assetName={};std::strcpy(assetName.data(),asset);
  expect(assets.lookup(draw,legacyPass++,memory,crc,hash,text,0x170)==hidden,asset);
 }
 expect(!assets.lookup(draw,legacyPass,memory,crc,hash,text),"TLL name requires its own instance field");
 std::memcpy(instance.data()+0x178,&name,8);
 assetName.fill('x');expect(!assets.lookup(draw,4,memory,crc,hash,text),"unterminated name rejected");
 uint64_t pass=5;
 for(const auto& [asset,hidden]:std::array<std::pair<const char*,bool>,11>{{
  {"cassie-glasses",true},{"cassie-hair-cloth",true},{"cassie-tie-cloth",false},{"cassie",false},{"npc-hair-cloth",false},
  {"dive-mask",true},{"hero-divesuit-gear",true},{"hero-divesuit",false},
  {"scuba-flipper-l",false},{"scuba-flipper-r",false},{"unrelated-gear",false}}}){
  assetName={};std::strcpy(assetName.data(),asset);
  expect(assets.lookup(draw,pass++,memory,crc,hash,text)==hidden,asset);
 }
 for(auto bone:{"rope_holster","flashlight_attach","r_leg_gun_holster","rifle_strap"})expect(thief::bodyGearBone(bone),"stowed gear attachment");
 for(auto bone:{"l_palm","r_wrist","head","rope_hand"})expect(!thief::bodyGearBone(bone),"active attachment retained");
 // Separate mask objects must be CURRENT props of the self-view owner. Test
 // detach, NPC attachment, recycled lifetime and moving heap addresses.
 constexpr uintptr_t base=0x70000000,player=0x100000,ctl=0x200000,records=0x300000;
 constexpr uintptr_t playerNode=0x400000,propNode=0x400100,prop=0x500000,mesh=0x600000;
 std::unordered_map<uintptr_t,uint64_t> fields{{playerNode+8,player},{player+0xbc,7},
  {player+0x18a0,ctl},{ctl,base+0x27c14f8},{ctl+0x68,playerNode},{ctl+0x70,7},
  {ctl+0x58,1},{ctl+0x60,records},{records+8,propNode},{records+0x10,9},
  {propNode+8,prop},{prop+0xbc,9},{prop,base+0x27d1648},
  {prop+0x4c0,playerNode},{prop+0x4c8,7},{prop+0x198,mesh}};
 auto field=[&](uintptr_t a,auto& out){const auto it=fields.find(a);if(it==fields.end())return false;out=static_cast<std::remove_reference_t<decltype(out)>>(it->second);return true;};
 constexpr uintptr_t weapons=0x700000;
 fields.insert({{player+0x1b28,weapons},{weapons,base+0x28fa708},{weapons+0x108,player},
                {weapons+0x168,propNode},{weapons+0x170,9}});
 auto inventory=[&]{return thief::currentInventorySlot(player,base,2,{propNode,9},field);};
 expect(inventory(),"owned third inventory slot contains belt grenade");
 fields[weapons+0x170]=10;expect(!inventory(),"replaced grenade lifetime remains visible");fields[weapons+0x170]=9;
 fields[weapons+0x108]=player+16;expect(!inventory(),"another actor's inventory rejected");
 expect(thief::stowedInventoryLocator(1,0x00ad047a,"spine_prop_alt_attachment")&&
        thief::stowedInventoryLocator(1,0xbbacef13,"spine_prop_attachment"),"rifle back attachment variants");
 expect(thief::stowedInventoryLocator(2,0x1ec37151,"pelvis"),"pelvis grenade from live scene");
 expect(!thief::stowedInventoryLocator(-1,0x1ec37151,"pelvis")&&!thief::stowedInventoryLocator(1,0x1ec37151,"pelvis"),
        "unrelated pelvis prop is visible");
 for(int slot:{0,1,2})expect(!thief::stowedInventoryLocator(slot,0x61a48e01,"r_hand_prop_attachment")&&
        !thief::stowedInventoryLocator(slot,0xe446a2ce,"l_hand_prop_attachment"),"drawn gun or grenade in either hand retained");
 constexpr uintptr_t strapNode=0x910000,strap=0x920000;
 fields.insert({{prop+0xaa0,strapNode},{prop+0xaa8,19},{strapNode+8,strap},{strap+0xbc,19},
                {strap,base+0x2949b48},{strap+0x1240,propNode},{strap+0x1248,9}});
 {
  auto legacy=fields;
  legacy[player+0x1d88]=weapons;legacy[weapons]=base+0x2a47f90;legacy[weapons+0x108]=player;
  legacy[prop+0xae0]=strapNode;legacy[prop+0xae8]=19;legacy[strap]=base+0x2a9b0a0;
  legacy[strap+0x1280]=propNode;legacy[strap+0x1288]=9;
  auto read=[&](uintptr_t a,auto& out){
   const auto it=legacy.find(a);if(it==legacy.end())return false;
   out=static_cast<std::remove_reference_t<decltype(out)>>(it->second);return true;
  };
  expect(thief::currentInventorySlot(player,base,2,{propNode,9},read,true),"TLL owned belt grenade");
  expect(thief::attachedRifleStrap(prop,{propNode,9},base,read,true).matches(strapNode,19),"TLL rifle and strap agree on ownership");
  legacy[strap+0x1288]=10;
  expect(!thief::attachedRifleStrap(prop,{propNode,9},base,read,true).valid(),"TLL stale rifle generation excluded");
 }
 auto rifleStrap=[&]{return thief::attachedRifleStrap(prop,{propNode,9},base,field);};
 expect(rifleStrap().matches(strapNode,19),"rifle links to its separate strap mesh");
 fields[strap+0x1240]=playerNode;expect(!rifleStrap().valid(),"strap attached to another object stays visible");fields[strap+0x1240]=propNode;
 fields[strap+0x1248]=10;expect(!rifleStrap().valid(),"replaced rifle cannot claim the strap");fields[strap+0x1248]=9;
 fields[strap+0xbc]=20;expect(!rifleStrap().valid(),"recycled strap is rejected");fields[strap+0xbc]=19;
 fields[strap]=base+0x27d1648;expect(!rifleStrap().valid(),"unrelated prop type stays visible");fields[strap]=base+0x2949b48;
 fields[prop+0xaa0]=0;expect(!rifleStrap().valid(),"rifle without a strap");
 constexpr uintptr_t ropeCtl=0x810000,coil=0x820000,coilNode=0x830000;
 fields.insert({{player+0x1bf8,ropeCtl},{ropeCtl,base+0x28d4190},{ropeCtl+0x108,player},
  {ropeCtl+0x318,1},{ropeCtl+0x350,0},{ropeCtl+0x370,coilNode},{ropeCtl+0x378,17},
  {coilNode+8,coil},{coil+0xbc,17},{coil,base+0x286ad60},{coil+0x1240,playerNode},{coil+0x1248,7}});
 auto stowed=[&]{return thief::stowedRope(player,{playerNode,7},base,field).valid();};
 expect(stowed(),"live belt coil layout");fields[ropeCtl+0x318]=4;expect(!stowed(),"deployed coil retained");
 fields[ropeCtl+0x318]=1;fields[coil+0x1248]=8;expect(!stowed(),"foreign coil retained");
 expect(thief::beltPiton(base+0x27ca8f0,base,0x7fe3861a)&&!thief::beltPiton(base+0x27ca8f0,base,0xe446a2ce),"pouch pick hidden, left hand visible");
 auto membership=[&](uintptr_t m,uintptr_t d,uint32_t h){return m==mesh&&d==draw&&h==0xa96be770;};
 auto maskType=thief::headAttachmentType("dive-mask"),hairType=thief::headAttachmentType("cassie-hair-cloth");
 auto maskOwned=[&]{return thief::ownedHeadAttachment(player,{playerNode,7},base,maskType,draw,0xa96be770,field,membership);};
 fields[prop]=base+0x2a57ff0;
 auto hairOwned=[&]{return thief::ownedHeadAttachment(player,{playerNode,7},base,hairType,draw,0xf106b4ba,field,
  [&](uintptr_t m,uintptr_t d,uint32_t h){return m==mesh&&d==draw&&h==0xf106b4ba;});};
 expect(hairOwned()&&!maskOwned(),"Cassie's attached hair uses the cloth actor");
 auto garment=[&](const char* name,bool legacy){
  return thief::ownedHeadAttachment(player,{playerNode,7},base,0,draw,0xa96be770,field,membership,legacy,thief::wornAttachmentAsset(name));
 };
 expect(garment("prison-drake-shirt-cloth",false)&&!garment("pistol-base",false),"only named worn props qualify on Nathan's layout");
 fields[prop+0x4c8]=8;expect(!hairOwned(),"other player's hair remains visible");fields[prop+0x4c8]=7;
 fields[prop]=base+0x27d1648;expect(!hairOwned(),"wrong hair actor type rejected");
 expect(maskOwned(),"owned attached mask qualified without modifying prop");
 fields[prop+0x4c0]=playerNode+16;expect(!maskOwned(),"NPC mask attachment rejected");
 fields[prop+0x4c0]=0;expect(!maskOwned(),"detached mask retained in native scene");fields[prop+0x4c0]=playerNode;
 fields[prop+0xbc]=10;expect(!maskOwned(),"recycled prop lifetime rejected");fields[prop+0xbc]=9;
 fields[prop+0x198]=mesh+16;expect(!maskOwned(),"foreign mesh membership rejected");fields[prop+0x198]=mesh;
 fields[ctl+0x58]=65;expect(!maskOwned(),"corrupt prop count rejected");fields[ctl+0x58]=1;
 constexpr uintptr_t moved=prop+0x10000;
 for(uintptr_t off:{uintptr_t(0),uintptr_t(0xbc),uintptr_t(0x4c0),uintptr_t(0x4c8),uintptr_t(0x198)})fields[moved+off]=fields[prop+off];
 fields[propNode+8]=moved;expect(maskOwned(),"relocated prop resolved from stable handle");
 auto relocatingMember=[&](uintptr_t m,uintptr_t d,uint32_t h){fields[propNode+8]=prop;return membership(m,d,h);};
 expect(!thief::ownedHeadAttachment(player,{playerNode,7},base,maskType,draw,0xa96be770,field,relocatingMember),"relocation during membership fails closed");
 fields[player+0x1b10]=ctl;fields[ctl]=base+0x2904088;fields[propNode+8]=prop;
 const auto chloeHair=thief::headAttachmentType("chloe-hair-cloth");fields[prop]=base+chloeHair;
 fields[prop+0x4e0]=playerNode;fields[prop+0x4e8]=7;
 auto legacyHair=[&]{return thief::ownedHeadAttachment(player,{playerNode,7},base,chloeHair,draw,0x05f33116,field,
  [&](uintptr_t m,uintptr_t d,uint32_t h){return m==mesh&&d==draw&&h==0x05f33116;},true);};
 expect(legacyHair(),"Chloe's current attached hair");
 expect(garment("chloe-srilanka-scarf-cloth",true)&&garment("chloe-bracelet-prop",true)&&!garment("smart-phone-chloe",true),"Chloe's attached clothing and accessories");
 fields[prop+0x4e8]=8;expect(!legacyHair(),"another lifetime's hair remains visible");
 expect(!garment("chloe-srilanka-scarf-cloth",true),"another actor's scarf stays visible");
 std::printf("%s hot-hook checks; concurrent snapshots=%llu; native identity/ownership checks retained\n",ok?"PASS":"FAIL",(unsigned long long)accepted.load());
 return ok?0:1;
}

