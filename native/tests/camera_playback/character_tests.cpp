#include "../../shared/motion/character_pose.h"
#include "../../shared/motion/pose_lease_registry.h"
#include "test_support.h"
#include <atomic>
#include <thread>
#include <vector>
using namespace BetterEndfieldNext;
using namespace CharacterPose;
int main() {
    Clock clock;double t=-1;clock.Start(1,2,false);
    CHECK(clock.Advance(2,t)&&nearly(t,1));clock.Pause(true,2);
    CHECK(clock.Advance(20,t)&&nearly(t,1));clock.Pause(false,20);
    CHECK(clock.Advance(30,t)&&nearly(t,2));CHECK(!clock.Advance(31,t));
    clock.Start(1,0,false);CHECK(clock.Advance(1,t)&&t==0);CHECK(!clock.Advance(2,t));
    clock.Start(0,2,true);CHECK(clock.Advance(11,t)&&nearly(t,1));CHECK(!clock.Advance(10,t));CHECK(!clock.Advance(NAN,t));
    Motion::PoseLeaseRegistry leases;
    auto root=reinterpret_cast<void*>(0x1234);auto token=leases.Acquire(root,"camera");
    CHECK(token);CHECK(!leases.Acquire(root,"actions"));CHECK(!leases.Acquire(root,"camera"));
    CHECK(!leases.Release(root,"actions",token));CHECK(!leases.Release(root,"camera",token+1));CHECK(leases.Owns(root,"camera",token));
    CHECK(leases.Release(root,"camera",token));auto next=leases.Acquire(root,"actions");CHECK(next&&next!=token);
    CHECK(!leases.Release(root,"camera",token));CHECK(leases.Release(root,"actions",next));
    CHECK(!leases.Acquire(nullptr,"x"));CHECK(!leases.Acquire(root,""));
    std::atomic<int> inside{0},wins{0},violations{0};std::vector<std::thread> workers;
    for(int i=0;i<8;++i)workers.emplace_back([&]{for(int k=0;k<1000;++k){auto lease=leases.Acquire(root,"worker");if(!lease)continue;
        if(inside.fetch_add(1)!=0)++violations;++wins;inside.fetch_sub(1);leases.Release(root,"worker",lease);}});
    for(auto& w:workers)w.join();CHECK(wins>0);CHECK(violations==0);
    std::cout<<"PASS character clock and cross-module lease policy: "<<checks<<" checks\n";
}
