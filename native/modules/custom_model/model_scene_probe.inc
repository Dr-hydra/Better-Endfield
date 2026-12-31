// One-shot, read-only inspection at the confirmed Canvas pump. Unlike the
// offline catalog sweep this has no request file, consumes no deliveries and
// never changes model selection, renderer state, texture policy or LOD.
enum class SceneProbePhase { Off, Ready, Requested, Busy };
std::atomic<SceneProbePhase> g_scene_probe_phase{SceneProbePhase::Off};
#if defined(__ANDROID__)
// Report only the final file name to the game-side overlay. The asynchronous
// writer has no Activity, JNI reference or dependency on the manager process.
extern "C" void BetterEndfieldNext_AndroidSceneProbeFinished(const char* filename) noexcept;
#endif

bool RequestSceneProbe() {
    auto expected=SceneProbePhase::Ready;
    return g_enabled.load() && !g_stopping.load() &&
        g_scene_probe_phase.compare_exchange_strong(expected,SceneProbePhase::Requested);
}

std::string ProbeBool(bool value) { return value?"true":"false"; }
std::string ProbeFlag(const char* key,void* object) {
    uint8_t value=0;
    return object && Unbox(Invoke(Contract(key),object,nullptr,false),value)?ProbeBool(value!=0):"null";
}
bool IsSceneCharacter(std::string_view base) {
    return base.starts_with("chr_") && (base.ends_with("_postmodel") || base.ends_with("_uimodel"));
}
// A renderer can move to another clone between discovery and the next pump.
// Verify the nearest model ancestor by instance ID, not by the resource name
// shared by both clones. Never include scene ancestors above that root.
std::string SceneRendererPath(void* renderer,int32_t root_id) {
    void* node=Invoke(Contract("component.get_transform"),renderer,nullptr,false);
    std::string path;
    for (int depth=0;node && depth<64 && IsNativeObjectAlive(node);++depth) {
        const auto name=ObjectName(node);
        if (IsSceneCharacter(ResourceBaseName(name))) {
            void* object=Invoke(Contract("component.get_game_object"),node,nullptr,false);
            if (!IsGameObjectResource(object) || ModelInstanceId(object)!=root_id) return {};
            return std::string(ResourceBaseName(name))+"/"+path;
        }
        path=path.empty()?name:name+"/"+path;
        node=Invoke(Contract("transform.get_parent"),node,nullptr,false);
    }
    return {};
}

#include "model_scene_cloth.inc"

