#include "cracktro_input.hpp"
#include "cinema_gamepad.hpp"
#include <algorithm>
#include <cstdio>
#include <initializer_list>
#include <d3d12.h>
#include <openxr/openxr_platform.h>
#include <string>

namespace thief {
namespace {
template<class T>T function(PFN_xrGetInstanceProcAddr get,XrInstance instance,const char* name){
 T fn{};get(instance,name,reinterpret_cast<PFN_xrVoidFunction*>(&fn));return fn;
}
}
std::vector<const char*> cracktroExtensions(PFN_xrGetInstanceProcAddr get){
 std::vector<const char*> result{XR_KHR_D3D12_ENABLE_EXTENSION_NAME};
 auto enumerate=function<PFN_xrEnumerateInstanceExtensionProperties>(get,{},"xrEnumerateInstanceExtensionProperties");
 uint32_t n{};
 if(!enumerate||XR_FAILED(enumerate(nullptr,0,&n,nullptr)))return result;
 std::vector<XrExtensionProperties> available(n,{XR_TYPE_EXTENSION_PROPERTIES});
 if(XR_FAILED(enumerate(nullptr,n,&n,available.data())))return result;
 for(const auto* name:{frameControllerExtension,XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME,XR_FB_TOUCH_CONTROLLER_PRO_EXTENSION_NAME})
  if(std::any_of(available.begin(),available.end(),[&](const auto& e){return !strcmp(e.extensionName,name);}))result.push_back(name);
 return result;
}
CracktroInput::~CracktroInput(){if(set)destroy(set);}
void CracktroInput::attach(PFN_xrGetInstanceProcAddr get,XrInstance instance,XrSession target){
 auto path=function<PFN_xrStringToPath>(get,instance,"xrStringToPath");
 auto createSet=function<PFN_xrCreateActionSet>(get,instance,"xrCreateActionSet");
 auto create=function<PFN_xrCreateAction>(get,instance,"xrCreateAction");
 auto suggest=function<PFN_xrSuggestInteractionProfileBindings>(get,instance,"xrSuggestInteractionProfileBindings");
 auto attachSets=function<PFN_xrAttachSessionActionSets>(get,instance,"xrAttachSessionActionSets");
 sync=function<PFN_xrSyncActions>(get,instance,"xrSyncActions");
 read=function<PFN_xrGetActionStateBoolean>(get,instance,"xrGetActionStateBoolean");
 destroy=function<PFN_xrDestroyActionSet>(get,instance,"xrDestroyActionSet");
 if(!path||!createSet||!create||!suggest||!attachSets||!sync||!read||!destroy)return;
 XrActionSetCreateInfo si{XR_TYPE_ACTION_SET_CREATE_INFO};strcpy_s(si.actionSetName,"cracktro");strcpy_s(si.localizedActionSetName,"Intro buttons");
 if(XR_FAILED(createSet(instance,&si,&set)))return;
 using Paths=std::initializer_list<const char*>;
 auto profile=[&](const char* name,Paths both,Paths left={},Paths right={},Paths optional={}){
  XrInteractionProfileSuggestedBinding info{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
  if(XR_FAILED(path(instance,name,&info.interactionProfile)))return;
  std::vector<XrActionSuggestedBinding> bindings;
  auto bind=[&](int hand,const char* component){
   std::string full=hand?"/user/hand/right/input/":"/user/hand/left/input/";full+=component;
   XrPath p{};if(XR_FAILED(path(instance,full.c_str(),&p)))return false;
   auto b=std::find_if(buttons.begin(),buttons.end(),[&](const Button& button){return button.path==full;});
   if(b==buttons.end()){
    XrActionCreateInfo ai{XR_TYPE_ACTION_CREATE_INFO};ai.actionType=XR_ACTION_TYPE_BOOLEAN_INPUT;
    sprintf_s(ai.actionName,"button_%zu",buttons.size());strcpy_s(ai.localizedActionName,ai.actionName);
    XrAction action{};if(XR_FAILED(create(set,&ai,&action)))return false;
    buttons.push_back({full,action});b=buttons.end()-1;
   }
   bindings.push_back({b->action,p});return true;
  };
  auto submit=[&]{
   info.countSuggestedBindings=uint32_t(bindings.size());info.suggestedBindings=bindings.data();
   return XR_SUCCEEDED(suggest(instance,&info));
  };
  for(int hand=0;hand<2;++hand)for(auto group:{both,hand?right:left})for(const char* component:group)
   if(!bind(hand,component))return;
  if(!strcmp(name,frameControllerProfile)){
   currentProfile=function<PFN_xrGetCurrentInteractionProfile>(get,instance,"xrGetCurrentInteractionProfile");
   readStick=function<PFN_xrGetActionStateVector2f>(get,instance,"xrGetActionStateVector2f");
   readFloat=function<PFN_xrGetActionStateFloat>(get,instance,"xrGetActionStateFloat");
   if(currentProfile&&readStick&&readFloat){
    for(unsigned i=0;i<4;i++){
     const char* hand=(i%2)?"/user/hand/right":"/user/hand/left";XrPath p{};
     std::string component=std::string(hand)+(i<2?"/input/thumbstick":"/input/trigger/value");
     XrActionCreateInfo ai{XR_TYPE_ACTION_CREATE_INFO};ai.actionType=i<2?XR_ACTION_TYPE_VECTOR2F_INPUT:XR_ACTION_TYPE_FLOAT_INPUT;
     sprintf_s(ai.actionName,"frame_axis_%u",i);strcpy_s(ai.localizedActionName,ai.actionName);
     if(XR_FAILED(path(instance,hand,&frameHands[i%2]))||XR_FAILED(path(instance,component.c_str(),&p))||XR_FAILED(create(set,&ai,&frameAxes[i])))break;
     bindings.push_back({frameAxes[i],p});
    }
    if(frameAxes[3])frameProfile=info.interactionProfile;
   }
  }
  if(!submit())return;
  // Keep the accepted bindings when a runtime reserves or omits a button.
  for(auto component:optional)for(int hand=0;hand<2;++hand){
   const auto count=bindings.size();
   if(bind(hand,component)&&!submit())bindings.resize(count);
  }
 };
 profile("/interaction_profiles/khr/simple_controller",{"select/click","menu/click"});
 for(auto name:{"/interaction_profiles/oculus/touch_controller","/interaction_profiles/meta/touch_controller_plus","/interaction_profiles/facebook/touch_controller_pro"})
  profile(name,{"squeeze/value","trigger/value","thumbstick/click"},{"menu/click","x/click","y/click"},{"a/click","b/click"},{"system/click"});
 profile("/interaction_profiles/valve/index_controller",{"a/click","b/click","thumbstick/click","trigger/click","squeeze/value","trackpad/force"},{},{},{"system/click"});
 profile("/interaction_profiles/htc/vive_controller",{"menu/click","squeeze/click","trigger/click","trackpad/click"},{},{},{"system/click"});
 profile("/interaction_profiles/microsoft/motion_controller",{"menu/click","squeeze/click","trigger/value","thumbstick/click","trackpad/click"});
 profile(frameControllerProfile,{"trigger/value","thumbstick/click","bumper/click"},{"view/click","x/click","y/click","dpad_up/click","dpad_down/click","dpad_left/click","dpad_right/click"},{"menu/click","a/click","b/click"},{"squeeze/click","squeeze/value","system/click"});
 XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};attach.countActionSets=1;attach.actionSets=&set;
 if(XR_SUCCEEDED(attachSets(target,&attach)))session=target;
}
bool CracktroInput::frameGamepad(bool focused,XINPUT_STATE& out){
 if(!frameProfile||!session||!focused)return false;
 XrActiveActionSet active{set,XR_NULL_PATH};XrActionsSyncInfo si{XR_TYPE_ACTIONS_SYNC_INFO};si.countActiveActionSets=1;si.activeActionSets=&active;
 if(sync(session,&si)!=XR_SUCCESS)return false;
 for(auto h:frameHands){XrInteractionProfileState p{XR_TYPE_INTERACTION_PROFILE_STATE};if(XR_FAILED(currentProfile(session,h,&p))||p.interactionProfile!=frameProfile)return false;}
 XINPUT_GAMEPAD pad{};
 for(const auto& b:buttons){
  const auto slash=b.path.find("/input/");if(slash==std::string::npos)continue;
  const auto* component=b.path.c_str()+slash+7;const bool left=b.path.find("/left/")!=std::string::npos;
  WORD mask{};
  for(const auto& mapping:std::initializer_list<std::pair<const char*,WORD>>{
   {"a/click",XINPUT_GAMEPAD_A},{"b/click",XINPUT_GAMEPAD_B},{"x/click",XINPUT_GAMEPAD_X},{"y/click",XINPUT_GAMEPAD_Y},
   {"dpad_up/click",XINPUT_GAMEPAD_DPAD_UP},{"dpad_down/click",XINPUT_GAMEPAD_DPAD_DOWN},{"dpad_left/click",XINPUT_GAMEPAD_DPAD_LEFT},{"dpad_right/click",XINPUT_GAMEPAD_DPAD_RIGHT},
   {"view/click",XINPUT_GAMEPAD_BACK},{"menu/click",XINPUT_GAMEPAD_START},{"thumbstick/click",WORD(left?XINPUT_GAMEPAD_LEFT_THUMB:XINPUT_GAMEPAD_RIGHT_THUMB)},
   {"bumper/click",WORD(left?XINPUT_GAMEPAD_LEFT_SHOULDER:XINPUT_GAMEPAD_RIGHT_SHOULDER)}})if(!strcmp(component,mapping.first)){mask=mapping.second;break;}
  if(!mask)continue;XrActionStateGetInfo q{XR_TYPE_ACTION_STATE_GET_INFO};q.action=b.action;XrActionStateBoolean v{XR_TYPE_ACTION_STATE_BOOLEAN};
  if(XR_SUCCEEDED(read(session,&q,&v))&&v.isActive&&v.currentState)pad.wButtons|=mask;
 }
 for(unsigned i=0;i<2;i++){XrActionStateGetInfo q{XR_TYPE_ACTION_STATE_GET_INFO};q.action=frameAxes[i];XrActionStateVector2f v{XR_TYPE_ACTION_STATE_VECTOR2F};
  if(XR_SUCCEEDED(readStick(session,&q,&v))&&v.isActive){(i?pad.sThumbRX:pad.sThumbLX)=cinemaStick(v.currentState.x);(i?pad.sThumbRY:pad.sThumbLY)=cinemaStick(v.currentState.y);}
  q.action=frameAxes[i+2];XrActionStateFloat f{XR_TYPE_ACTION_STATE_FLOAT};if(XR_SUCCEEDED(readFloat(session,&q,&f))&&f.isActive)(i?pad.bRightTrigger:pad.bLeftTrigger)=cinemaTrigger(f.currentState);
 }
 frameInput.update(pad,true,true,GetTickCount64());out=frameInput.value;return true;
}
bool CracktroInput::pressed(bool focused){
 bool edge=false;
 for(int k=1;k<256;++k){
  if(k>=VK_GAMEPAD_LEFT_THUMBSTICK_UP&&k<=VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT)continue;
  bool down=(GetAsyncKeyState(k)&0x8000)!=0;
  edge|=desktopSampled&&down&&!keys[k];keys[k]=down;
 }
 for(unsigned player=0;player<pads.size();++player){
  XINPUT_STATE state{};unsigned down=0;
  if(XInputGetState(player,&state)==ERROR_SUCCESS){
   down=state.Gamepad.wButtons;
   if(state.Gamepad.bLeftTrigger>XINPUT_GAMEPAD_TRIGGER_THRESHOLD)down|=1u<<16;
   if(state.Gamepad.bRightTrigger>XINPUT_GAMEPAD_TRIGGER_THRESHOLD)down|=1u<<17;
  }
  edge|=desktopSampled&&(down&~pads[player])!=0;pads[player]=down;
 }
 desktopSampled=true;
 XrActiveActionSet active{set,XR_NULL_PATH};XrActionsSyncInfo info{XR_TYPE_ACTIONS_SYNC_INFO};
 info.countActiveActionSets=1;info.activeActionSets=&active;
 const bool current=focused&&session&&sync(session,&info)==XR_SUCCESS;
 for(auto& b:buttons){
  XrActionStateGetInfo query{XR_TYPE_ACTION_STATE_GET_INFO};query.action=b.action;
  XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
  if(!current||XR_FAILED(read(session,&query,&state))||!state.isActive){b.sampled=false;continue;}
  edge|=b.sampled&&!b.down&&state.currentState;b.down=state.currentState;b.sampled=true;
 }
 return edge;
}
}
