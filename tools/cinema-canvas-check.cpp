#include "cinema_canvas.hpp"
#include "input/menu_pointer_policy.hpp"
#include "cinema/cinema_projection.hpp"
#include <cstdio>
#include <cstdlib>
#include <cmath>

static void require(bool ok,const char* what){if(!ok){std::fprintf(stderr,"FAIL: %s\n",what);std::exit(1);}}
static bool close(float a,float b){return std::abs(a-b)<.001f;}
int main(){
 using thief::cinemaCanvasRect;using thief::CinemaCanvasRect;
 // Recorded simulator and Quest target sizes, plus desktop/ultrawide. Missing
 // metadata is normal during startup, manual menus and loading transitions.
 require(cinemaCanvasRect(2064,2208)==CinemaCanvasRect{0,523,2064,1161},"simulator menu is a widescreen band");
 require(cinemaCanvasRect(3104,3224)==CinemaCanvasRect{0,739,3104,1746},"Quest pause/loading band");
 require(cinemaCanvasRect(2496,2688)==CinemaCanvasRect{0,642,2496,1404},"runtime-sized band");
 require(cinemaCanvasRect(1920,1080)==CinemaCanvasRect{0,0,1920,1080},"native 16:9 is unchanged");
 require(cinemaCanvasRect(3440,1440)==CinemaCanvasRect{440,0,2560,1440},"ultrawide UI uses centred authoring area");
 require(cinemaCanvasRect(2160,2160)==CinemaCanvasRect{0,472,2160,1215},"square source cannot make square panel");
 const auto expected=cinemaCanvasRect(2496,2688);
 for(const std::array<uint32_t,4> native:{
  std::array<uint32_t,4>{3104,3224,3104,1746}, // previous resolution
  {2496,2688,2496,2688}, // full eye extent mistaken for UI
  {2496,2688,0,1404}, {2496,2688,5000,1404},
  {2496,2688,1920,1080}}) // plausible aspect, wrong authoring size
  require(cinemaCanvasRect(2496,2688,native)==expected,"invalid/stale native extent falls back safely");
 require(cinemaCanvasRect(3105,3225,{3105,3225,3105,1746})==CinemaCanvasRect{0,739,3105,1746},"native integer rounding retained");
 require(cinemaCanvasRect(0,1080)==CinemaCanvasRect{}&&cinemaCanvasRect(1920,0)==CinemaCanvasRect{},"empty source rejected");
 require(cinemaCanvasRect(UINT32_MAX,UINT32_MAX)==CinemaCanvasRect{},"XR signed coordinate limits");

 // LoadingScreen::Update uses 1280x720 units over the full target. Its
 // bottom-right spinner was outside the cropped band on the actual Quest
 // extent2496x2688 (native y615 -> pixel2296, while the band ends at2046).
 require(615.f/720.f*2688>expected.y+expected.height,"recorded loading path reproduces clipped indicator");
 const CinemaCanvasRect alternate{1030,520,128,128};
 require((alternate.y+alternate.height)*2688/720>expected.y+expected.height,
         "unmapped TLL alternate loading draw crosses the bottom of the Quest canvas");
 require(thief::loadingIndicatorRect(2496,2688,alternate)==CinemaCanvasRect{1030,444,128,67},
         "alternate TLL draw fits the exact Quest R248 canvas");
 for(auto size:{std::array<uint32_t,2>{2496,2688},{2064,2208},{3104,3224},{1920,1080},{3440,1440}}){
  const auto canvas=cinemaCanvasRect(size[0],size[1]);
  const auto r=thief::loadingIndicatorRect(size[0],size[1],{1030,520,128,128});
  const float x=float(r.x)*size[0]/1280.f,y=float(r.y)*size[1]/720.f;
  const float w=float(r.width)*size[0]/1280.f,h=float(r.height)*size[1]/720.f;
  require(x>=canvas.x&&y>=canvas.y&&x+w<=canvas.x+canvas.width&&y+h<=canvas.y+canvas.height,"complete loading indicator inside 16:9 canvas");
  require(std::abs((x-canvas.x)/canvas.width-1030.f/1280)<.004f&&std::abs((y-canvas.y)/canvas.height-520.f/720)<.004f,"loading indicator retains native widescreen position");
  require(std::abs(w/h-1)<.025f,"loading ring stays circular after integer UI rounding");
 }
 require(thief::loadingIndicatorRect(1920,1080,{1030,520,128,128})==CinemaCanvasRect{1030,520,128,128},"native widescreen indicator unchanged");
 require(thief::loadingIndicatorRect(0,2688,{1030,520,128,128})==CinemaCanvasRect{}&&
  thief::loadingIndicatorRect(2496,2688,{UINT32_MAX,520,128,128})==CinemaCanvasRect{},"invalid loading geometry rejected");
 require(!thief::loadingScreenPhase(0,0,0)&&!thief::loadingScreenPhase(0,5,0)&&!thief::loadingScreenPhase(1,UINT32_MAX,1),"inactive and corrupt loading states rejected");
 require(thief::loadingScreenPhase(1,0,0)&&thief::loadingScreenPhase(1,2,1)&&thief::loadingScreenPhase(0,4,1),"loading request, visible load and fade-out retained");

 // A point at 25%/75% on the visible UI must reach that same pixel in the
 // game's full target. This covers both mono pause and separately drawn title
 // UI, including horizontal crops; full-texture pointer mapping would fail.
 for(auto size:{std::array<uint32_t,2>{2064,2208},{3104,3224},{1920,1080},{3440,1440}}){
  const auto r=cinemaCanvasRect(size[0],size[1]);
  for(float u:{0.f,.25f,.5f,1.f})for(float v:{0.f,.75f,1.f}){
   const float px=circle::motor::imageCoordinate(u,float(r.x),float(r.width),float(size[0]))*size[0];
   const float py=circle::motor::imageCoordinate(v,float(r.y),float(r.height),float(size[1]))*size[1];
   require(close((px-r.x)/r.width,u)&&close((py-r.y)/r.height,v),"pointer/cropped image roundtrip");
   require(px>=r.x&&px<=r.x+r.width&&py>=r.y&&py<=r.y+r.height,"UI pointer stays in authored area");
  }
  require(close(float(r.x)+r.width*.5f,size[0]*.5f)||close(float(r.x)+r.width*.5f,size[0]*.5f-.5f),"horizontal centring");
  require(close(float(r.y)+r.height*.5f,size[1]*.5f)||close(float(r.y)+r.height*.5f,size[1]*.5f-.5f),"vertical centring");
 }
 // Film/title background optics use the same 16:9 plane as menu input and UI.
 const float tx=.6f,ty=tx/thief::cinemaCanvasAspect;
 for(float eye:{-.032f,.032f}){
  const auto f=circle::motor::cinemaFrustum(tx,ty,3.2f,eye,0);
  require(f.has_value(),"stereo cinema optics valid");
  require(close((std::tan((*f)[1])-std::tan((*f)[0]))/(std::tan((*f)[2])-std::tan((*f)[3])),16.f/9.f),"both stereo panels preserve authored aspect");
 }
 std::puts("PASS cinema canvas: menu/loading/pause extents, stale metadata, stereo optics, pointer alignment");
}
