#include "cinema_continuity.hpp"
#include "cinema_aircraft.hpp"
#include "cinema_trace.hpp"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <thread>
#include <atomic>
void logf(const char*,...){}
namespace {unsigned checks{};void expect(bool b,const char* name){++checks;if(!b){std::cerr<<"FAIL: "<<name<<'\n';std::exit(1);}}}
int main(){
 using namespace thief;
 CinemaAircraftDraw aircraft;unsigned reads{};
 auto vehicle=[&]{++reads;return "seaplane-u4-fma";};
 aircraft.observe(0x2000,vehicle);
 aircraft.begin(0x1000);aircraft.observe(0x2000,vehicle);
 expect(reads==0,"other frame params and inactive draws do not inspect assets");
 aircraft.observe(0x1000,[]{return "hero-shirt";});
 aircraft.observe(0x1000,vehicle);aircraft.observe(0x1000,vehicle);
 expect(aircraft.finish()&&reads==1,"first matching plane mesh retires only this eye");
 aircraft.begin(0x1000);expect(!aircraft.finish(),"reused frame params do not retain plane");
 expect(cinemaSeaplaneMesh("pmCollection0.art/objects/vehicles/sea-plane/geometry/seaplane-u4-fma-background.ma|seaplane_geo_bg|interior_non_moviing_parts|sco_plane_wall"),"rigid cabin");
 expect(cinemaSeaplaneMesh("pmCollection0.seaplane-u4-lod2")&&cinemaSeaplaneMesh("seaplane-u4"),"animated plane and streamed LOD");
 expect(!cinemaSeaplaneMesh(nullptr)&&!cinemaSeaplaneMesh("seaplane-u4-far")&&!cinemaSeaplaneMesh("seaplane-u4-fma-other"),"unrelated mesh");
 StereoRouteIdentity film{0x1000,42,2};
 for(unsigned i=0;i<20;++i)expect(!stereoRouteChanged(true,true,film,film),"controller replacements retain presentation epoch");
 expect(stereoRouteChanged(true,true,{0x1000,43,2},film),"generation changes invalidate");
 expect(stereoRouteChanged(true,true,{0x2000,42,2},film),"owner changes invalidate");
 expect(stereoRouteChanged(true,true,{0x1000,42,1},film),"gameplay route invalidates");
 expect(stereoRouteChanged(false,true,film,film),"loss of valid rig invalidates");
 expect(!stereoWaitInvalidated(true,17,17),"valid wait retained");
 expect(stereoWaitInvalidated(false,17,17),"invalid rig ends wait");
 expect(stereoWaitInvalidated(true,18,17),"new epoch ends old wait");
 float p[16]{},w[16]{};p[0]=-1.25f;p[5]=1.8f;p[10]=1.001f;p[11]=1;p[14]=-.1f;w[0]=w[5]=w[10]=w[15]=1;
 float q[16],v[16];memcpy(q,p,sizeof p);memcpy(v,w,sizeof w);
 auto check=[&]{return cinemaHistory(p,q,w,v,1);};
 expect(check().reuse,"stable camera retains history");
 q[0]=std::nextafter(q[0],0.f);expect(check().reuse,"single ULP projection drift retains history");
 q[0]=p[0]*1.015f;q[5]=p[5]*1.015f;v[12]=.12f;expect(check().reuse,"gradual zoom and dolly retain history");
 q[0]=p[0]*1.2f;expect(check().reason==CinemaHistoryReason::LensCut,"lens cut resets");
 memcpy(q,p,sizeof p);v[12]=1.2f;expect(check().reason==CinemaHistoryReason::CameraCut,"position cut resets");
 memcpy(v,w,sizeof w);v[0]=v[10]=std::cos(.5f);v[2]=-std::sin(.5f);v[8]=std::sin(.5f);expect(check().reason==CinemaHistoryReason::CameraCut,"rotation cut resets");
 memcpy(v,w,sizeof w);q[14]=-.2f;expect(check().reason==CinemaHistoryReason::DepthChange,"near/depth change resets");
 memcpy(q,p,sizeof p);q[8]=.2f;expect(check().reason==CinemaHistoryReason::LensCut,"off-axis cut resets");
 q[8]=std::numeric_limits<float>::quiet_NaN();expect(!check().reuse,"NaN projection refused");
 memcpy(q,p,sizeof p);v[0]=2;expect(!check().reuse,"nonrigid world refused");
 auto b=std::make_unique<CinemaTraceBuffer>();std::vector<CinemaEvent> out;out.reserve(CinemaTraceBuffer::capacity);
 b->observe(1,100);CinemaEvent e;e.tick=100;b->record(e);e.tick=800;b->record(e);
 expect(b->observe(2,1000),"film entry triggers");expect(b->clip.size()==1&&b->clip[0].tick==800,"500ms preroll");
 expect(!b->observe(1,2000)&&!b->observe(2,3000)&&b->deadline==9000,"route churn does not extend capture");
 e.tick=4000;for(size_t i=0;i<10000;++i)b->record(e);
 expect(b->clip.size()==8192&&b->dropped==1809,"bounded event capacity");
 expect(!b->take(8999,false,out)&&b->take(9000,false,out)&&out.size()==8192,"bounded capture duration");
 expect(b->clip.capacity()>=8192,"swap preserves hot-path reserved capacity");
 expect(b->observe(1,9100),"film exit triggers next clip");expect(b->take(9200,true,out),"stop flushes partial clip");
 for(unsigned i=2;i<32;++i){expect(b->observe((i%2)?1:2,10000+i*10000),"subsequent transition capture");expect(b->take(10001+i*10000,true,out),"subsequent flush");}
 expect(!b->observe(2,400000)&&b->sequence==32,"session capped at 32 files");
 // Exercise actual asynchronous recorder with concurrent render/XR producers.
 const auto dir=std::filesystem::temp_directory_path()/(L"thief-cinema-r058-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
 std::filesystem::create_directory(dir);const auto path=dir/L"run-test.log";SetEnvironmentVariableW(L"THIEF_LOG",path.c_str());SetEnvironmentVariableW(L"THIEF_CINEMA_TRACE",L"1");
 startCinemaTrace();e={};e.kind=CinemaEventKind::Scene;cinemaTraceScene(1,e);cinemaTraceScene(2,e);
 std::thread render([]{CinemaEvent x;x.kind=CinemaEventKind::Render;for(unsigned i=0;i<1500;++i){x.frame=i+1;cinemaTrace(x);}});
 std::thread xr([]{CinemaEvent x;x.kind=CinemaEventKind::Xr;for(unsigned i=0;i<1500;++i){x.frame=i+1;cinemaTrace(x);}});
 render.join();xr.join();stopCinemaTrace();unsigned csvs{};size_t rows{};
 for(const auto& f:std::filesystem::directory_iterator(dir)){expect(f.path().extension()==L".csv","only trace output generated");++csvs;std::ifstream in(f.path());std::string line;while(std::getline(in,line)){if(!line.empty()&&std::isdigit(static_cast<unsigned char>(line[0])))++rows;}}
 expect(csvs==1&&rows==3002,"concurrent recorder persists all events at shutdown");
 std::cout<<"PASS "<<checks<<" cinema transition/trace checks; fixture="<<dir.string()<<'\n';
}