// A full capture is the only place we ask Unity for controller, layer and
// clip details. Clip info arrays can be empty during a transition, and a
// blend tree can contribute several clips to the same state.
namespace SceneAnimation {
using Json=nlohmann::json;
template<class T> Json Number(const char* key,void* object,void** args=nullptr) {
    T value{};
    if (!object || !Unbox(Invoke(Contract(key),object,args,false),value)) return nullptr;
    if constexpr (std::is_floating_point_v<T>) if (!std::isfinite(value)) return nullptr;
    return value;
}
Json Identity(void* object) {
    const auto id=ModelInstanceId(object);
    if (!id) return nullptr;
    const auto name=ObjectName(object);
    return {{"instance_id",id},{"name",name.empty()?Json(nullptr):Json(name)}};
}
Json Clips(void* animator,void** args,bool next) {
    auto* list=Invoke(Contract(next?"scene.animation.next_clips":"scene.animation.current_clips"),animator,args,false);
    int32_t axis=0,count=0;void* dimension[]{&axis};
    if (!list || !Unbox(Invoke(Contract("array.get_length"),list,dimension,false),count) || count<0)
        return nullptr;
    Json clips=Json::array();
    for (int32_t i=0;i<count;++i) {
        auto* box=ArrayValue(list,i);
        auto* info=box?g_host->object_unbox(g_host->context,box):nullptr;
        if (!info) {clips.push_back(nullptr);continue;}
        auto item=Identity(Invoke(Contract("scene.animation.clip"),info,nullptr,false));
        if (item.is_null()) item={{"instance_id",nullptr},{"name",nullptr}};
        item["weight"]=Number<float>("scene.animation.clip_weight",info);
        clips.push_back(std::move(item));
    }
    return clips;
}
Json State(void* animator,void** args,bool next) {
    auto* box=Invoke(Contract(next?"scene.animation.next":"prefab.animator_state"),animator,args,false);
    auto* raw=box?g_host->object_unbox(g_host->context,box):nullptr;
    auto clips=Clips(animator,args,next);
    if (!raw && clips.is_null()) return nullptr;
    const auto loop=LivePrefab::animator_loop_field.Read(box,raw);
    return {{"state_id",Number<int32_t>("prefab.state_id",raw)},
            {"full_path_hash",Number<int32_t>("scene.animation.full_hash",raw)},
            {"normalized_time",Number<float>("prefab.state_time",raw)},
            {"length",Number<float>("scene.animation.length",raw)},
            {"loop",loop?Json(*loop):Json(nullptr)},{"clips",std::move(clips)}};
}
std::string Read(void* root) {
    auto* animator=LivePrefab::FindAnimator(root);
    if (!animator || !g_host || !g_host->object_unbox) return "null";
    const auto id=ModelInstanceId(animator);
    auto count=Number<int32_t>("prefab.animator_layers",animator);
    if (!count.is_null() && count.get<int32_t>()<0) count=nullptr;
    // Preserve the original layer-zero fields for existing probe readers.
    Json result={{"state_id",nullptr},{"layer",0},{"normalized_time",nullptr},{"loop",nullptr},{"loop_known",false},
                 {"animator_id",id?Json(id):Json(nullptr)},{"layer_count",count},{"layers",Json::array()},
                 {"controller",Identity(Invoke(Contract("scene.animation.controller"),animator,nullptr,false))}};
    uint8_t flag{};
    result["has_bound_playables"]=Unbox(Invoke(Contract("scene.animation.playables"),animator,nullptr,false),flag)?
        Json(flag!=0):Json(nullptr);
    const int32_t layers=count.is_null()?1:count.get<int32_t>();
    for (int32_t layer=0;layer<layers;++layer) {
        void* args[]{&layer};
        const auto name=ManagedString(Invoke(Contract("scene.animation.layer_name"),animator,args,false));
        const bool known=Unbox(Invoke(Contract("scene.animation.transition"),animator,args,false),flag);
        auto state=State(animator,args,false);
        if (!layer && !state.is_null()) {
            for (const char* field:{"state_id","normalized_time","loop"}) result[field]=state[field];
            result["loop_known"]=!state["loop"].is_null();
        }
        result["layers"].push_back({{"layer",layer},{"name",name.empty()?Json(nullptr):Json(name)},
            {"weight",Number<float>("scene.animation.layer_weight",animator,args)},
            {"in_transition",known?Json(flag!=0):Json(nullptr)},{"current",std::move(state)},
            {"next",known && flag?State(animator,args,true):Json(nullptr)}});
    }
    return result.dump(-1,' ',false,Json::error_handler_t::replace);
}
} // namespace SceneAnimation

// Keep only the user's requested observation alive between frames. In
// particular, never use a raw managed pointer from the preceding callback.
struct SceneCapture {
    static constexpr size_t kMaxBytes=24u*1024*1024;
    int level=0;
    uint64_t started=GetTickCount64(),revision=g_model_revision;
    StrongReference discovery,children;
    SceneClothProbe cloth;
    int cursor=0,total=0,child=0,child_count=0;
    std::vector<WeakObject> roots;
    std::unordered_set<int32_t> observed;
    size_t current=0,inactive=0,disappeared=0;
    std::string characters,row,resource;
    bool first=true,truncated=false;

