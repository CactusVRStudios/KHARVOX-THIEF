#include "cinema_gamepad.hpp"
#include "cinema_channel.hpp"
#include "game_binary.hpp"
#include "alpha_settings.hpp"
#include "transport.hpp"
#include <array>
#include <mutex>
#include <vector>
namespace thief {namespace {
#define PAD_XR(X) X(xrStringToPath) X(xrCreateActionSet) X(xrCreateAction) X(xrSuggestInteractionProfileBindings) X(xrAttachSessionActionSets) X(xrSyncActions) X(xrGetCurrentInteractionProfile) X(xrGetActionStateBoolean) X(xrGetActionStateFloat) X(xrGetActionStateVector2f) X(xrDestroyActionSet)
struct FramePad {
#define DECL(n) PFN_##n n{};
 PAD_XR(DECL)
#undef DECL
 XrSession session{};XrActionSet set{};XrPath profile{},hands[2]{};
 std::array<XrAction,14> buttons{};std::array<XrAction,2> triggers{},sticks{};
 std::mutex mutex;CinemaPadState input;
 DWORD (WINAPI* originalState)(DWORD,XINPUT_STATE*){};
 DWORD (WINAPI* originalCaps)(DWORD,DWORD,XINPUT_CAPABILITIES*){};
 bool hooked{},nativeXbox{},hostRouting{};CinemaPadState hosted;bool occupied[4]{};uint64_t retryAfter{};
};
FramePad& state(){static auto* s=new FramePad;return *s;}
DWORD WINAPI getState(DWORD index,XINPUT_STATE* out){
 auto& s=state();
 if(index<4&&out){
  std::lock_guard lock(s.mutex);
  if(s.hostRouting){
   if(index==0&&s.hosted.read(*out,GetTickCount64()))return ERROR_SUCCESS;
   if(index!=0&&s.occupied[index])return ERROR_DEVICE_NOT_CONNECTED;
  }
 }
 const auto native=s.originalState(index,out);
 if(native==ERROR_SUCCESS||index!=0||!out)return native;
 std::lock_guard lock(s.mutex);return s.input.read(*out,GetTickCount64())?ERROR_SUCCESS:native;
}
DWORD WINAPI getCaps(DWORD index,DWORD flags,XINPUT_CAPABILITIES* out){
 auto& s=state();const auto native=s.originalCaps(index,flags,out);
 if(index>=4||!out)return native;
 std::lock_guard lock(s.mutex);
 if(s.hostRouting&&index!=0&&s.occupied[index])return ERROR_DEVICE_NOT_CONNECTED;
 if(native==ERROR_SUCCESS||index!=0||!(s.hosted.connected||s.input.connected))return native;
 *out={};out->Type=XINPUT_DEVTYPE_GAMEPAD;out->SubType=XINPUT_DEVSUBTYPE_GAMEPAD;
 out->Gamepad.wButtons=0xf3ff;out->Gamepad.bLeftTrigger=out->Gamepad.bRightTrigger=255;
 out->Gamepad.sThumbLX=out->Gamepad.sThumbLY=out->Gamepad.sThumbRX=out->Gamepad.sThumbRY=32767;
 return ERROR_SUCCESS;
}
bool hookImports(){
 auto& s=state();if(s.hooked)return true;
 auto module=GetModuleHandleW(L"xinput1_4.dll");if(!module)return false;
 auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 auto** a=reinterpret_cast<void**>(base+inputImportRva(0x2492d60));auto** b=reinterpret_cast<void**>(base+inputImportRva(0x2492d68));
 const auto expectedState=GetProcAddress(module,"XInputGetState"),expectedCaps=GetProcAddress(module,"XInputGetCapabilities");
 void* oldA{};void* oldB{};SIZE_T count{};
 if(!expectedState||!expectedCaps||!ReadProcessMemory(GetCurrentProcess(),a,&oldA,sizeof(oldA),&count)||count!=sizeof(oldA)||
    !ReadProcessMemory(GetCurrentProcess(),b,&oldB,sizeof(oldB),&count)||count!=sizeof(oldB)||
    oldA!=reinterpret_cast<void*>(expectedState)||oldB!=reinterpret_cast<void*>(expectedCaps))return false;
 // Adjacent imports share one protection span. Publish both original pointers
 // before either hook; native pads/Steam Input always win and are untouched.
 DWORD old{},ignored{};if(!VirtualProtect(a,16,PAGE_READWRITE,&old))return false;
 s.originalState=reinterpret_cast<decltype(s.originalState)>(oldA);s.originalCaps=reinterpret_cast<decltype(s.originalCaps)>(oldB);
 InterlockedExchangePointer(b,reinterpret_cast<void*>(&getCaps));InterlockedExchangePointer(a,reinterpret_cast<void*>(&getState));
 VirtualProtect(a,16,old,&ignored);s.hooked=true;return true;
}
struct Button {const char* name;const char* path;WORD mask;};
constexpr Button buttons[]{
 {"a","/user/hand/right/input/a/click",XINPUT_GAMEPAD_A},{"b","/user/hand/right/input/b/click",XINPUT_GAMEPAD_B},
 {"x","/user/hand/right/input/x/click",XINPUT_GAMEPAD_X},{"y","/user/hand/right/input/y/click",XINPUT_GAMEPAD_Y},
 {"up","/user/hand/left/input/dpad_up/click",XINPUT_GAMEPAD_DPAD_UP},{"down","/user/hand/left/input/dpad_down/click",XINPUT_GAMEPAD_DPAD_DOWN},
 {"left","/user/hand/left/input/dpad_left/click",XINPUT_GAMEPAD_DPAD_LEFT},{"right","/user/hand/left/input/dpad_right/click",XINPUT_GAMEPAD_DPAD_RIGHT},
 {"start","/user/hand/right/input/menu/click",XINPUT_GAMEPAD_START},{"back","/user/hand/left/input/view/click",XINPUT_GAMEPAD_BACK},
 {"lb","/user/hand/left/input/bumper/click",XINPUT_GAMEPAD_LEFT_SHOULDER},{"rb","/user/hand/right/input/bumper/click",XINPUT_GAMEPAD_RIGHT_SHOULDER},
 {"l3","/user/hand/left/input/thumbstick/click",XINPUT_GAMEPAD_LEFT_THUMB},{"r3","/user/hand/right/input/thumbstick/click",XINPUT_GAMEPAD_RIGHT_THUMB}
};
}
void enableCinemaXbox(){state().nativeXbox=true;}
void updateHostedCinemaPad(const CinemaTracking& sample,bool focused){
 auto& s=state();
 const bool route=sample.activePad>=0&&sample.activePad<=4&&(s.nativeXbox||sample.frameConnected);
 const auto now=GetTickCount64();
 if(route&&!s.hooked&&now>=s.retryAfter){s.retryAfter=now+1000;hookImports();}
 if(!s.hooked)return;
 std::lock_guard lock(s.mutex);
 s.hostRouting=route;
 std::copy_n(sample.padConnected,4,s.occupied);
 XINPUT_GAMEPAD pad{};
 if(route&&focused)pad=sample.activePad==4?sample.framePad.Gamepad:sample.pad[sample.activePad].Gamepad;
 s.hosted.update(pad,route,focused,now);
}
bool attachCinemaGamepad(PFN_xrGetInstanceProcAddr get,XrInstance instance,XrSession session){
 if(!cinemaGame())return false;auto& s=state();
#define LOAD(n) if(XR_FAILED(get(instance,#n,reinterpret_cast<PFN_xrVoidFunction*>(&s.n)))||!s.n)return false;
 PAD_XR(LOAD)
#undef LOAD
 auto fail=[&]{if(s.set)s.xrDestroyActionSet(s.set);s.set={};s.session={};logf("3D Cinema Game: Steam Frame binding unavailable; native gamepads unchanged");return false;};
 if(XR_FAILED(s.xrStringToPath(instance,frameControllerProfile,&s.profile))||
    XR_FAILED(s.xrStringToPath(instance,"/user/hand/left",&s.hands[0]))||XR_FAILED(s.xrStringToPath(instance,"/user/hand/right",&s.hands[1])))return fail();
 XrActionSetCreateInfo set{XR_TYPE_ACTION_SET_CREATE_INFO};strcpy_s(set.actionSetName,"cinema_gamepad");strcpy_s(set.localizedActionSetName,"3D Cinema Gamepad");
 if(XR_FAILED(s.xrCreateActionSet(instance,&set,&s.set)))return fail();
 std::vector<XrActionSuggestedBinding> bindings;
 auto action=[&](XrAction& out,const char* name,const char* path,XrActionType type){
  XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};info.actionType=type;strcpy_s(info.actionName,name);strcpy_s(info.localizedActionName,name);
  XrPath binding{};if(XR_FAILED(s.xrStringToPath(instance,path,&binding))||XR_FAILED(s.xrCreateAction(s.set,&info,&out)))return false;
  bindings.push_back({out,binding});return true;
 };
 for(unsigned i=0;i<std::size(buttons);++i)if(!action(s.buttons[i],buttons[i].name,buttons[i].path,XR_ACTION_TYPE_BOOLEAN_INPUT))return fail();
 if(!action(s.triggers[0],"lt","/user/hand/left/input/trigger/value",XR_ACTION_TYPE_FLOAT_INPUT)||
    !action(s.triggers[1],"rt","/user/hand/right/input/trigger/value",XR_ACTION_TYPE_FLOAT_INPUT)||
    !action(s.sticks[0],"ls","/user/hand/left/input/thumbstick",XR_ACTION_TYPE_VECTOR2F_INPUT)||
    !action(s.sticks[1],"rs","/user/hand/right/input/thumbstick",XR_ACTION_TYPE_VECTOR2F_INPUT))return fail();
 XrInteractionProfileSuggestedBinding suggestion{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};suggestion.interactionProfile=s.profile;suggestion.countSuggestedBindings=UINT(bindings.size());suggestion.suggestedBindings=bindings.data();
 if(XR_FAILED(s.xrSuggestInteractionProfileBindings(instance,&suggestion)))return fail();
 XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};attach.countActionSets=1;attach.actionSets=&s.set;
 if(XR_FAILED(s.xrAttachSessionActionSets(session,&attach)))return fail();
 s.session=session;if(!hookImports())return fail();
 logf("3D Cinema Game: Steam Frame gamepad bindings installed; exact active profile required, physical gamepad priority, no pose input; hardware unvalidated");return true;
}
void syncCinemaGamepad(bool focused){
 auto& s=state();if(!s.session||!s.set)return;
 XrActiveActionSet active{s.set,XR_NULL_PATH};XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};sync.countActiveActionSets=1;sync.activeActionSets=&active;
 // XR_SESSION_NOT_FOCUSED is a positive status, not fresh input success.
 const bool synced=focused&&s.xrSyncActions(s.session,&sync)==XR_SUCCESS;
 bool matched=true;
 for(auto hand:s.hands){XrInteractionProfileState profile{XR_TYPE_INTERACTION_PROFILE_STATE};if(XR_FAILED(s.xrGetCurrentInteractionProfile(s.session,hand,&profile))||profile.interactionProfile!=s.profile)matched=false;}
 XINPUT_GAMEPAD pad{};
 if(matched&&synced){
  for(unsigned i=0;i<s.buttons.size();++i){XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};info.action=s.buttons[i];XrActionStateBoolean value{XR_TYPE_ACTION_STATE_BOOLEAN};
   if(XR_SUCCEEDED(s.xrGetActionStateBoolean(s.session,&info,&value))&&value.isActive&&value.currentState)pad.wButtons|=buttons[i].mask;
  }
  for(unsigned i=0;i<2;++i){XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};info.action=s.triggers[i];XrActionStateFloat trigger{XR_TYPE_ACTION_STATE_FLOAT};
   BYTE t=XR_SUCCEEDED(s.xrGetActionStateFloat(s.session,&info,&trigger))&&trigger.isActive?cinemaTrigger(trigger.currentState):0;
   info.action=s.sticks[i];XrActionStateVector2f stick{XR_TYPE_ACTION_STATE_VECTOR2F};
   XrVector2f v{};if(XR_SUCCEEDED(s.xrGetActionStateVector2f(s.session,&info,&stick))&&stick.isActive)v=stick.currentState;
   if(i){pad.bRightTrigger=t;pad.sThumbRX=cinemaStick(v.x);pad.sThumbRY=cinemaStick(v.y);}else{pad.bLeftTrigger=t;pad.sThumbLX=cinemaStick(v.x);pad.sThumbLY=cinemaStick(v.y);}
  }
 }
 std::lock_guard lock(s.mutex);const bool changed=matched!=s.input.connected;s.input.update(pad,matched,synced,GetTickCount64());
 if(changed)logf("3D Cinema Game: Steam Frame gamepad connected=%d; ordinary controller remains preferred",matched);
}
void detachCinemaGamepad(){auto& s=state();{std::lock_guard lock(s.mutex);s.input.update({},false,false,GetTickCount64());}if(s.set&&s.xrDestroyActionSet)s.xrDestroyActionSet(s.set);s.set={};s.session={};}
}
