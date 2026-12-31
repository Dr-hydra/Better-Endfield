// Exercise the production restoration/finish paths with a minimal managed API
// double. This is not a simulation of Unity particle rendering or the game.
#include "module.cpp"
#include <cstdlib>
#include <vector>
using namespace BetterEndfieldNext::Actions;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (false)
namespace {
struct Particle { bool alive = true; bool loop = true; float duration = 2.5f; int stops = 0; };
std::vector<uint32_t> freed;
int unity_calls = 0, finish_calls = 0, stop_calls = 0;
int follow_calls = 0, action_calls = 0, mesh_calls = 0;
float duration_delta = -1;
Particle* enumerated_particle = nullptr;
const char* effect_name = nullptr;
int visual_identity = 0, visual_handle = 0, visual_other = 0;
void* action_handle = &visual_handle;
unsigned visual_logic = 20;
int visual_actor = 4;
float visual_delay = 1.5667f;
bool moving = true, airborne = false;
bool main_character = true, visual_metadata_error = false;
bool animator_loop = false;
MethodId failing_method = MethodCount;
bool invoke_returns_null = false;
int state_loop_calls = 0, mono_posts = 0, entity_posts = 0;
uint32_t flying_stop = 772;
bool reject_entity_hook = false;
const char* perform_id = "CharIntPerform_Liino_Spdash";
Particle* finish_particle = nullptr;
void* BE_CALL InvokeFake(void*, const void* method, void* instance, void** args, void** exception) {
    *exception = nullptr;
    ++unity_calls;
    auto id = static_cast<MethodId>(reinterpret_cast<uintptr_t>(method) - 1);
    if (id == StateLoop) ++state_loop_calls;
    if (id == failing_method) {
        if (!invoke_returns_null) *exception = &visual_other;
        return nullptr;
    }
    auto* p = static_cast<Particle*>(instance);
    switch (id) {
    case AudioHash: return &flying_stop;
    case AudioMonoComponent: return &visual_identity;
    case GetEntity: case GetCharCtrl: case GetMovement: case GetGait:
    case GetBlackboard: case GetAnimator: case CurrentState: return &visual_identity;
    case EntityValid: { static bool yes = true; return &yes; }
    case IsMain: return &main_character;
    case VisualPerformId:
        if (visual_metadata_error) { *exception = &visual_other; return nullptr; }
        return const_cast<char*>(instance == &visual_handle ? perform_id : "OtherPerform");
    case VisualPerformEntity: return &visual_identity;
    case Moving: return &moving;
    case Airborne: return &airborne;
    case IsDead: case InTransition: { static bool no = false; return &no; }
    case StateLoop: return &animator_loop;
    case MoveMode: return &g_dash_mode;
    case GaitValue: return &g_sprint;
    case StateHash: return &g_hashes[0];
    case StateTime: { static float time = .5f; return &time; }
    case StateLength: { static float length = 173.f/60; return &length; }
    case EffectObject: return p;
    case EffectName: return const_cast<char*>(effect_name);
    case ComponentsInChildren: return enumerated_particle;
    case ArrayLength: { static int count = 1; return &count; }
    case ArrayItem: return enumerated_particle;
    case EffectManualFollow: ++follow_calls; return nullptr;
    case UnityAlive: return &static_cast<Particle*>(args[0])->alive;
    case ParticleMain: return p;
    case ParticleLoop: return &p->loop;
    case ParticleDuration: return &p->duration;
    case ParticlePlay: return nullptr;
    case ParticleStop: ++p->stops; return nullptr;
    case ParticleSetLoop: p->loop = *static_cast<bool*>(args[0]); return nullptr;
    case ParticleSetDuration: p->duration = *static_cast<float*>(args[0]); return nullptr;
    default: CHECK(false); return nullptr;
    }
}
void* BE_CALL UnboxFake(void*, void* value) { return value; }
int BE_CALL CopyStringFake(void*, const void* value, char* output, size_t capacity) {
    return std::snprintf(output, capacity, "%s", static_cast<const char*>(value));
}
void BE_CALL FreeFake(void*, uint32_t handle) { freed.push_back(handle); }
uint32_t BE_CALL PinFake(void*, void*, int) { return 101; }
void* BE_CALL FieldFake(void*, const void* field, void*) {
    switch (static_cast<FieldId>(reinterpret_cast<uintptr_t>(field) - 1)) {
    case Request: return &visual_identity;
    case RequestHandle: return &visual_handle;
    case VisualActionHandle: return action_handle;
    case VisualActionData: return &visual_identity;
    case ActionLogic: return &visual_logic;
    case ActionIndex: return &visual_actor;
    case ActionDelay: return &visual_delay;
    default: CHECK(false); return nullptr;
    }
}
void __fastcall ActionFake(void*, const void*) { ++action_calls; }
void __fastcall MeshFake(void*, void*, int, bool, const void*) { ++mesh_calls; }
void __fastcall FinishFake(void*, bool, bool, const void*) {
    ++finish_calls;
    CHECK(!finish_particle->loop && finish_particle->duration == 5.0f);
}
void __fastcall StopFake(void*, const void*) { ++stop_calls; }
void __fastcall DurationFake(void*, float delta, const void*) { duration_delta = delta; }
void __fastcall MonoFake(void*,uint32_t,float,const void*){++mono_posts;}
uint32_t __fastcall EntityFake(void*,uint32_t hash,int,void*,void*,const void*){
    CHECK(hash==flying_stop);++entity_posts;return 1;
}
void* BE_CALL StringFake(void*,const char* name) {
    CHECK(std::strcmp(name,kCharacters[0].flying_stop_event)==0);
    return const_cast<char*>(name);
}
uint32_t FlagsFake(const void* method,uint32_t*) {
    const auto id=static_cast<MethodId>(reinterpret_cast<uintptr_t>(method)-1);
    return id==AudioEntityPost || id==AudioHash ? 0x10u : 0;
}
BE_Result BE_CALL ResolveMethodFake(void*,const BE_MethodDescriptorV1* desc,BE_ResolvedMethodV1* result) {
    for(int i=0;i<MethodCount;++i)if(&g_methods[i].desc==desc) {
        if(i==failing_method)return BE_Result_NotFound;
        auto* code=reinterpret_cast<void*>(uintptr_t(i+1));*result={code,code};return BE_Result_Ok;
    }
    return BE_Result_NotFound;
}
BE_Result BE_CALL ResolveFieldFake(void*,const BE_FieldDescriptorV1* desc,BE_ResolvedFieldV1* result) {
    for(int i=0;i<FieldCount;++i)if(&g_fields[i].desc==desc) {
        result->field_info=reinterpret_cast<void*>(uintptr_t(i+1));return BE_Result_Ok;
    }
    return BE_Result_NotFound;
}
BE_Result BE_CALL InstallFake(void*,const char*,void* target,void*,void** original) {
    if(target==g_methods[AudioEntityPost].resolved.method_pointer){
        if(reject_entity_hook)return BE_Result_Failed;
        *original=reinterpret_cast<void*>(&EntityFake);
    } else {
        CHECK(target==g_methods[AudioMonoPost].resolved.method_pointer);
        *original=reinterpret_cast<void*>(&MonoFake);
    }
    return BE_Result_Ok;
}
void CheckAudio(BE_HostApiV2& host) {
    host.resolve_method=ResolveMethodFake;host.resolve_field=ResolveFieldFake;
    host.create_hook=InstallFake;host.string_new=StringFake;
    g_audio_none=0;
    failing_method=StateHash;CHECK(!ResolveActionContracts(&host));
    failing_method=AudioHash;CHECK(ResolveActionContracts(&host));InstallActionAudio(FlagsFake);
    CHECK(!g_audio_entity && g_audio_mono && !g_flying_stop_hashes[0]);
    CHECK(g_pose_contract && g_liino_clean_contract && g_methods[JsspsiStopSound].resolved.method_info);
    failing_method=MethodCount;CHECK(ResolveActionContracts(&host));
    failing_method=AudioHash;InstallActionAudio(FlagsFake); // failed managed hash lookup
    CHECK(!g_audio_entity && !g_flying_stop_hashes[0]);
    failing_method=MethodCount;reject_entity_hook=true;InstallActionAudio(FlagsFake);
    CHECK(!g_audio_entity && g_audio_mono && g_flying_stop_hashes[0]==flying_stop);
    CHECK(Configure("enabled=true\n")==BE_Result_Ok);
    g_session.component=g_session.entity=&visual_identity;g_session.handle=&visual_handle;
    g_session.profile=&kCharacters[0];g_session.policy.active=true;g_session.config=g_config.load();
    AudioMonoDetour(&visual_identity,flying_stop,0,nullptr);
    CHECK(mono_posts==1 && !g_session.deferred_flying_stop); // no usable restore path
    reject_entity_hook=false;InstallActionAudio(FlagsFake);
    CHECK(g_audio_entity && g_audio_mono);
    AudioMonoDetour(&visual_identity,flying_stop,0,nullptr);
    CHECK(g_session.deferred_flying_stop && mono_posts==1 && entity_posts==0);
    Cancel("test",false);Cancel("again",false);
    CHECK(entity_posts==1); // exact owned stop, re-posted once
}
EffectHold Held(Particle& p, void* instance) {
    EffectHold e;
    e.object = instance; e.root = 102; e.prepared = true; e.count = 1;
    e.particles[0] = {&p, 101, false, 5.0f};
    return e;
}
}
int main() {
    BE_HostApiV2 host{};
    host.runtime_invoke = &InvokeFake;
    host.object_unbox = &UnboxFake;
    host.copy_managed_string = &CopyStringFake;
    host.gchandle_free = &FreeFake;
    host.gchandle_new = &PinFake;
    host.field_get_value_object = &FieldFake;
    g_host = &host;
    g_game_thread = GetCurrentThreadId();
    g_dash_mode=20;g_sprint=2;g_hashes[0]=123;g_hashes[1]=456;
    CheckAudio(host);
    int identity = 0, unrelated = 0;
    // Read the real production frame path with the diagnostic contract present,
    // stripped, throwing, or returning no boxed value. Core failures still stop it.
    g_hashes[0] = 123; g_hashes[1] = 456;
    Frame frame;
    int state_hash = 0;
    CHECK(ReadFrame(&identity, frame, state_hash) && frame.clip_loop == 0);
    animator_loop = true;
    CHECK(ReadFrame(&identity, frame, state_hash) && frame.clip_loop == 1);
    auto loop_method = g_methods[StateLoop].resolved;
    g_methods[StateLoop].resolved = {};
    int calls_before = state_loop_calls;
    CHECK(ReadFrame(&identity, frame, state_hash) && frame.clip_loop == -1);
    CHECK(state_loop_calls == calls_before && state_hash == 123 && frame.current_special);
    CHECK(frame.time == .5f && frame.length > 0);
    CHECK(std::strcmp(ClipLoopText(frame.clip_loop), "unknown") == 0);
    g_methods[StateLoop].resolved = loop_method;
    for (bool null_result : {false, true}) {
        invoke_returns_null = null_result;
        failing_method = StateLoop;
        CHECK(ReadFrame(&identity, frame, state_hash) && frame.clip_loop == -1);
        for (MethodId core : {StateHash, StateTime, StateLength}) {
            failing_method = core;
            CHECK(!ReadFrame(&identity, frame, state_hash));
        }
    }
    failing_method = MethodCount; invoke_returns_null = false; animator_loop = false;
    Particle p;
    auto effect = Held(p, &identity);
    RestoreEffect(effect, true);
    CHECK(!p.loop && p.duration == 5.0f && p.stops == 1);
    CHECK(effect.disabled && effect.object == nullptr && effect.count == 0);
    CHECK(freed == std::vector<uint32_t>({101,102}));
    RestoreEffect(effect, true);
    CHECK(freed.size() == 2 && p.stops == 1); // Idempotent during nested Finish/OnStop.

    freed.clear(); p = {}; p.alive = false;
    effect = Held(p, &identity);
    RestoreEffect(effect, true);
    CHECK(p.stops == 0 && freed.size() == 2); // Destroyed Unity objects only release managed pins.

    freed.clear(); p = {}; effect = Held(p, &identity);
    int before = unity_calls;
    RestoreEffect(effect, false);
    CHECK(unity_calls == before && freed.size() == 2); // No Unity calls on worker shutdown.

    freed.clear(); p = {}; finish_particle = &p;
    g_effect_finish = &FinishFake; g_effect_stop = &StopFake;
    g_session.effects[0] = Held(p, &identity);
    EffectStopDetour(&unrelated, nullptr);
    CHECK(stop_calls == 1 && p.loop && p.stops == 0 && freed.empty());
    EffectFinishDetour(&identity, false, false, nullptr);
    CHECK(finish_calls == 1 && !p.loop && p.stops == 1 && freed.size() == 2);
    EffectStopDetour(&identity, nullptr);
    CHECK(stop_calls == 2 && p.stops == 1 && freed.size() == 2);

    freed.clear(); p = {};
    g_session.component = &identity;
    g_session.effects[0] = Held(p, &identity);
    g_stopping = true; before = unity_calls;
    Cancel("shutdown test", false, false);
    CHECK(!g_session.component && unity_calls == before && freed.size() == 2);
    g_stopping = false;
    p = {};
    CHECK(RefreshEffectFollow(&p) && follow_calls == 1 && p.stops == 0 && p.duration == 2.5f);
    p.alive = false;
    CHECK(!RefreshEffectFollow(&p) && follow_calls == 1);
    CHECK(!RefreshEffectFollow(nullptr) && follow_calls == 1);

    auto config = std::make_shared<Configuration>(); config->enabled = true; config->liino_clean = false;
    g_config.store(config); g_session = {};
    g_session.component = &visual_identity; g_session.entity = &visual_identity;
    g_session.handle = &visual_handle; g_session.config = config;
    g_session.profile = &kCharacters[1]; g_session.policy.active = true;
    g_hashes[0] = 123; g_hashes[1] = 456; g_dash_mode = 20; g_sprint = 2;
    // Exercise preparation, lifetime hold and restoration for both floating
    // weapons, including the high actor indices that the old four-slot array missed.
    g_effect_duration = DurationFake;
    for (int slot : {8, 9, 10, 11, 12, 13, 20, 21}) {
        for (auto& held : g_session.effects) { held = {}; held.disabled = true; }
        p = {}; p.loop = false; p.duration = 1.2f;
        enumerated_particle = &p;
        auto& held = g_session.effects[slot];
        held = {}; held.object = &p; held.root = 102;
        effect_name = kCharacters[1].effects[slot];
        bool ok = true;
        CHECK(effect_name && TargetEffectName(&p, slot, ok) && ok);
        CHECK(!TargetEffectName(&p, 0, ok)); // A foot effect cannot borrow this slot.
        MaintainEffects();
        CHECK(held.prepared && held.count == 1 && p.loop && p.stops == 0);
        EffectDurationDetour(&p, 10.0f, nullptr);
        CHECK(duration_delta == 0);
        EffectDurationDetour(&unrelated, 10.0f, nullptr);
        CHECK(duration_delta == 10.0f);
        airborne = true;
        EffectDurationDetour(&p, 10.0f, nullptr);
        CHECK(duration_delta == 10.0f);
        airborne = false;
        RestoreEffect(held, true);
        CHECK(!p.loop && p.duration == 1.2f && p.stops == 1);
    }
    for (int slot : {3, 4, 5, 6, 7, 14, 15, 16, 17, 18, 19}) CHECK(!kCharacters[1].effects[slot]);
    CHECK(std::strcmp(kCharacters[1].effects[8], "P_fxbat_liino_sprint_dash_sp_weapons_base_L_a_01_jnt_start_01") == 0);
    CHECK(std::strcmp(kCharacters[1].effects[10], "P_fxbat_liino_sprint_dash_sp_weapons_base_L_a_01_jnt_start_02") == 0);
    CHECK(std::strcmp(kCharacters[1].effects[12], "P_fxbat_liino_sprint_dash_sp_slot_L_potentialEffect_01_vfx_start_01") == 0);
    CHECK(std::strcmp(kCharacters[1].effects[20], "P_fxbat_liino_sprint_dash_sp_weapons_base_L_a_01_jnt_lvdong") == 0);
    g_effect_action_play = ActionFake;
    EffectActionPlayDetour(&visual_identity, nullptr);
    CHECK(action_calls == 0 && g_session.visual_teardowns_skipped == 1);
    for (int actor = 14; actor <= 17; ++actor) {
        visual_actor = actor; visual_logic = actor < 16 ? 31 : 42; visual_delay = 1.6f;
        EffectActionPlayDetour(&visual_identity, nullptr);
    }
    CHECK(action_calls == 0 && g_session.visual_teardowns_skipped == 5);
    visual_actor = 4; visual_logic = 20; visual_delay = 1.5667f;
    action_handle = &visual_other; EffectActionPlayDetour(&visual_identity, nullptr);
    action_handle = &visual_handle;
    g_session.profile = &kCharacters[0]; EffectActionPlayDetour(&visual_identity, nullptr);
    g_session.profile = &kCharacters[1];
    airborne = true; EffectActionPlayDetour(&visual_identity, nullptr); airborne = false;
    visual_actor = 3; EffectActionPlayDetour(&visual_identity, nullptr); visual_actor = 4;
    visual_delay = 0; EffectActionPlayDetour(&visual_identity, nullptr); visual_delay = 1.5667f;
    g_stopping = true; EffectActionPlayDetour(&visual_identity, nullptr); g_stopping = false;
    CHECK(action_calls == 6); // Foreign actor/perform, entry, exit and shutdown pass through.
    g_mesh_group_show = MeshFake; g_liino_mesh_groups[0] = 1; g_liino_mesh_groups[1] = 2;
    MeshGroupShowDetour(&visual_handle, &visual_identity, 1, false, nullptr);
    MeshGroupShowDetour(&visual_handle, &visual_identity, 2, false, nullptr);
    CHECK(mesh_calls == 0);
    MeshGroupShowDetour(&visual_handle, &visual_other, 1, false, nullptr);
    MeshGroupShowDetour(&visual_handle, &visual_identity, 3, false, nullptr);
    MeshGroupShowDetour(&visual_handle, &visual_identity, 1, true, nullptr);
    airborne = true; MeshGroupShowDetour(&visual_handle, &visual_identity, 1, false, nullptr);
    CHECK(mesh_calls == 4);
    // No animation session yet: native StartSpDash already executes cosmetic
    // actions here. Ownership must come from the actual perform, not a session.
    g_session = {}; config = std::make_shared<Configuration>(); config->enabled = true;
    config->liino_clean = true; // This test exercises the optional clean mode.
    g_config.store(config); action_calls = mesh_calls = 0; airborne = false;
    for (int actor = 0; actor < 22; ++actor) {
        visual_actor = actor;
        EffectActionPlayDetour(&visual_identity, nullptr);
    }
    for (int group : {1, 2}) {
        MeshGroupShowDetour(&visual_handle, &visual_identity, group, true, nullptr);
        MeshGroupShowDetour(&visual_handle, &visual_identity, group, false, nullptr);
    }
    CHECK(action_calls == 0 && mesh_calls == 0); // No creation, no false restore cache.
    // The same scope holds through exit after the movement session has ended.
    airborne = true; moving = false;
    EffectActionPlayDetour(&visual_identity, nullptr);
    CHECK(action_calls == 0);
    action_handle = &visual_other; EffectActionPlayDetour(&visual_identity, nullptr);
    action_handle = &visual_handle;
    perform_id = "CharIntPerform_Aglina_Spdash"; EffectActionPlayDetour(&visual_identity, nullptr);
    perform_id = "CharIntPerform_Liino_Spdash";
    main_character = false; EffectActionPlayDetour(&visual_identity, nullptr); main_character = true;
    visual_metadata_error = true; EffectActionPlayDetour(&visual_identity, nullptr); visual_metadata_error = false;
    config->characters = 1; EffectActionPlayDetour(&visual_identity, nullptr); config->characters = 3;
    config->liino_clean = false; EffectActionPlayDetour(&visual_identity, nullptr); config->liino_clean = true;
    config->enabled = false; EffectActionPlayDetour(&visual_identity, nullptr); config->enabled = true;
    g_liino_clean_contract = false; EffectActionPlayDetour(&visual_identity, nullptr); g_liino_clean_contract = true;
    g_stopping = true; EffectActionPlayDetour(&visual_identity, nullptr); g_stopping = false;
    g_game_thread = GetCurrentThreadId() + 1; before = unity_calls;
    EffectActionPlayDetour(&visual_identity, nullptr); CHECK(unity_calls == before);
    g_game_thread = GetCurrentThreadId();
    CHECK(action_calls == 10);
    MeshGroupShowDetour(&visual_handle, &visual_other, 1, true, nullptr);
    MeshGroupShowDetour(&visual_other, &visual_identity, 1, true, nullptr);
    MeshGroupShowDetour(&visual_handle, &visual_identity, 3, true, nullptr);
    CHECK(mesh_calls == 3);
    // Jsspsi's clip-ending splashes (actors 10-12) are queued inside the native
    // StartSpDash before any dash session exists; ownership comes from the perform.
    CHECK(std::strcmp(kCharacters[2].perform_id, "CharIntPerform_Jsspsi_Spdash") == 0);
    g_session = {}; config = std::make_shared<Configuration>(); config->enabled = true;
    config->characters = 1u << 2; g_config.store(config);
    action_calls = 0; action_handle = &visual_handle; main_character = true; airborne = false; moving = true;
    perform_id = "CharIntPerform_Jsspsi_SpdashL";
    for (int actor : {10, 11, 12}) { visual_actor = actor; EffectActionPlayDetour(&visual_identity, nullptr); }
    perform_id = "CharIntPerform_Jsspsi_SpdashR"; EffectActionPlayDetour(&visual_identity, nullptr);
    CHECK(action_calls == 0);
    perform_id = "CharIntPerform_Jsspsi_SpdashL";
    for (int actor : {0, 9, 13}) { visual_actor = actor; EffectActionPlayDetour(&visual_identity, nullptr); }
    visual_actor = 10;
    perform_id = "CharIntPerform_Jsspsi_SpdashX"; EffectActionPlayDetour(&visual_identity, nullptr);
    perform_id = "CharIntPerform_Liino_Spdash"; EffectActionPlayDetour(&visual_identity, nullptr);
    perform_id = "CharIntPerform_Jsspsi_SpdashL";
    action_handle = &visual_other; EffectActionPlayDetour(&visual_identity, nullptr); action_handle = &visual_handle;
    main_character = false; EffectActionPlayDetour(&visual_identity, nullptr); main_character = true;
    visual_metadata_error = true; EffectActionPlayDetour(&visual_identity, nullptr); visual_metadata_error = false;
    config->characters = 3; EffectActionPlayDetour(&visual_identity, nullptr); config->characters = 1u << 2;
    config->enabled = false; EffectActionPlayDetour(&visual_identity, nullptr); config->enabled = true;
    g_ending_skip_contract = false; EffectActionPlayDetour(&visual_identity, nullptr); g_ending_skip_contract = true;
    g_stopping = true; EffectActionPlayDetour(&visual_identity, nullptr); g_stopping = false;
    g_game_thread = GetCurrentThreadId() + 1; before = unity_calls;
    EffectActionPlayDetour(&visual_identity, nullptr); CHECK(unity_calls == before);
    g_game_thread = GetCurrentThreadId();
    CHECK(action_calls == 13); // Other actors, performs, players, configs and failures play natively.
    EffectActionPlayDetour(&visual_identity, nullptr);
    CHECK(action_calls == 13); // The same skip holds without ever creating a session.
    g_host = nullptr;
    std::puts("Actions effects: optional frame diagnostics, core failure guards, restoration, retained visuals, clean entry/exit, all 22 VFX slots, ownership exclusions and session-free Jsspsi ending skips passed.");
}