    void Observe(void* object) {
        if (!IsGameObjectResource(object) || !IsNativeObjectAlive(object)) return;
        const auto id=ModelInstanceId(object);
        if (!id || observed.contains(id) || !IsSceneCharacter(ResourceBaseName(ObjectName(object)))) return;
        WeakObject root;
        if (!root.Set(object)) {++disappeared;return;}
        observed.insert(id);roots.push_back(std::move(root));
    }
    void Begin(int requested) {
        level=requested;
        // The global renderer list includes every prop in the scene. Discover
        // character roots from skinned renderers, then query all their children
        // (including static pieces). Also include already-bound rigid roots.
        for (const auto& record:g_completed) Observe(record.root.Get());
        const auto* game_object=Contract("component.get_game_object");
        if (!game_object || !game_object->resolved) {truncated=true;return;}
        void* args[]{g_skinned_renderer_class.type_object};
        void* all=args[0]?Invoke(Contract("resources.find_all"),nullptr,args,false):nullptr;
        int dimension=0;void* length_args[]{&dimension};
        if (!all || !InvokeValue(Contract("array.get_length"),all,length_args,total) ||
            total<0 || !discovery.Set(all)) {
            truncated=true;total=0;
        }
    }
    void Discover(void* renderer) {
        if (!renderer || !IsNativeObjectAlive(renderer)) return;
        void* transform=Invoke(Contract("component.get_transform"),renderer,nullptr,false);
        for (int depth=0;transform && depth<64 && IsNativeObjectAlive(transform);++depth) {
            if (IsSceneCharacter(ResourceBaseName(ObjectName(transform)))) {
                Observe(Invoke(Contract("component.get_game_object"),transform,nullptr,false));
                break;
            }
            transform=Invoke(Contract("transform.get_parent"),transform,nullptr,false);
        }
    }
    bool BeginCharacter(void* root) {
        const auto name=ObjectName(root);
        const auto base=ResourceBaseName(name);
        if (!IsSceneCharacter(base)) {++disappeared;return false;}
        const auto active=ProbeFlag("audit.active_hierarchy",root);
        resource=base;
        if (active=="false") {
            ++inactive;
            if (level<3) return false;
        }
        const auto* mod=g_registry.Match(base);
        const auto record=std::find_if(g_completed.begin(),g_completed.end(),
            [root](const auto& entry) {return entry.root.Is(root);});
        const bool bound=record!=g_completed.end();
        row="{\"resource\":"+ProbeJson(base)+",\"instance_id\":"+std::to_string(roots[current].instance_id)+
            ",\"kind\":"+ProbeJson(base.ends_with("_uimodel")?"ui":"world")+
            ",\"clone\":"+ProbeBool(name.find("(Clone)")!=name.npos)+
            ",\"active_in_hierarchy\":"+active+",\"active_self\":"+ProbeFlag("audit.active_self",root)+
            ",\"configured\":"+ProbeBool(mod!=nullptr)+",\"published_here\":"+ProbeBool(bound)+
            ",\"published_bindings\":"+std::to_string(bound?record->bindings.size():0);
        if (level==3) {
            row+=",\"selection_current\":";
            row+=bound && mod?ProbeBool(record->selection_key==mod->selection_key):"null";
            row+=",\"partial\":"+ProbeBool(bound && record->partial);
            row+=",\"private_prefab\":"+ProbeBool(bound && record->private_prefab);
            if (active!="false" && mod && mod->adapter->bem2 && (!bound || record->selection_key==mod->selection_key)) {
                try {cloth.Inspect(root,roots[current].instance_id,base,*mod);}
                catch (...) {Log("Scene probe: optional cloth data unavailable for "+std::string(base));}
            }
            std::string animation="null";
            if (active!="false") {
                try {animation=SceneAnimation::Read(root);}
                catch (...) {Log("Scene probe: optional animation data unavailable for "+std::string(base));}
            }
            row+=",\"animation\":"+animation;
            row+=",\"building\":"+ProbeBool(std::any_of(g_model_jobs.begin(),g_model_jobs.end(),
                [root](const auto& job){return job->target.Is(root);}));
        }
        child=child_count=0;first=true;
        if (active=="false") return true; // inactive objects may be templates or pooled instances
        bool include_inactive=true;
        void* args[]{ModelRendererType(),&include_inactive};
        void* array=args[0]?Invoke(Contract("game_object.renderers"),root,args,false):nullptr;
        int dimension=0;void* length_args[]{&dimension};int count=0;
        if (!array || !InvokeValue(Contract("array.get_length"),array,length_args,count) || count<0) {
            row+=",\"renderer_count\":null";truncated=true;return true;
        }
        row+=",\"renderer_count\":"+std::to_string(count);
        if (level==1) return true;
        if (!children.Set(array)) {truncated=true;return true;}
        child_count=count;row+=",\"renderers\":[";
        return true;
    }
    void AppendRenderer(void* renderer) {
        if (!IsNativeObjectAlive(renderer)) {++disappeared;return;}
        if (!IsModelRenderer(renderer)) return;
        void* mesh=GetRendererMesh(renderer);
        if (!mesh || !IsNativeObjectAlive(mesh)) return;
        const int32_t id=ModelInstanceId(renderer),mesh_id=ModelInstanceId(mesh);
        auto path=SceneRendererPath(renderer,roots[current].instance_id);
        if (path.empty()) {++disappeared;return;}
        bool complete=true;
        NativeProbeItem item{resource,std::move(path),ObjectName(mesh),std::to_string(id)};
        auto detail=ProbeRenderer(item,renderer,complete,level);
        const bool generated=std::any_of(g_completed.begin(),g_completed.end(),[mesh_id](const auto& record) {
            return mesh_id && std::any_of(record.bindings.begin(),record.bindings.end(),[mesh_id](const auto& binding) {
                return binding.generated_mesh && binding.mesh.instance_id==mesh_id;
            });
        });
        if (!first) row+=',';
        first=false;
        row+="{\"renderer_id\":"+std::to_string(id)+",\"mesh_id\":"+std::to_string(mesh_id)+
            ",\"static\":"+ProbeBool(IsStaticRenderer(renderer))+",\"enabled\":"+ProbeFlag("renderer.get_enabled",renderer)+
            ",\"visible\":"+ProbeFlag("renderer.is_visible",renderer)+",\"known_generated_mesh\":"+ProbeBool(generated)+
            ",\"detail\":"+detail+"}";
    }
    bool Advance() {
        // Bound the observations per pump. A single engine getter remains
        // synchronous; the entire scene is never serialized in a tight loop.
        const auto until=std::chrono::steady_clock::now()+std::chrono::milliseconds(3);
        for (int step=0;step<128;++step) {
            if (g_stopping.load() || revision!=g_model_revision ||
                GetTickCount64()-started>30000 || characters.size()+row.size()>kMaxBytes) {
                truncated=true;return true; // never emit a partial JSON object
            }
            if (step && std::chrono::steady_clock::now()>=until) return false;
            ConstructionScope observation;
            if (cursor<total) {
                Discover(ArrayValue(discovery.Get(),cursor++));
                continue;
            }
            if (discovery.handle) discovery.Set(nullptr);
            if (current>=roots.size()) return cloth.Finished(GetTickCount64());
            void* root=roots[current].Get();
            if (!root || (!row.empty() && ResourceBaseName(ObjectName(root))!=resource)) {
                ++disappeared;row.clear();children.Set(nullptr);++current;continue;
            }
            if (row.empty() && !BeginCharacter(root)) {++current;continue;}
            if (child<child_count) {
                AppendRenderer(ArrayValue(children.Get(),child++));
                continue;
            }
            if (children.handle) {row+=']';children.Set(nullptr);}
            if (!characters.empty()) characters+=',';
            characters+=row;characters+='}';row.clear();++current;
        }
        return false;
    }
    std::string Header() const {
        std::string result="{\"schema\":1,\"kind\":\"bem-scene-probe\",\"detail\":"+std::to_string(level)+
            ",\"elapsed_ms\":"+std::to_string(GetTickCount64()-started)+
            ",\"start_revision\":"+std::to_string(revision)+",\"end_revision\":"+std::to_string(g_model_revision)+
            ",\"truncated\":"+ProbeBool(truncated)+",\"inactive_or_templates\":"+std::to_string(inactive)+
            ",\"disappeared\":"+std::to_string(disappeared)+",\"lod_lock_applied\":"+ProbeBool(g_lod.applied);
        if (level==3) {
            result+=cloth.Report();
            result+=",\"event_scopes\":"+LivePrefab::EventReport();
            const auto loader=g_model_loader?g_model_loader->Snapshot():AsyncBemLoader::Counters{};
            const auto stream=g_texture_streamer?g_texture_streamer->Snapshot():TexturePayloadStreamer::Counters{};
            const auto& upload=g_upload_stats;
            const auto& retirement=g_retirement;
            const auto engine_bytes=[](const char* key) -> std::string {
                uint64_t value=0;
                return Unbox(Invoke(Contract(key),nullptr,nullptr,false),value)?std::to_string(value):"null";
            };
            const auto retired=std::count_if(g_completed.begin(),g_completed.end(),
                [](const auto& record){return record.retirement_noted;});
            const auto in_flight=std::count_if(g_model_jobs.begin(),g_model_jobs.end(),
                [](const auto& job){return HasPendingModelUpload(*job);});
            result+=",\"runtime\":{\"jobs\":"+std::to_string(g_model_jobs.size())+
                ",\"targets\":"+std::to_string(g_model_targets.size())+",\"published\":"+std::to_string(g_completed.size())+
                ",\"mesh_cache_entries\":"+std::to_string(g_model_assets.size())+
                ",\"plans\":"+std::to_string(g_model_plans.size())+",\"cpu_geometry_bytes\":"+std::to_string(g_cpu_geometry_bytes)+
                ",\"morph_sources\":"+std::to_string(g_dynamic_meshes.size())+
                ",\"observed_textures\":"+std::to_string(g_generated_texture_identity.size())+
                ",\"geometry_decode_bytes\":"+std::to_string(loader.live_decoded)+
                ",\"texture_decode_bytes\":"+std::to_string(stream.live)+
                ",\"texture_decode_reserved_bytes\":"+std::to_string(stream.reserved)+
                ",\"texture_decode_peak_bytes\":"+std::to_string(stream.peak)+
                ",\"retired_records\":"+std::to_string(retired)+
                ",\"restore_pins\":"+std::to_string(g_original_mesh_pins.size())+
                ",\"sweep_requested\":"+ProbeBool(retirement.due!=0)+
                ",\"sweep_active\":"+ProbeBool(retirement.operation.handle!=0)+
                ",\"sweeps_completed\":"+std::to_string(retirement.completed)+
                ",\"fast_loading\":"+ProbeBool(g_fast_loading)+
                ",\"pending_uploads\":"+std::to_string(in_flight)+
                ",\"render_sync_threshold_bytes\":"+std::to_string(ModelRenderSyncThreshold())+
                ",\"render_syncs\":"+std::to_string(upload.render_syncs)+
                ",\"render_sync_unconfirmed\":"+std::to_string(upload.missing_syncs)+
                ",\"sliced_upload_frames\":"+std::to_string(upload.sliced_frames)+
                ",\"peak_sliced_frame_bytes\":"+std::to_string(upload.peak_frame_bytes)+
                ",\"peak_sync_transaction_bytes\":"+std::to_string(upload.peak_sync_transaction)+
                ",\"peak_texture_bytes\":"+std::to_string(upload.peak_texture)+
                ",\"texture_upload_bytes\":"+std::to_string(upload.texture_bytes)+
                ",\"mesh_upload_bytes\":"+std::to_string(upload.mesh_bytes)+
                ",\"unity_current_texture_bytes\":"+engine_bytes("android.texture_current")+
                ",\"unity_nonstreaming_texture_bytes\":"+engine_bytes("android.texture_nonstreaming")+
                ",\"unity_desired_texture_bytes\":"+engine_bytes("android.texture_desired")+
                ",\"unity_target_texture_bytes\":"+engine_bytes("android.texture_target")+"}";
        }
        return result+",\"characters\":[";
    }
};

