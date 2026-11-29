// Exercise the real adapter with a fake runtime and native XInput functions.
// No import patch, OpenXR instance, game or controller hardware is used.
#include "../src/cinema_gamepad.cpp"
#include <cstdio>
void logf(const char*,...){}
namespace {
bool nativePad{},wrongProfile{},inactive{},syncFail{};
DWORD WINAPI nativeState(DWORD index,XINPUT_STATE* p){if(nativePad&&index==0&&p){*p={};p->dwPacketNumber=777;p->Gamepad.wButtons=XINPUT_GAMEPAD_B;return ERROR_SUCCESS;}return ERROR_DEVICE_NOT_CONNECTED;}
DWORD WINAPI nativeCaps(DWORD index,DWORD,XINPUT_CAPABILITIES* p){if(nativePad&&index==0&&p){*p={};p->Flags=123;return ERROR_SUCCESS;}return ERROR_DEVICE_NOT_CONNECTED;}
XrResult XRAPI_PTR sync(XrSession,const XrActionsSyncInfo*){return syncFail?XR_SESSION_NOT_FOCUSED:XR_SUCCESS;}
XrResult XRAPI_PTR profile(XrSession,XrPath,XrInteractionProfileState* p){p->interactionProfile=wrongProfile?99:42;return XR_SUCCESS;}
XrResult XRAPI_PTR boolAction(XrSession,const XrActionStateGetInfo*,XrActionStateBoolean* p){p->isActive=!inactive;p->currentState=XR_TRUE;return XR_SUCCESS;}
XrResult XRAPI_PTR number(XrSession,const XrActionStateGetInfo* info,XrActionStateFloat* p){p->isActive=!inactive;p->currentState=reinterpret_cast<uintptr_t>(info->action)==200?.25f:.75f;return XR_SUCCESS;}
XrResult XRAPI_PTR vector(XrSession,const XrActionStateGetInfo* info,XrActionStateVector2f* p){p->isActive=!inactive;p->currentState=reinterpret_cast<uintptr_t>(info->action)==300?XrVector2f{-1,.5f}:XrVector2f{1,-.5f};return XR_SUCCESS;}
}
int main(){
 SetEnvironmentVariableA("THIEF_GAME_MODE","cinema_game");
 auto& s=thief::state();s.originalState=nativeState;s.originalCaps=nativeCaps;
 s.session=reinterpret_cast<XrSession>(1);s.set=reinterpret_cast<XrActionSet>(2);s.profile=42;s.hands[0]=1;s.hands[1]=2;
 s.xrSyncActions=sync;s.xrGetCurrentInteractionProfile=profile;s.xrGetActionStateBoolean=boolAction;s.xrGetActionStateFloat=number;s.xrGetActionStateVector2f=vector;
 for(unsigned i=0;i<s.buttons.size();++i)s.buttons[i]=reinterpret_cast<XrAction>(uintptr_t(100+i));
 for(unsigned i=0;i<2;++i){s.triggers[i]=reinterpret_cast<XrAction>(uintptr_t(200+i));s.sticks[i]=reinterpret_cast<XrAction>(uintptr_t(300+i));}
 unsigned count{};bool ok=true;auto expect=[&](bool b,const char* m){++count;if(!b){ok=false;printf("FAIL %s\n",m);}};
 XINPUT_STATE out{};XINPUT_CAPABILITIES caps{};
 expect(thief::getState(0,&out)==ERROR_DEVICE_NOT_CONNECTED,"No virtual device before recognized Frame profile");
 thief::syncCinemaGamepad(true);
 expect(thief::getState(0,&out)==ERROR_SUCCESS&&out.Gamepad.wButtons==0xf3ff,"all 14 standard gamepad buttons");
 expect(out.Gamepad.sThumbLX==-32768&&out.Gamepad.sThumbLY==16384&&out.Gamepad.sThumbRX==32767&&out.Gamepad.sThumbRY==-16384,"both native sticks retain directions/ranges");
 expect(out.Gamepad.bLeftTrigger==64&&out.Gamepad.bRightTrigger==191,"LT/RT native analog values");
 expect(thief::getCaps(0,0,&caps)==ERROR_SUCCESS&&caps.SubType==XINPUT_DEVSUBTYPE_GAMEPAD,"discovery after exact Frame profile");
 expect(thief::getState(1,&out)==ERROR_DEVICE_NOT_CONNECTED,"other XInput slots untouched");
 nativePad=true;expect(thief::getState(0,&out)==ERROR_SUCCESS&&out.dwPacketNumber==777&&out.Gamepad.wButtons==XINPUT_GAMEPAD_B,"physical/Steam Input pad takes priority unchanged");
 expect(thief::getCaps(0,0,&caps)==ERROR_SUCCESS&&caps.Flags==123,"physical capabilities untouched");nativePad=false;
 thief::syncCinemaGamepad(false);expect(thief::getState(0,&out)==ERROR_SUCCESS&&!out.Gamepad.wButtons&&!out.Gamepad.sThumbLX,"focus loss releases every input");
 thief::syncCinemaGamepad(true);syncFail=true;thief::syncCinemaGamepad(true);expect(thief::getState(0,&out)==ERROR_SUCCESS&&!out.Gamepad.bLeftTrigger,"failed sync cannot hold trigger");syncFail=false;
 wrongProfile=true;thief::syncCinemaGamepad(true);expect(thief::getState(0,&out)==ERROR_DEVICE_NOT_CONNECTED&&thief::getCaps(0,0,&caps)==ERROR_DEVICE_NOT_CONNECTED,"Quest/Index/unknown profile receives no mapping");
 wrongProfile=false;inactive=true;thief::syncCinemaGamepad(true);expect(thief::getState(0,&out)==ERROR_SUCCESS&&!out.Gamepad.wButtons&&!out.Gamepad.sThumbRY,"inactive actions neutral despite nonzero stale values");
 printf("Steam Frame adapter: %u mocked-runtime checks %s; no hardware validation claimed.\n",count,ok?"passed":"FAILED");return ok?0:1;
}
