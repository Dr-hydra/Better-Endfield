// Run the desktop slot's production grounder with recorded floor levels and
// synthetic foot motion. No game, animator or physics engine is required.
#define BE_EIEM_SLOT 0
#include "../../modules/camera/eiem/eiem_slot.inc"
#include "test_support.h"

int main() {
    using namespace eiem_slot_0;
    auto& rig=s_ghostRig;
    auto& ground=rig.grounder;
    g_beAllowMovement=true;
    rig.anchorValid=true;
    rig.anchorRotation={0,0,0,1};
    rig.leftLegLength=rig.rightLegLength=.7909f;
    rig.terrainConfig=DirectVmdBuildTerrainConfig(rig.leftLegLength);
    rig.nodes[GhostRig_NodeIndex(DirectVmdBoneId::LowerBody)].bind.worldPosition={0,.946121f,0};
    constexpr float high=2.364780f, low=1.035651f, clearance=.155221f;
    int frame=0;
    float travel=0;
    const auto step=[&](float root,float floor,float lift=0.f,bool paused=false) {
        ++frame;
        rig.anchorPosition={0,root,0};
        rig.lastDesiredRootValid=true;
        rig.lastDesiredRootPosition={travel,root+rig.terrainState.rootOffset,0};
        rig.lastDesiredRootRotation=rig.anchorRotation;
        rig.lastSamplePlayback=paused?DirectVmdPlaybackState::Paused:DirectVmdPlaybackState::Playing;
        if (!paused) rig.lastSourceFrame+=.5;
        ground.cachedSourceFrame=rig.lastSourceFrame;
        for(int i=0;i<2;++i) {
            rig.terrainAnkleClearance[i]=clearance;
            auto& leg=rig.legs[i];
            leg.reach.valid=leg.effectiveIkEnabled=true;
            leg.reach.desiredTarget={travel+(i?.08f:-.08f),root+.185f+(i?0:lift),.02f};
            ground.cachedFootPhysicsPlaneFrame[i]=frame;
            ground.cachedFootPhysicsPlane[i].valid=true;
            ground.cachedFootPhysicsPlane[i].height=floor;
        }
        GhostRig_UpdateGrounderHybridTerrain(frame,true,true);
        return rig.terrainFrame.feet[0].desiredTarget.y-root;
    };
    for(int i=0;i<45;++i) step(high,high);
    const float planted=step(high,high);
    const float dropped=step(low,high); // Previous sample is still on the upper floor.
    float settled=0;
    for(int i=0;i<60;++i)settled=step(low,low);
    CHECK(nearly(planted,clearance,.002f));
    CHECK(nearly(dropped,planted,.002f) && nearly(settled,planted,.002f));
    // Even a paused dance follows a moving actor without inventing a lift.
    CHECK(nearly(step(high,high,0,true),planted,.002f));
    CHECK(nearly(step(high,high),planted,.002f));
    CHECK(std::fabs(ground.authoredVerticalVelocity[0])<.001f);
    const float previousOffset=rig.terrainState.rootOffset;
    const float raised=step(low,low,.25f);
    CHECK(nearly(ground.authoredLift[0],.25f,.001f));
    CHECK(nearly(raised,planted+previousOffset+.25f,.001f));
    CHECK(raised>planted+.2f && nearly(rig.terrainFrame.feet[1].desiredTarget.y-low,planted,.002f));
    // Uneven ground can change slowly as well. The root supplies all the
    // vertical travel, so neither foot should retain height from the ramp.
    for (int i=0;i<60;++i) step(low,low);
    float maxError=0;
    for (int i=0;i<180;++i) {
        const float y=low+(high-low)*float(i)/179;
        maxError=(std::max)(maxError,std::fabs(step(y,y)-planted));
    }
    CHECK(maxError<.002f);
    // In a fixed formation a physical step must still raise a planted foot.
    GhostRig_ResetPhase7TerrainState();
    g_beAllowMovement=false;
    for(int i=0;i<45;++i)step(low,low);
    for(int i=0;i<60;++i){travel+=.01f;settled=step(low,low+.2f);}
    CHECK(nearly(settled,planted+.2f,.01f));
    std::cout << "PASS moving foot grounding, lift, pause, fixed formation: " << checks << " checks\n";
}
