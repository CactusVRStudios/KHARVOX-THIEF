#pragma once
#include "motion_mapping.hpp"
#include "lost_legacy_journal.hpp"
#include <string_view>
#include <span>

namespace thief {
struct ControllerPromptContext {
 InputRoute route{InputRoute::Cinema};
 std::array<hands::Profile,2> profiles{};
 bool active{};
 bool ropeContact{};
 bool ledgeAction{};
 bool physicalMeleeHint{};
 uint16_t meleeHintEpoch{};
 bool scriptedGameplay{};
 bool swordDuel{};
 bool swappedSticks{},swappedFaces{};
};
// Four route bits: JournalPages is route 10. Keep profile fields separate.
inline uint64_t packControllerPromptContext(const ControllerPromptContext& c,uint64_t now){
 return (uint64_t(uint32_t(now))<<32)|(c.active?(1|(uint64_t(c.route)<<1)|(uint64_t(c.profiles[0])<<5)|(uint64_t(c.profiles[1])<<8)|(uint64_t(c.ropeContact)<<11)|(uint64_t(c.ledgeAction)<<12)|(uint64_t(c.physicalMeleeHint)<<13)|(uint64_t(c.scriptedGameplay)<<14)|(uint64_t(c.swordDuel)<<15)|(uint64_t(c.meleeHintEpoch&0x3fff)<<16)|(uint64_t(c.swappedSticks)<<30)|(uint64_t(c.swappedFaces)<<31)):0);
}
inline ControllerPromptContext unpackControllerPromptContext(uint64_t word,uint64_t now){
 ControllerPromptContext c;
 if(!(word&1)||uint32_t(now)-uint32_t(word>>32)>250)return c;
 c.active=true;c.route=InputRoute((word>>1)&15);
 c.profiles={hands::Profile((word>>5)&7),hands::Profile((word>>8)&7)};c.ropeContact=bool(word&(1ull<<11));c.ledgeAction=bool(word&(1ull<<12));c.physicalMeleeHint=bool(word&(1ull<<13));c.scriptedGameplay=bool(word&(1ull<<14));c.swordDuel=bool(word&(1ull<<15));c.meleeHintEpoch=uint16_t((word>>16)&0x3fff);c.swappedSticks=bool(word&(1ull<<30));c.swappedFaces=bool(word&(1ull<<31));return c;
}
// These are the game's Flash symbol names, not arbitrary letters in text.
// PS cross is "x"; Xbox X is "x_xb". Do not confuse them.
inline WORD nativePromptFace(std::string_view name){
 if(name=="a_xb"||name=="x"||name=="x_ps4")return XINPUT_GAMEPAD_A;
 if(name=="b_xb"||name=="c"||name=="c_ps4")return XINPUT_GAMEPAD_B;
 if(name=="x_xb"||name=="s"||name=="s_ps4")return XINPUT_GAMEPAD_X;
 if(name=="y_xb"||name=="t"||name=="t_ps4")return XINPUT_GAMEPAD_Y;
 return 0;
}
inline std::string_view controllerPromptFace(std::string_view name,const ControllerPromptContext& c){
 if(!c.active)return name;
 const auto button=nativePromptFace(name);if(!button)return name;
 const bool menu=c.route==InputRoute::Cinema;
 unsigned hand{};bool upper{};
 switch(button){
 case XINPUT_GAMEPAD_A:hand=1;upper=!menu;break;
 case XINPUT_GAMEPAD_B:hand=1;upper=menu;break;
 case XINPUT_GAMEPAD_Y:hand=0;upper=menu;break;
 case XINPUT_GAMEPAD_X:
  if(c.route==InputRoute::Combat||c.swordDuel){hand=0;upper=false;break;}
  // Other QTE actions can still show the dedicated upper face button.
  if(!menu&&!c.ledgeAction&&c.route!=InputRoute::CinematicActions&&!documentInputRoute(c.route)&&c.route!=InputRoute::RetroGame&&!puzzleInputRoute(c.route))return name;
  hand=0;upper=!menu;break;
 }
 if(c.swappedFaces)hand=1-hand;
 switch(c.profiles[hand]){
 case hands::Profile::Index:return upper?"b_xb":"a_xb";
 case hands::Profile::Touch:case hands::Profile::TouchPlus:case hands::Profile::TouchPro:
  return hand?(upper?"b_xb":"a_xb"):(upper?"y_xb":"x_xb");
 default:return name;
 }
}
inline bool knownPromptProfile(hands::Profile p){return p==hands::Profile::Touch||p==hands::Profile::TouchPlus||p==hands::Profile::TouchPro||p==hands::Profile::Index;}
inline std::string_view interactIcon(const ControllerPromptContext& c){
 return c.swappedFaces||c.profiles[0]==hands::Profile::Index?"a_xb":"x_xb";
}
inline bool groundMeleeHintState(std::string_view state){
 return state==".?AVMove@Player@@"||state==".?AVGunMove@Player@@"||state==".?AVCrouch@Player@@"||state==".?AVCover@Player@@";
}
inline bool physicalMeleeHintContext(const ControllerPromptContext& c){
 return c.active&&c.physicalMeleeHint&&c.route==InputRoute::Combat&&knownPromptProfile(c.profiles[0])&&knownPromptProfile(c.profiles[1]);
}
inline bool physicalMeleeSymbol(const ControllerPromptContext& c,uint32_t action,std::string_view symbol){
 return physicalMeleeHintContext(c)&&action==0xd338e42f&&(nativePromptFace(symbol)==XINPUT_GAMEPAD_X||symbol=="key_f");
}
inline const char* physicalMeleeHintText(const ControllerPromptContext& c,uint64_t request,uint64_t now){
 if(!request||!physicalMeleeHintContext(c)||uint16_t(request>>32)!=c.meleeHintEpoch||uint32_t(now)-uint32_t(request)>=8000)return nullptr;
 if(c.swappedFaces)return "Right A or both grips + swing";
 return c.profiles[0]==hands::Profile::Index?"Left A or both grips + swing":"Left X or both grips + swing";
}
inline bool nativeMeleeButtonAction(uint32_t action){
 switch(action){
 case 0x1fd15fed: // melee-press
 case 0xd338e42f: // melee-square
 case 0xf0ae834a: // melee-square-repeat
 case 0x495bee06: // melee-square-release
 case 0x321fadcd: // melee-square-hold
 case 0x2a547991: // melee-square-hold-mp
  return true;
 default:return false;
 }
}
inline WORD leftFacePrompt(const ControllerPromptContext& c,uint32_t action,std::string_view token){
 if(!c.active||!meleeButtonRoute(c.route)||!knownPromptProfile(c.profiles[0]))return 0;
 const auto face=nativePromptFace(token);
 if(nativeMeleeButtonAction(action)&&(face==XINPUT_GAMEPAD_X||token=="key_f"))return XINPUT_GAMEPAD_X;
 if((c.route==InputRoute::CinematicActions&&face==XINPUT_GAMEPAD_Y)||
    ((action==0x0c6a7b12||action==0x34c6c9de)&&(face==XINPUT_GAMEPAD_Y||token=="key_e")))return XINPUT_GAMEPAD_Y;
 return 0;
}
inline WORD freshLeftFacePrompt(uint16_t epoch,uint64_t melee,uint64_t interact,uint64_t now){
 auto fresh=[&](uint64_t stamp){return stamp&&uint16_t(stamp>>32)==epoch&&uint32_t(now)-uint32_t(stamp)<=250;};
 const bool x=fresh(melee),y=fresh(interact);
 if(x==y)return 0;
 return x?XINPUT_GAMEPAD_X:XINPUT_GAMEPAD_Y;
}
inline std::string_view controllerPromptToken(std::string_view token,const ControllerPromptContext& c){
 if(!c.active)return token;
 const bool onFoot=focusStickRoute(c.route);
 const bool left=knownPromptProfile(c.profiles[0]),right=knownPromptProfile(c.profiles[1]);
 if(onFoot&&right&&(token=="ls_push"||token=="l3"||token=="l3_ps4"))return c.swappedSticks?"ANALOG_L_DOWN":"ANALOG_R_DOWN";
 if((onFoot||c.route==InputRoute::Vehicle||c.route==InputRoute::Boat)&&left&&
    (token=="select_xb"||token=="touch_pad"||token=="touch_pad_ps4"))return c.swappedSticks?"rs_push":"ls_push";
 if(((onFoot&&!c.ropeContact)||c.route==InputRoute::CinematicActions)&&left&&(token=="lb_xb"||token=="l1"||token=="l1_ps4"))return c.swappedSticks?"rt_xb":"lt_xb";
 if(c.route==InputRoute::CinematicActions&&right&&(token=="rb_xb"||token=="r1"||token=="r1_ps4"))return c.swappedSticks?"lt_xb":"rt_xb";
 if(c.route==InputRoute::Combat&&right&&(token=="rb_xb"||token=="r1"||token=="r1_ps4"))return c.swappedSticks?"ls_push":"rs_push";
 if(c.route==InputRoute::DocumentText&&right){
  if(token=="L"||token=="L_UPDOWN")return "R_UPDOWN";
  if(token=="ANALOG_L_UP")return "ANALOG_R_UP";
  if(token=="ANALOG_L_DOWN")return "ANALOG_R_DOWN";
  if(token=="ANALOG_L_UD")return "ANALOG_R_UD";
  if(token=="ANALOG_L_FB")return "ANALOG_R_FB";
 }
 // Native analog symbols are verified in u4!167e8b0 (e.g. 167ffa5 writes
 // ANALOG_R_DOWN). Never invent Flash assets for grip/squeeze gestures.
 unsigned direction=4;
 if(token=="d_pad_up"||token=="d_pad_up_xb"||token=="d_pad_up_ps4")direction=0;
 if(token=="d_pad_down"||token=="d_pad_down_xb"||token=="d_pad_down_ps4")direction=1;
 if(token=="d_pad_l"||token=="d_pad_l_xb"||token=="d_pad_l_ps4")direction=2;
 if(token=="d_pad_r"||token=="d_pad_r_xb"||token=="d_pad_r_ps4")direction=3;
 if(direction<4){
  if(c.route==InputRoute::RetroGame&&left){
   constexpr std::string_view icons[]{"ANALOG_L_UP","ANALOG_L_DOWN","ANALOG_L_LEFT","ANALOG_L_RIGHT"};return icons[direction];
  }
  if(onFoot&&left&&right){
   constexpr std::string_view quest[]{"y_xb+ANALOG_R_UP","y_xb+ANALOG_R_DOWN","y_xb+ANALOG_R_LEFT","y_xb+ANALOG_R_RIGHT"};
   constexpr std::string_view index[]{"b_xb+ANALOG_R_UP","b_xb+ANALOG_R_DOWN","b_xb+ANALOG_R_LEFT","b_xb+ANALOG_R_RIGHT"};
   if(c.swappedSticks){
    constexpr std::string_view y[]{"y_xb+ANALOG_L_UP","y_xb+ANALOG_L_DOWN","y_xb+ANALOG_L_LEFT","y_xb+ANALOG_L_RIGHT"};
    constexpr std::string_view b[]{"b_xb+ANALOG_L_UP","b_xb+ANALOG_L_DOWN","b_xb+ANALOG_L_LEFT","b_xb+ANALOG_L_RIGHT"};
    return c.swappedFaces||c.profiles[0]==hands::Profile::Index?b[direction]:y[direction];
   }
   return c.profiles[0]==hands::Profile::Index?index[direction]:quest[direction];
  }
 }
 const bool vertical=token=="dpad_updown_xb"||token=="dpad_updown_ps4";
 const bool horizontal=token=="dpad_leftright_xb"||token=="dpad_leftright_ps4";
 if(vertical||horizontal){
  if(c.route==InputRoute::RetroGame&&left)return vertical?"L_UPDOWN":"L_LEFTRIGHT";
  if(onFoot&&left&&right){
   if(c.swappedSticks){
    if(c.swappedFaces||c.profiles[0]==hands::Profile::Index)return vertical?"b_xb+L_UPDOWN":"b_xb+L_LEFTRIGHT";
    return vertical?"y_xb+L_UPDOWN":"y_xb+L_LEFTRIGHT";
   }
   if(c.profiles[0]==hands::Profile::Index)return vertical?"b_xb+R_UPDOWN":"b_xb+R_LEFTRIGHT";
   return vertical?"y_xb+R_UPDOWN":"y_xb+R_LEFTRIGHT";
  }
 }
 if(c.swappedSticks){
  constexpr std::string_view pairs[][2]={{"L","R"},{"L_UPDOWN","R_UPDOWN"},{"L_LEFTRIGHT","R_LEFTRIGHT"},
   {"ANALOG_L_UP","ANALOG_R_UP"},{"ANALOG_L_DOWN","ANALOG_R_DOWN"},{"ANALOG_L_LEFT","ANALOG_R_LEFT"},
   {"ANALOG_L_RIGHT","ANALOG_R_RIGHT"},{"lt_xb","rt_xb"},{"ls_push","rs_push"}};
  for(auto& pair:pairs){if(token==pair[0])return pair[1];if(token==pair[1])return pair[0];}
 }
 return controllerPromptFace(token,c);
}
// Translate each ORIGINAL token once, including compound hints. Do not
// recursively remap the L3 emitted for Journal to the new focus direction.
// Keyboard labels, unknown symbols and native menu controls are unchanged.
inline bool wheelActionPrompt(uint32_t action,std::string_view symbol){
 return action==0xdd4416f9&&(symbol=="key_r"||nativePromptFace(symbol)==XINPUT_GAMEPAD_X);
}
inline bool shaftAction(const ControllerPromptContext& c,uint32_t action,std::string_view token){
 return c.active&&c.scriptedGameplay&&c.route==InputRoute::Gameplay&&action==0x0bb0d6c2&&nativePromptFace(token)==XINPUT_GAMEPAD_X;
}
inline bool remapControllerPrompt(std::string_view source,const ControllerPromptContext& c,std::span<char> output,uint32_t action=0,bool legacyJournal=false){
 if(!c.active||source.empty()||source.size()>=128||output.size()<128)return false;
 if(legacyJournal&&action==journalOpenAction&&c.route==InputRoute::CinematicActions&&knownPromptProfile(c.profiles[0])){
  const std::string_view icon=c.swappedSticks?"rs_push":"ls_push";
  std::copy(icon.begin(),icon.end(),output.begin());output[icon.size()]=0;return true;
 }
 if(shaftAction(c,action,source)&&knownPromptProfile(c.profiles[0])){
  const std::string_view icon=interactIcon(c);
  if(icon==source)return false;
  std::copy(icon.begin(),icon.end(),output.begin());output[icon.size()]=0;return true;
 }
 const bool meleeButton=meleeButtonRoute(c.route)&&knownPromptProfile(c.profiles[0])&&nativeMeleeButtonAction(action);
 if(c.swordDuel&&knownPromptProfile(c.profiles[0])&&action==0x83409d18&&source=="key_e"){
  const auto icon=controllerPromptFace("y_xb",c);
  std::copy(icon.begin(),icon.end(),output.begin());output[icon.size()]=0;return true;
 }
 if((c.route==InputRoute::Gameplay||c.route==InputRoute::CinematicActions||c.route==InputRoute::Puzzle)&&knownPromptProfile(c.profiles[1])){
  std::string_view icon;
  if(wheelActionPrompt(action,source)&&knownPromptProfile(c.profiles[0]))icon=c.swappedSticks?"R_UPDOWN":"L_UPDOWN";
  if(action==0x89335b6e&&source=="mouse_move")icon=c.swappedSticks?"L":"R";
  if(action==0xd57e9195&&source=="/ key_a key_d")icon=c.swappedSticks?"R_LEFTRIGHT":"L_LEFTRIGHT";
  if(!icon.empty()){std::copy(icon.begin(),icon.end(),output.begin());output[icon.size()]=0;return true;}
 }
 // The scripted action can build its hint during the cinema handoff.
 if(action==0x0c6a7b12&&source=="key_e"&&knownPromptProfile(c.profiles[0])&&
    (c.route==InputRoute::Cinema||c.route==InputRoute::CinematicActions||
     c.route==InputRoute::Gameplay||c.route==InputRoute::Combat)){
  const std::string_view symbol=c.swordDuel?controllerPromptFace("y_xb",c):interactIcon(c);
  std::copy(symbol.begin(),symbol.end(),output.begin());output[symbol.size()]=0;return true;
 }
 std::array<char,128> result{};size_t n{};bool changed{};
 for(size_t i=0;i<source.size();){
  if(source[i]==' '||source[i]=='+'){if(n+1>=result.size())return false;result[n++]=source[i++];continue;}
  const auto begin=i;while(i<source.size()&&source[i]!=' '&&source[i]!='+')++i;
  const auto token=source.substr(begin,i-begin);
  const auto mapped=meleeButton&&(nativePromptFace(token)==XINPUT_GAMEPAD_X||token=="key_f")
   ?interactIcon(c):controllerPromptToken(token,c);
  if(n+mapped.size()>=result.size())return false;
  for(char ch:mapped)result[n++]=ch;changed|=mapped!=token;
 }
 if(!changed)return false;
 std::copy_n(result.data(),n+1,output.data());return true;
}
// Called from the same route decision as MotionMapper. No renderer/player
// observation or locks inside the native Flash callback.
WORD publishControllerPromptContext(InputRoute,const hands::Snapshot&,uint64_t now,bool ropeContact=false,bool ledgeAction=false,bool meleeHint=false,NativeObjectIdentity actor={},bool scriptedGameplay=false,bool swordDuel=false,bool swapHands=false);
const char* currentPhysicalMeleeHint(uint64_t now);
uint64_t wheelPromptTick();
bool legacyJournalTutorial(NativeObjectIdentity actor,NativeObjectIdentity camera,uint64_t session,uint64_t bindings);
void installControllerPrompts();
}
