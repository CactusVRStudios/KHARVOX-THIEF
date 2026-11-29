// Production camera qualification: isolated fixtures plus optional READ-ONLY
// observation of an already running game. Never calls native game functions.
#include "scene_state.hpp"
#include <unordered_map>
#include <cstdio>
#include <stdexcept>
#include <cstdlib>
using namespace thief;
void require(bool value,const char* what){if(!value)throw std::runtime_error(what);}
int main(int argc,char** argv){try{
 if(argc==3){
  HANDLE process=OpenProcess(PROCESS_VM_READ|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,DWORD(strtoul(argv[1],nullptr,0)));
  require(process!=nullptr,"OpenProcess read-only");
  const uintptr_t base=strtoull(argv[2],nullptr,0);
  auto read=[&](uintptr_t address,auto& value){SIZE_T done{};return address&&ReadProcessMemory(process,(void*)address,&value,sizeof(value),&done)&&done==sizeof(value);};
  auto identity=[&](uintptr_t address){NativeObjectIdentity id;read(address,id.handle);read(address+8,id.generation);return id;};
  const auto manager=resolveNativeIdentity(identity(base+0x68af530),read);
  uintptr_t list{},entry{};read(manager+0x100,list);read(list+8,entry);
  const auto camera=identity(entry+0x10),player=identity(manager+0x3c0);
  const auto object=resolveNativeIdentity(camera,read),actor=resolveNativeIdentity(player,read);
  const bool qualified=readLightPuzzleCamera(base,camera,object,player,actor,read);
  std::array<float,8> authored{};read(object+0x1d0,authored);
  printf("Read-only live puzzle qualification=%d camera=%p generation=%u player=%p generation=%u authored=(%.4f %.4f %.4f)\n",
   qualified,(void*)object,camera.generation,(void*)actor,player.generation,authored[0],authored[1],authored[2]);
  CloseHandle(process);return qualified?0:2;
 }
 std::unordered_map<uintptr_t,unsigned char> memory;
 auto put=[&](uintptr_t address,const auto& value){auto* bytes=reinterpret_cast<const unsigned char*>(&value);for(size_t i=0;i<sizeof(value);++i)memory[address+i]=bytes[i];};
 auto read=[&](uintptr_t address,auto& value){auto* bytes=reinterpret_cast<unsigned char*>(&value);for(size_t i=0;i<sizeof(value);++i){const auto it=memory.find(address+i);if(it==memory.end())return false;bytes[i]=it->second;}return true;};
 constexpr uintptr_t base=0x140000000,cam=0x20000,actor=0x30000,owner=0x40000,point=0x50000,joints=0x60000;
 const NativeObjectIdentity camera{0x1000,17},player{0x2000,31},object{0x3000,47};
 const uint32_t index=207,generation=2779;
 auto node=[&](NativeObjectIdentity id,uintptr_t object){put(id.handle+8,object);put(object+0xa8,id.handle);put(object+0xbc,id.generation);};
 node(camera,cam);node(player,actor);node(object,owner);
 put(cam,base+0x283f4c8);put(cam+0x108,player.handle);put(cam+0x110,player.generation);
 put(cam+0x368,index);put(cam+0x36c,generation);put(base+0x36d4080+index*8,point);
 put(point+0x50,generation);put(point+0x68,owner);put(owner,base+0x27db790);
 put(owner+0x238,joints);put(joints+8,owner);put(joints+0x10,uint32_t(1));put(joints+0x2c,uint32_t(0));put(joints+0x48,point);
 auto check=[&]{return readLightPuzzleCamera(base,camera,cam,player,actor,read);};
 const uint32_t ids[]{0xbd956636,0xb0d640ef,0xb4175d58};
 for(unsigned i=0;i<3;++i){std::array<char,32> name{};snprintf(name.data(),name.size(),"camera-obj-libra-%u",i+1);put(owner+8,name);put(owner+0xd8,ids[i]);require(check(),"all three authored wheel cameras qualify");}
 const auto valid=memory;
 auto reject=[&](uintptr_t address,auto value,const char* why){put(address,value);require(!check(),why);memory=valid;};
 reject(cam,base+0x1234,"different controller class rejected");
 reject(cam+0x110,uint32_t(32),"different target player rejected");
 reject(cam+0xbc,uint32_t(18),"recycled camera rejected");
 reject(actor+0xbc,uint32_t(32),"recycled player rejected");
 reject(object.handle+8,owner+0x1000,"camera object with rebound handle rejected");
 reject(cam+0x368,uint32_t(0x100000),"invalid transform index rejected");
 reject(point+0x50,uint32_t(2780),"recycled transform rejected");
 reject(point+0x68,uintptr_t(0),"no camera owner rejected");
 reject(owner+0xd8,uint32_t(0x1234),"unrelated authored camera ID rejected");
 std::array<char,32> foreign{};strcpy_s(foreign.data(),foreign.size(),"camera-ledge-jump");
 reject(owner+8,foreign,"foreign name rejected even if ID matches");
 foreign.fill('x');reject(owner+8,foreign,"unterminated name rejected");
 reject(joints+8,actor,"foreign transform container rejected");
 reject(joints+0x2c,uint32_t(1),"out of range native root rejected");
 reject(joints+0x48,point+0x100,"foreign transform record rejected");
 memory.erase(point+0x50);require(!check(),"partial memory read fails closed");memory=valid;
 unsigned reads{};
 auto racing=[&](uintptr_t address,auto& value){if(address==point+0x50&&++reads==2)put(camera.handle+8,cam+0x1000);return read(address,value);};
 require(!readLightPuzzleCamera(base,camera,cam,player,actor,racing),"relocation during read rejected");memory=valid;
 // A stable relocation must work on the next observation: never cache a heap
 // address as scene identity or require a previous Script transition.
 for(uintptr_t off=0;off<0x400;++off){auto it=valid.find(cam+off);if(it!=valid.end())memory[cam+0x1000+off]=it->second;}
 put(camera.handle+8,cam+0x1000);
 require(readLightPuzzleCamera(base,camera,cam+0x1000,player,actor,read),"camera relocation with same identity qualifies");
 SetEnvironmentVariableW(L"THIEF_STEREOSCOPIC_CINEMA",L"1");
 for(const char* state:{".?AVScript@Player@@",".?AVMove@Player@@",".?AVCrouch@Player@@"}){
  SceneSample s;s.dt=.016f;strcpy_s(s.name,"CameraControlFixed");
  s.kind=classifyAlphaScene(s.dt,s.name,true,true,classifyNativeBody(state),state);
  applyPuzzleScene(s,true);s.filmImage=s.kind==NativeScene::Cutscene;
  require(s.puzzle&&stereoCinemaScene(s),"puzzle holds authored stereo view across Script/Move/Crouch");
  s.nativeMovieOverlay=true;require(!stereoCinemaScene(s),"native movie still overrides puzzle stereo");
  s.nativeMovieOverlay=false;applyLoadingScene(s,{1,1,2});require(!s.puzzle&&!stereoScene(s),"loading clears puzzle presentation");
 }
 for(auto kind:{NativeScene::Paused,NativeScene::Unknown,NativeScene::Cutscene}){SceneSample s;s.dt=.016f;s.kind=kind;applyPuzzleScene(s,true);require(!s.puzzle,"pause/loading/other films never acquire puzzle input");}
  for(auto state:{".?AVMoveHeavyWeapon@Player@@",".?AVGunMoveHeavyWeapon@Player@@"}){
   const auto body=thief::classifyNativeBody(state);
   for(auto camera:{"CameraLookAround","CameraControlZoom"})
    require(thief::classifyAlphaScene(.016f,camera,true,true,body,state)==thief::NativeScene::GameplayCandidate&&thief::combatInputState(body,state)&&thief::controllerWeaponState(body,state),"heavy weapon carry and aim retain first-person combat");
   require(thief::classifyAlphaScene(0,"CameraLookAround",true,true,body,state)==thief::NativeScene::Paused,"paused heavy weapon stays paused");
  }
 SceneSample ordinary;ordinary.dt=.016f;ordinary.kind=NativeScene::GameplayCandidate;strcpy_s(ordinary.name,"CameraControlFixed");
 applyPuzzleScene(ordinary,false);require(ordinary.kind==NativeScene::GameplayCandidate&&!stereoCinemaScene(ordinary),"unrelated Fixed cameras retain full VR");
 ordinary.document=true;applyPuzzleScene(ordinary,true);require(!ordinary.puzzle,"documents retain their reader route");
 puts("Puzzle camera: three live locator owners, lifetime/race/relocation guards, scene transitions, pause/loading/documents and unrelated Fixed cameras passed.");return 0;
 }catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
