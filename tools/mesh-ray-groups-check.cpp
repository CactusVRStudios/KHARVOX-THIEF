#include "mesh_ray_groups.hpp"
#include <array>
#include <cstdio>
#include <stdexcept>

using namespace thief;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
constexpr uintptr_t pool=0x10000, worker=0x20000;
struct Batch {
    std::array<MeshRayGroup,16> groups{};
    std::array<MeshRayJob,16> jobs{};
    void group(size_t i,size_t start,uint32_t count){
        groups[i]={count,0,pool+0x50*start};
        jobs[i].worker=worker;
        jobs[i].argument=reinterpret_cast<uintptr_t>(&groups[i]);
    }
    unsigned bound(size_t count,size_t records){
        return boundMeshRayGroups(groups.data(),jobs.data(),count,pool,records,worker);
    }
};
}
int main(){try{
    for(bool grouped:{true,false}){
        require(meshRayAction(grouped,0,0)==(grouped?MeshRayAction::EndGroup:MeshRayAction::NoHit),
                "missing tree must be handled before table lookup");
        require(meshRayAction(grouped,pool,0)==MeshRayAction::NoHit,"missing virtual table");
        require(meshRayAction(grouped,pool,worker)==MeshRayAction::Cast,"available geometry must still be queried");
    }
    Batch batch;
    for(size_t i=0;i<16;++i)batch.group(i,i*256,256);
    require(batch.bound(16,4096)==0,"full native batch changed");
    batch.group(0,0,0);batch.group(1,3,1);
    require(batch.bound(2,8)==0 && batch.groups[0].count==0 && batch.groups[1].count==1,
            "a short group must never gain work");
    // The three R269 workers reached one record at local indices 104, 103, 102.
    // Start offsets are relative. Actual counts and the last end were not saved.
    batch.group(0,0,105);batch.group(1,1,104);batch.group(2,2,103);
    require(batch.bound(3,104)==3,"overlaps or last record outside submission retained");
    require(batch.groups[0].count==1 && batch.groups[1].count==1 && batch.groups[2].count==102,
            "incorrect partition");
    require(batch.bound(3,104)==0,"correction is not idempotent");
    batch.group(0,0,15);batch.group(1,5,15);
    batch.jobs[1].worker++;
    require(batch.bound(2,20)==0 && batch.groups[0].count==15,"mixed jobs modified");
    batch.group(1,5,15);batch.jobs[1].argument=0;
    require(batch.bound(2,20)==0 && batch.groups[0].count==15,"foreign arguments modified");
    for(auto first:{pool-1,pool,pool+1,pool+20*0x50}){
        batch.group(1,5,15);batch.groups[1].first=first;
        require(batch.bound(2,20)==0 && batch.groups[0].count==15,"invalid boundaries partially applied");
    }
    require(!batch.bound(17,20) && !batch.bound(0,0) && !batch.bound(1,4097),"native limits");
    std::puts("Mesh rays: grouped and single dispatch, null trees and missing tables, native batch bounds passed.");
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
