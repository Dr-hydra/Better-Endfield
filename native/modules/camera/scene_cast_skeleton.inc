// Ask for body bones as soon as crowd follow is enabled, before the first
// scene is populated. Only playback acquires pose leases or writes poses.
namespace SkeletonMode {
using StaticField = void (*)(const void*,void*);
using CanOptimize = bool (__fastcall*)(void*,const void*);
using Build = void* (__fastcall*)(void*,void*,void*,void*,bool,bool,void*,void*,const void*);
using Bind = void (__fastcall*)(void*,void*,void*,bool,const void*);
using Render = void (__fastcall*)(void*,void*,void*,const void*);
CanOptimize originalOptimize{};
Build originalBuild{};
Bind originalBind{};
Render originalRender{};
StaticField readStatic{},writeStatic{};
const void* gpuFlag{};
bool restoreGpu=false;
std::atomic_bool prepared{false},active{false};
std::atomic_uint expanded{0};
unsigned reopened=0;

bool __fastcall AllowOptimization(void* self,const void* method) {
    const bool allowed=originalOptimize(self,method);
    return allowed && !prepared.load(std::memory_order_acquire);
}
void* __fastcall BuildAnimator(void* model,void* avatar,void* parts,void* data,
                              bool expand,bool lookAt,void* ik,void* mounts,const void* method) {
    const bool requested=prepared.load(std::memory_order_acquire);
    auto* animator=originalBuild(model,avatar,parts,data,expand||requested,lookAt,ik,mounts,method);
    if (requested && animator && api.hasHierarchy.Flag(animator))
        expanded.fetch_add(1,std::memory_order_relaxed);
    return animator;
}
void __fastcall BindParts(void* parts,void* model,void* animator,bool expand,const void* method) {
    if (!expand && animator && prepared.load(std::memory_order_acquire))
        expand=api.hasHierarchy.Flag(animator);
    originalBind(parts,model,animator,expand,method);
}
void __fastcall RenderLoop(void* pipeline,void* context,void* requests,const void* method) {
    const bool draw=active.load(std::memory_order_acquire) && OnCameraUnityThread(false);
    if (draw) BeforeRender();
    originalRender(pipeline,context,requests,method);
    if (draw) AfterRender();
}

template<class Fn>
void Install(const BE_MethodDescriptorV1& spec,Fn detour,Fn& original) {
    if (original || !g_host || !g_host->create_hook) return;
    Method target;
    if (target.Resolve(spec) && target.resolved.method_pointer)
        g_host->create_hook(g_host->context,kModuleId,target.resolved.method_pointer,
                            reinterpret_cast<void*>(detour),reinterpret_cast<void**>(&original));
}
void Prepare() {
    if (prepared.load(std::memory_order_acquire)) return;
    api.hasHierarchy.Resolve({kAnimation,"UnityEngine","Animator","get_hasTransformHierarchy",nullptr,"System.Boolean",0});
    Install({CM::kGame,"Beyond.NPC","NPCDowngradeConfig","CanOptBodyHierarchy",nullptr,"System.Boolean",0},
            &AllowOptimization,originalOptimize);
    Install({CM::kGame,kAvatar,"NPCAvatarManager","_BuildAnimator",nullptr,"UnityEngine.Animator",8},
            &BuildAnimator,originalBuild);
    Install({CM::kGame,kAvatar,"NPCAvatarManager","_RefreshAllPartsBind",nullptr,"System.Void",4},
            &BindParts,originalBind);

    if (!gpuFlag && g_host->resolve_field && (originalBuild || originalOptimize)) {
        BE_ResolvedFieldV1 result{};
        const BE_FieldDescriptorV1 spec{CM::kGame,kAvatar,"NPCAvatarManager","s_enableGpuAnim","System.Boolean"};
        const auto image=GetModuleHandleW(L"GameAssembly.dll");
        if (image && g_host->resolve_field(g_host->context,&spec,&result)==BE_Result_Ok && result.field_info) {
            readStatic=reinterpret_cast<StaticField>(GetProcAddress(image,"il2cpp_field_static_get_value"));
            writeStatic=reinterpret_cast<StaticField>(GetProcAddress(image,"il2cpp_field_static_set_value"));
            if (readStatic && writeStatic) gpuFlag=result.field_info;
        }
    }
    expanded.store(0);
    prepared.store(true,std::memory_order_release);
    BE_LOG(Info,std::string("MMD crowd: preloading NPC skeletons, build=")+(originalBuild?"yes":"no")+
        ", keep="+(originalOptimize?"yes":"no")+", bind="+(originalBind?"yes":"no"));
}
void Start() {
    if (active.load(std::memory_order_acquire)) return;
    Install({CM::kCore,"UnityEngine.Rendering","RenderPipelineManager","DoRenderLoop_Internal",nullptr,"System.Void",3},
            &RenderLoop,originalRender);
    reopened=0;
    active.store(true,std::memory_order_release);
    if (gpuFlag) {
        bool enabled=false;
        readStatic(gpuFlag,&enabled);
        if (enabled) {
            enabled=false;
            writeStatic(gpuFlag,&enabled);
            restoreGpu=true;
        }
    }
    BE_LOG(Info,std::string("MMD crowd: skeleton request=")+(originalBuild||originalOptimize?"available":"unavailable")+
        ", NPC GPU animation="+(restoreGpu?"temporarily off":gpuFlag?"already off":"unavailable")+
        ", ready before play="+std::to_string(expanded.load(std::memory_order_relaxed))+
        ", restore="+(originalRender?"after render":"next frame"));
}
void Stop() {
    active.store(false,std::memory_order_release);
    if (restoreGpu && gpuFlag) {
        bool enabled=false;
        readStatic(gpuFlag,&enabled);
        if (!enabled) {
            enabled=true;
            writeStatic(gpuFlag,&enabled);
        }
        restoreGpu=false;
    }
}
void ResetHooks() {
    prepared.store(false,std::memory_order_release);
    Stop();
    originalRender=nullptr;
    originalBind=nullptr;
    originalOptimize=nullptr;
    originalBuild=nullptr;
    readStatic=nullptr;
    writeStatic=nullptr;
    gpuFlag=nullptr;
}
} // namespace SkeletonMode