std::unique_ptr<SceneCapture> g_scene_capture;
// Module shutdown joins any in-flight write. At process termination Windows
// has already stopped worker threads, so never wait under the DLL loader lock.
struct SceneWriter {
    std::unique_ptr<std::future<void>> task;
    ~SceneWriter() { if (g_process_terminating.load()) (void)task.release(); }
    void Join() {
        if (task) {
            auto pending=std::move(task);
            pending->get();
        }
    }
} g_scene_writer;

std::filesystem::path SceneProbeDirectory() {
#if defined(__ANDROID__)
    const char* root=std::getenv("BETTER_ENDFIELD_NEXT_SCENE_PROBE_ROOT");
    return root && *root?std::filesystem::path(root):std::filesystem::path{};
#else
    return g_registry_root/"scene-probes";
#endif
}
void WriteSceneProbe(std::filesystem::path root,std::string header,std::string characters) {
    if (root.empty()) throw std::runtime_error("Scene probe output unavailable");
    std::filesystem::create_directories(root);
    const auto stamp=std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const auto name="scene-"+std::to_string(stamp)+"-"+std::to_string(GetCurrentProcessId());
    const auto temp=root/(name+".tmp");
    try {
        std::ofstream out;
        out.exceptions(std::ios::badbit|std::ios::failbit);
        out.open(temp,std::ios::binary|std::ios::trunc);
        out<<header<<characters<<"]}\n";
        out.close();
        const auto filename=name+".json";
        std::filesystem::rename(temp,root/filename);
#if defined(__ANDROID__)
        BetterEndfieldNext_AndroidSceneProbeFinished(filename.c_str());
#endif
    } catch (...) {
        std::error_code ignored;std::filesystem::remove(temp,ignored);throw;
    }
}

