// Exercise the same non-preemptive lease checks on both platforms, without
// opening the game. The host shim supplies the non-Windows API surface.
#include "../../modules/actions/module.cpp"
extern "C" const BE_PoseLeaseApiV1* BE_CALL BetterEndfieldNext_GetPoseLeaseApiV1();
#include "test_support.h"
using namespace BetterEndfieldNext;
using namespace BetterEndfieldNext::Actions;
static int freed=0,invokes=0;
static void BE_CALL Free(void*,uint32_t){++freed;}
static void* BE_CALL InvokeUnexpected(void*,const void*,void*,void**,void**){++invokes;return nullptr;}
int main() {
    BE_HostApiV2 host{};host.gchandle_free=Free;host.runtime_invoke=InvokeUnexpected;g_host=&host;
    const auto* api=BetterEndfieldNext_GetPoseLeaseApiV1();
#if defined(__ANDROID__)
    ResolvePoseLeases();
    CHECK(g_pose_leases==api);
#else
    g_pose_leases=api;g_pose_lease_ready=true;
#endif
    CHECK(BetterEndfieldNext_ActionsPoseLeaseVersionV1()==1);
    auto root=reinterpret_cast<void*>(42);
    auto lease=api->acquire(root,kId);
    PoseOwner owner;owner.root=root;owner.lease=lease;owner.root_pin=10;
    FreePoseOwner(owner);CHECK(!api->owns(root,kId,lease));CHECK(freed==1);
    lease=api->acquire(root,kId);g_pose_owner.root=root;g_pose_owner.lease=lease;g_pose_owner.root_pin=11;
    ReleasePoseOverlay(false);CHECK(!api->owns(root,kId,lease));CHECK(freed==2);
    // A stale session must neither restore the new writer's bones nor release its lease.
    auto old=api->acquire(root,kId);CHECK(api->release(root,kId,old));auto next=api->acquire(root,"camera");
    g_pose_owner.root=root;g_pose_owner.lease=old;g_pose_owner.component=reinterpret_cast<void*>(1);
    ReleasePoseOverlay(true);CHECK(api->owns(root,"camera",next));CHECK(invokes==0);
    g_pose_owner.root=root;g_pose_owner.lease=old;g_pose_owner.component=reinterpret_cast<void*>(1);
    g_game_thread=GetCurrentThreadId();ApplyPoseOverlay(g_pose_owner.component,0.1f);
    CHECK(!g_pose_owner.root);CHECK(invokes==0);CHECK(api->owns(root,"camera",next));
    QualityRoot quality;quality.root=root;quality.lease=old;
    CHECK(!QualityRootOwned(quality));FreeQualityRoot(quality);
    CHECK(api->owns(root,"camera",next));
    CHECK(api->release(root,"camera",next));
    quality.root=root;quality.lease=api->acquire(root,kId);
    CHECK(QualityRootOwned(quality) && !api->acquire(root,"camera"));
    auto other=reinterpret_cast<void*>(43);
    auto second=api->acquire(other,"camera");CHECK(second);
    FreeQualityRoot(quality);CHECK(api->owns(other,"camera",second));
    CHECK(api->release(other,"camera",second));
    g_pose_lease_ready=false;CHECK(BetterEndfieldNext_ActionsPoseLeaseVersionV1()==0);g_host=nullptr;
    std::cout<<"PASS production Actions lease release and stale-writer guards: "<<checks<<" checks\n";
}