void StopSceneProbe() noexcept {
    g_scene_probe_phase.store(SceneProbePhase::Off);
    g_scene_capture.reset();
    try {g_scene_writer.Join();} catch (...) { Log("Model scene probe write failed."); }
}
void TickSceneProbe() noexcept {
    if (!g_registry.probe_level && g_scene_probe_phase.load()==SceneProbePhase::Off) return;
    try {
        if (g_scene_writer.task) {
            if (g_scene_writer.task->wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
            g_scene_writer.Join();
            Log("Model scene probe saved in scene-probes.");
            g_scene_probe_phase.store(SceneProbePhase::Off);
        }
        if (!g_registry.probe_level) {
            if (g_scene_probe_phase.load()!=SceneProbePhase::Off) StopSceneProbe();
            return;
        }
        if (g_scene_probe_phase.load()==SceneProbePhase::Off) g_scene_probe_phase.store(SceneProbePhase::Ready);
#if defined(_WIN32)
        static std::string previous;
        static int binding=0;
        static bool down=false;
        if (previous!=g_registry.probe_hotkey) {
            previous=g_registry.probe_hotkey;binding=Input::ParseKey(previous,0);
        }
        const bool pressed=Input::IsDown(binding);
        if (pressed && !down) {
            DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);
            if (pid==GetCurrentProcessId()) RequestSceneProbe();
        }
        down=pressed;
#endif
        if (g_scene_probe_phase.load()==SceneProbePhase::Requested) {
            g_scene_probe_phase.store(SceneProbePhase::Busy);
            g_scene_capture=std::make_unique<SceneCapture>();
            g_scene_capture->Begin(g_registry.probe_level);
        }
        if (!g_scene_capture || !g_scene_capture->Advance()) return;
        // No GC handles, Unity pointers, or mutable module state cross to the writer.
        if (g_stopping.load()) {StopSceneProbe();return;}
        auto header=g_scene_capture->Header();
        auto characters=std::move(g_scene_capture->characters);
        g_scene_capture.reset();
        g_scene_writer.task=std::make_unique<std::future<void>>(std::async(std::launch::async,
            WriteSceneProbe,SceneProbeDirectory(),std::move(header),std::move(characters)));
    } catch (...) {
        StopSceneProbe();
#if defined(__ANDROID__)
        BetterEndfieldNext_AndroidSceneProbeFinished(nullptr);
#endif
        Log("Model scene probe unavailable. Replacement remains active.");
    }
}
