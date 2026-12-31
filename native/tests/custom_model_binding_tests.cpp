#include <cstring>
// Tests the production v25 parser, palette/material preparation and commit
// rollback. No game or graphics device is touched.
#include "../modules/custom_model/module.cpp"
#include "../shared/third_party/nlohmann/json.hpp"
#include <iostream>
#include <cstdlib>
#include <sstream>
using namespace BetterEndfieldNext::CustomModel;
namespace {
struct Fake {
    std::string name;
    std::vector<void*> array;
    void* bones=nullptr; void* poses=nullptr; void* materials=nullptr; void* mesh=nullptr;
    int32_t shadow_mode=0;void* shadow_mesh=nullptr;
    void* root_bone=nullptr;
    bool enabled=true;
    bool active_self=true,active_hierarchy=true;
    float intensity=1.f;
    Float3 localPosition{},localScale{1,1,1};
    Float4 localRotation{0,0,0,1};
    int32_t stateId=-71;
    float stateTime=.5f;
    bool particlePlaying=false;
    bool visible=false;
    bool alive=true;
    bool component_api_allowed=true;
    void* parent=nullptr;
    void* transforms=nullptr;
    void* shader=nullptr;
    void* runtime_class=nullptr;
    void* filter=nullptr;
    void* transform=nullptr;
    void* game_object=nullptr;
    void* cache_helper=nullptr; void* cache_controller=nullptr; void* cache_infos=nullptr;
    void* cache_added=nullptr; void* cache_renderer=nullptr; void* cache_source=nullptr;
    void* cache_replacements=nullptr;
    int32_t cache_submeshes=1,submesh_count=1;
    uint8_t cache_replacing=0;
    Matrix4x4Raw matrix{};
    uint64_t scalar=0;
    std::map<int32_t,void*> textures;
    std::map<std::string,uint64_t> props; // Texture sampler properties (raw 32-bit values)
    std::vector<uint8_t> data;
    int width=4, height=4, format=10;
    uint32_t index_count=6;
    uint32_t vertex_count=3;
    size_t destroy_calls=0;
};
std::vector<std::unique_ptr<Fake>> objects;
void* reject_material_renderer=nullptr;
bool rejected=false;
size_t roots=0;
uint64_t fake_frame=0,texture_ctors=0,texture_applies=0,finish_calls=0;
int32_t fake_max_lod=1;
void* fake_transform_type=nullptr;
void* fake_camera=nullptr;
void* fake_scene_renderers=nullptr;
void* fake_scene_game_objects=nullptr;
int fake_game_object_class_token=0;
uint64_t game_object_calls=0;
uint64_t fake_runtime_calls=0;
uint64_t fake_binding_write_calls=0;
void* last_finished_asset=nullptr;
void* FakeObjectClass(void* object) {
    auto* value=static_cast<Fake*>(object);
    return value->runtime_class?value->runtime_class:object;
}
void ConfigureFakeObjectClasses() {
    g_game_object_class.class_info=&fake_game_object_class_token;
    g_game_object_class.type_object=&fake_game_object_class_token;
    g_object_class=&FakeObjectClass;
}
Fake* Make(std::string name={}) {
    auto p=std::make_unique<Fake>(); p->name=std::move(name);
    for (int i=0;i<4;++i) p->matrix.m[i*5]=1;
    auto* result=p.get(); objects.push_back(std::move(p)); return result;
}
Fake* GameObject(std::string name={}) {
    auto* object=Make(std::move(name));object->runtime_class=&fake_game_object_class_token;object->game_object=object;return object;
}
Fake* Array(std::initializer_list<void*> values) { auto* n=Make(); n->array=values; return n; }
void Check(bool result,const char* message) { if (!result) { std::cerr<<message<<'\n'; std::exit(1); } }
void* Scalar(uint64_t value) { auto* n=Make("scalar"); n->scalar=value; return n; }
// Original materials are held weakly and re-collected into a fresh array.
bool SameMaterialSet(void* actual,void* expected) {
    return actual && expected && static_cast<Fake*>(actual)->array==static_cast<Fake*>(expected)->array;
}
void* BE_CALL InvokeFake(void*,const void* method,void* object,void** args,void** exception) {
    ++fake_runtime_calls;
    const auto key=std::string_view(static_cast<const MethodContract*>(method)->key);
    auto* n=static_cast<Fake*>(object);
    if (key=="material_cache.helper") {
        if(n && n->cache_helper)Check(args && args[0]==g_material_cache_api.helper.type_object &&
            args[1] && *static_cast<bool*>(args[1]),"cache helper lookup lost its resolved type or inactive-parent flag");
        return n?n->cache_helper:nullptr;
    }
    if (key.starts_with("game_object.")) {
        Check(n && n->runtime_class==&fake_game_object_class_token,
            "non-GameObject receiver reached a GameObject-specific runtime API");
        ++game_object_calls;
    }
    if (key=="component.get_transform") {
        Check(n && n->component_api_allowed,"non-Component receiver reached Component.get_transform");
        return n->transform?n->transform:object;
    }
    if (key=="component.get_game_object") return n->game_object;
    if (key=="prefab.particle_playing") return Scalar(n->particlePlaying);
    if (key=="prefab.particle_play" || key=="prefab.particle_stop") {
        Check(!*static_cast<bool*>(args[0]),"particle event reached other child emitters");
        n->particlePlaying=key=="prefab.particle_play";return nullptr;
    }
    if (key=="prefab.animator_layers") return Scalar(n->props.contains("probe_layers")?2:1);
    if (key=="prefab.animator_state" || key=="scene.animation.next") {
        const auto layer=*static_cast<int32_t*>(args[0]);
        Check(n && (layer==0 || (layer==1 && n->props.contains("probe_layers"))),"wrong native Animator layer");
        auto* state=Make("state");
        const auto id=key=="scene.animation.next"?42:n->stateId;
        const int32_t path=-700-layer;
        std::memcpy(state->matrix.m,&id,sizeof(id));state->matrix.m[1]=n->stateTime;
        std::memcpy(state->matrix.m+2,&path,sizeof(path));state->matrix.m[3]=2.5f;
        return state;
    }
    if (key=="prefab.state_id" || key=="prefab.state_time" || key=="prefab.state_loop" ||
        key=="scene.animation.full_hash" || key=="scene.animation.length" || key=="scene.animation.clip_weight") {
        if (key=="prefab.state_loop") return Scalar(1);
        const int index=key=="prefab.state_id"?0:key=="prefab.state_time"?1:key=="scene.animation.length"?3:2;
        uint32_t bits=0;std::memcpy(&bits,static_cast<float*>(object)+index,4);
        return Scalar(bits);
    }
    if (key=="scene.animation.clip") {
        void* clip=nullptr;std::memcpy(&clip,object,sizeof(clip));return clip;
    }
    if (key.starts_with("scene.animation.")) {
        Check(n && n->props.contains("probe_layers"),"ordinary pose sampling read full animation telemetry");
        if (key=="scene.animation.controller") return Make("ActorController");
        if (key=="scene.animation.playables") return Scalar(1);
        const auto layer=*static_cast<int32_t*>(args[0]);
        if (key=="scene.animation.layer_name") return Make(layer?"Arms":"Body");
        if (key=="scene.animation.layer_weight") return layer?nullptr:Scalar(0x3f800000);
        if (key=="scene.animation.transition") return Scalar(!layer);
        const auto clip=[](const char* name,float weight) {
            auto* item=Make("clip-info");auto* asset=Make(name);
            std::memcpy(item->matrix.m,&asset,sizeof(asset));item->matrix.m[2]=weight;return item;
        };
        if (key=="scene.animation.current_clips") return layer?Array({}):Array({clip("Idle",.75f),clip("Step",.25f)});
        if (key=="scene.animation.next_clips") {
            Check(layer==0,"next clips requested outside a transition");
            return Array({clip("Run",1.f)});
        }
    }
    const auto boxed=[](const auto& v) {
        auto* boxed=Make("value");std::memcpy(boxed->matrix.m,&v,sizeof(v));return boxed;
    };
    if (key=="scene.cloth_process") return n->filter;
    if (key=="scene.cloth_team") return Scalar(9);
    if (key.starts_with("scene.cloth_")) return Scalar(key=="scene.cloth_running");
    if (key=="scene.world_position") return boxed(n->localPosition);
    if (key=="scene.inverse_point") {
        auto v=*static_cast<Float3*>(args[0]);
        v.x-=n->localPosition.x;v.y-=n->localPosition.y;v.z-=n->localPosition.z;
        return boxed(v);
    }
    if (key=="visual.get_local_position") return boxed(n->localPosition);
    if (key=="skeleton.get_local_rotation") return boxed(n->localRotation);
    if (key=="skeleton.get_local_scale") return boxed(n->localScale);
    if (key=="transform.set_local_position") {std::memcpy(&n->localPosition,args[0],sizeof(Float3));return nullptr;}
    if (key=="transform.set_local_rotation") {std::memcpy(&n->localRotation,args[0],sizeof(Float4));return nullptr;}
    if (key=="transform.set_local_scale") {std::memcpy(&n->localScale,args[0],sizeof(Float3));return nullptr;}
    if (key=="prefab.set_active") { n->active_self=*static_cast<bool*>(args[0]); return nullptr; }
    if (key=="prefab.intensity") {uint32_t bits=0;std::memcpy(&bits,&n->intensity,sizeof(bits));return Scalar(bits);}
    if (key=="prefab.set_intensity") { n->intensity=*static_cast<float*>(args[0]); return nullptr; }
    if (key=="prefab.light_enabled") return Scalar(n->enabled);
    if (key=="prefab.light_set_enabled") {n->enabled=*static_cast<bool*>(args[0]);return nullptr;}
    if (key=="prefab.block_create" || key=="prefab.block_global") return nullptr;
    if (key=="prefab.block_empty") return Scalar(n->props.empty());
    if (key=="prefab.block_read" || key=="prefab.block_write") {
        Check(*static_cast<int32_t*>(args[1])==0,"material event edited a different renderer slot");
        auto* block=static_cast<Fake*>(args[0]);
        if (key=="prefab.block_read") block->props=n->props;
        else if (block) n->props=block->props;
        else n->props.clear();
        return nullptr;
    }
    if (key=="cache.property_id") return Scalar(42);
    if (key=="prefab.block_float" || key=="prefab.block_get_float") {
        auto prop=std::to_string(*static_cast<int32_t*>(args[0]));
        if (key=="prefab.block_get_float") return Scalar(n->props[prop]);
        std::memcpy(&n->props[prop],args[1],sizeof(float));return nullptr;
    }
    if (key=="audit.active_self") return Scalar(n->active_self);
    if (key=="audit.active_hierarchy") return Scalar(n->active_hierarchy);
    if (key=="resources.find_all") return fake_scene_game_objects && args[0]==g_game_object_class.type_object?
        fake_scene_game_objects:fake_scene_renderers;
    if (key=="object.get_type" || key=="type.get_element_type" || key=="game_object.get_transform") return object;
    if (key=="component.get_component") return n->filter;
    if (key=="time.frame_count") return Scalar(fake_frame);
    if (key=="transform.get_parent") return n->parent;
    if (key=="transform.child_count") {
        size_t count=0;for (const auto& child:objects) if (child->parent==object) ++count;
        return Scalar(count);
    }
    if (key=="transform.get_child") {
        int32_t index=*static_cast<int32_t*>(args[0]);
        for (const auto& child:objects) if (child->parent==object && index--==0) return child.get();
        return nullptr;
    }
    if (key=="game_object.renderers") return fake_transform_type && args[0]==fake_transform_type?n->transforms:object;
    if (key=="mesh.get_vertex_count") return Scalar(n->vertex_count);
    if (key=="mesh.get_sub_mesh_count") return Scalar(n->submesh_count);
    if (key=="mesh.get_index_count") return Scalar(n->index_count);
    if (key=="mesh.get_vertex_attribute_count") return Scalar(n->array.size());
    if (key=="mesh.get_vertex_attribute") return n->array.at(*static_cast<int*>(args[0]));
    if (key=="probe.material_shader") return Make("shader");
    if (key=="material.get_shader") {if (!n->shader) n->shader=Make("shader");return n->shader;}
    if (key=="array.create") { auto* a=Make(); a->array.resize(*static_cast<int*>(args[1])); return a; }
    if (key=="array.get_length") {
        Check(args && args[0] && *static_cast<int32_t*>(args[0])==0,"Array.GetLength must receive dimension 0");
        return Scalar(n->array.size());
    }
    if (key=="array.get_value") return n->array.at(*static_cast<int*>(args[0]));
    if (key=="array.set_value") { n->array.at(*static_cast<int*>(args[1]))=args[0]; return nullptr; }
    if (key=="array.clone") { auto* a=Make(); a->array=n->array; return a; }
    if (key=="object.get_name") return object;
    if (key=="object.instance_id") return Scalar(reinterpret_cast<uintptr_t>(object)&0x7fffffff);
    if (key=="object.is_alive") return Scalar(args[0] && static_cast<Fake*>(args[0])->alive);
    if (key=="object.get_hide_flags") return Scalar(n->props["hideFlags"]);
    if (key=="object.set_hide_flags") { n->props["hideFlags"]=*static_cast<int32_t*>(args[0]); return nullptr; }
    if (key=="transform.local_to_world") return object;
    if (key=="transform.world_to_local") {
        auto* inverse=Make();inverse->matrix=n->matrix;
        inverse->matrix.m[12]=-n->matrix.m[12];inverse->matrix.m[13]=-n->matrix.m[13];inverse->matrix.m[14]=-n->matrix.m[14];return inverse;
    }
    if (key=="mesh.get_bindposes") return n->poses;
    if (key.starts_with("skinned.") && n && n->runtime_class==g_static_renderer_class.class_info && n->runtime_class)
        Check(false,"static renderer reached a SkinnedMeshRenderer API");
    if (key=="mesh.mark_modified" || key=="skinned.mark_modified") {++n->props["dirty"];return nullptr;}
    if (key=="filter.get_shared_mesh") return n->mesh;
    if (key=="filter.set_shared_mesh") { ++fake_binding_write_calls; n->mesh=args[0]; return nullptr; }
    if (key=="skinned.get_bones") return n->bones;
    if (key=="skinned.get_root_bone") return n->root_bone;
    if (key=="skinned.set_bones") { ++fake_binding_write_calls; n->bones=args[0]; return nullptr; }
    if (key=="skinned.get_shared_mesh") return n->mesh;
    if (key=="skinned.set_shared_mesh") { ++fake_binding_write_calls; n->mesh=args[0]; return nullptr; }
    if (key=="renderer.get_shared_materials") return n->materials;
    if (key=="renderer.set_shared_materials") {
        ++fake_binding_write_calls;
        if (object==reject_material_renderer && !rejected) { rejected=true; *exception=object; }
        else n->materials=args[0];
        return nullptr;
    }
    if (key=="renderer.get_enabled") return Scalar(n->enabled);
    if (key=="android.shadow_get") return Scalar(n->shadow_mode);
    if (key=="android.shadow_set") {++fake_binding_write_calls;n->shadow_mode=*static_cast<int32_t*>(args[0]);return nullptr;}
    if (key=="android.shadow_mesh_get") return n->shadow_mesh;
    if (key=="android.shadow_mesh_set") {++fake_binding_write_calls;n->shadow_mesh=args[0];return nullptr;}
    if (key=="renderer.is_visible") return Scalar(n->visible);
    if (key=="renderer.set_enabled") { ++fake_binding_write_calls; n->enabled=*static_cast<bool*>(args[0]); return nullptr; }
    if (key=="material.copy") { auto* donor=static_cast<Fake*>(args[0]);if (!donor->shader) donor->shader=Make("shader");n->shader=donor->shader;n->name=donor->name; n->textures=donor->textures; return nullptr; }
    if (key=="material.get_texture_property_ids") { auto* a=Array({}); for (auto [id,tex]:n->textures) a->array.push_back(Scalar(id)); return a; }
    if (key=="material.get_texture_by_id") return n->textures.at(*static_cast<int*>(args[0]));
    if (key=="material.set_texture_by_id") { n->textures[*static_cast<int*>(args[0])]=args[1]; return nullptr; }
    if (key=="texture2d.ctor") { ++texture_ctors;n->width=*static_cast<int*>(args[0]); n->height=*static_cast<int*>(args[1]); n->format=*static_cast<int*>(args[2]); return nullptr; }
    if (key=="texture2d.load_raw_texture_data") { auto* raw=*static_cast<uint8_t**>(args[0]); n->data.assign(raw,raw+*static_cast<int*>(args[1])); return nullptr; }
    if (key=="texture2d.apply") {
        Check(args && !*static_cast<uint8_t*>(args[0]) && *static_cast<uint8_t*>(args[1]),
            "texture upload regenerated mipmaps or retained the CPU copy");
        ++texture_applies;return nullptr;
    }
    if (key=="texture.get_native_texture_ptr") return Scalar(reinterpret_cast<uintptr_t>(object));
    if (key=="texture2d.get_ignore_mip_limit") return Scalar(n->props["ignoreMip"]);
    if (key=="texture2d.set_ignore_mip_limit") {n->props["ignoreMip"]=*static_cast<uint8_t*>(args[0]);return nullptr;}
    if (key=="android.texture_current") return Scalar(1024ull*1024*1024*5);
    if (key.starts_with("android.texture_")) return nullptr;
    if (key=="texture.get_width") return Scalar(n->width);
    if (key=="texture.get_height") return Scalar(n->height);
    if (key=="texture.get_graphics_format") return Scalar(n->format);
    if (key=="graphics_format_utility.get_graphics_format") return Scalar(*static_cast<int*>(args[0]));
    if (key.starts_with("texture.get_")) { const auto found=n->props.find(std::string(key.substr(12))); return Scalar(found==n->props.end()?0:found->second); }
    if (key.starts_with("texture.set_")) { uint32_t bits=0; std::memcpy(&bits,args[0],4); n->props[std::string(key.substr(12))]=bits; return nullptr; }
    if (key=="camera.get_main") return fake_camera;
    if (key=="object.destroy") { ++static_cast<Fake*>(args[0])->destroy_calls; return nullptr; }
    // Windows synchronous delivery first establishes the configured LOD state.
    if (key=="pipeline.current") { static Fake* pipeline=Make("pipeline"); return pipeline; }
    if (key=="pipeline.enable_force_lod0" || key=="pipeline.disable_force_lod0") return nullptr;
    if (key=="quality.get_max_lod") return Scalar(fake_max_lod);
    if (key=="quality.set_max_lod") { fake_max_lod=*static_cast<int32_t*>(args[0]); return nullptr; }
    if (key=="mesh.get_blend_shape_count") { static int zero=0; return Scalar(zero); }
if (key=="mesh.get_blend_shape_name") return nullptr;
std::cerr<<"Unhandled fake call "<<key<<'\n'; std::exit(1);
}
void* BE_CALL UnboxFake(void*,void* value) {
    auto* n=static_cast<Fake*>(value); return n->name=="scalar"?static_cast<void*>(&n->scalar):&n->matrix;
}
int BE_CALL StringFake(void*,const void* value,char* output,size_t size) {
    const auto& text=static_cast<const Fake*>(value)->name;
    if (size<=text.size()) return 0;
    std::memcpy(output,text.c_str(),text.size()+1); return static_cast<int>(text.size());
}
uint32_t BE_CALL RootFake(void*,void*,int) { ++roots; return 1; }
void BE_CALL FreeFake(void*,uint32_t) { --roots; }
void* BE_CALL NewFake(void*,const void*) { return Make(); }
void ParserTests(const std::filesystem::path& path) {
    BemPocData bem; std::string error;
    Check(LoadBem(path,bem,error),error.c_str());
    Check(bem.header.version==1 && bem.components[0].bones.size()==2 && bem.components[0].draws.size()==2,"BEMv1 structure");
    std::ifstream f(path,std::ios::binary); std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)),{});
    auto corrupt=bytes; corrupt.pop_back();
    Check(!ParseBem(corrupt,bem,error) && bem.components.empty(),"truncation accepted");
    corrupt=bytes; corrupt[8]=2; Check(!ParseBem(corrupt,bem,error),"unsupported major accepted");
    Check(ParseBem(bytes,bem,error),"valid package rejected after malformed data");
    BemPocData optimized; BemLoadStats baseline_stats,optimized_stats;
    Check(LoadBem(path,bem,error,{},&baseline_stats),"baseline fixture load failed");
    Check(LoadBem(path,optimized,error,{},&optimized_stats,false,true),"optimized fixture load failed");
    Check(!bem.loading_optimization && optimized.loading_optimization,"loading optimization must be opt-in");
    Check(optimized_stats.payload_ids==baseline_stats.payload_ids &&
        optimized_stats.decoded_cache_remaining_bytes==0 && optimized_stats.payload_move_bytes>0 &&
        optimized_stats.payload_copy_bytes<baseline_stats.payload_copy_bytes,"optimized decoder did not release/move payloads");
    for(size_t i=0;i<bem.components.size();++i)
        Check(bem.components[i].streams==optimized.components[i].streams && bem.components[i].indices==optimized.components[i].indices,
            "optimized geometry bytes differ");
    for(size_t i=0;i<bem.textures.size();++i)
        Check(bem.textures[i].data==optimized.textures[i].data,"optimized texture bytes differ");
    Check(ParseBem(bytes,optimized,error,false,true) && optimized.loading_optimization,"optimized memory reader failed");
    corrupt=bytes; corrupt.pop_back();
    Check(!ParseBem(corrupt,optimized,error,false,true) && optimized.components.empty(),"optimized decoder accepted truncation");
    BE_HostApiV1 host{};
    host.runtime_invoke=InvokeFake; host.object_unbox=UnboxFake; host.copy_managed_string=StringFake;
    host.object_new=NewFake; host.gchandle_new=RootFake; host.gchandle_free=FreeFake;
    g_host=&host; g_material_class.class_info=&host; g_texture2d_class.class_info=&host;
    ConfigureFakeObjectClasses();
    g_array_new_specific=[](void*,uintptr_t size)->void* { auto* a=Make(); a->array.resize(size); return a; };
    for (auto& method:g_methods) { method.method_info=&method; method.resolved=true; }
    {
        ConstructionScope scope;
        auto* r0=Make("renderer0"); auto* r1=Make("renderer1");
        auto* m0=Make("mesh0"); auto* m1=Make("mesh1");
        auto* bone0=Make("bone0"); auto* bone1=Make("bone1");
        auto* pose0=Make(); auto* pose1=Make(); pose1->matrix.m[12]=2;
        m0->poses=Array({pose0}); m1->poses=Array({pose1});
        r0->bones=Array({bone0}); r1->bones=Array({bone1});
        r0->materials=Array({Make("material0")}); r1->materials=Array({Make("material1")});
        auto* original_texture=Make("original");
        for (auto* r:{r0,r1}) static_cast<Fake*>(ArrayValue(r->materials,0))->textures[7]=original_texture;
        r0->mesh=m0; r1->mesh=m1;
        std::vector<PreparedBinding> bindings(2);
        for (int i=0;i<2;++i) {
            auto* r=i?r1:r0; auto& b=bindings[i]; b.component_id=i; b.renderer=r;
            b.original_mesh=r->mesh; b.custom_mesh=Make("replacement"); b.original_bones=r->bones;
            b.original_materials=r->materials; b.custom_materials=r->materials;
        }
        void* poses=nullptr;
        Check(PreparePalette(bem.components[0],bindings[0],bindings,poses),"palette preparation failed");
        Check(ArrayValue(bindings[0].custom_bones,1)==bone1 && ArrayValue(poses,1)==pose1,"cross-source bone/pose pair lost");
        Check(r0->bones==bindings[0].original_bones,"palette published before commit");
        Check(PrepareDrawMaterials(bem.components[0],bindings[0],bindings,bem),"draw materials failed");
        void* a=ArrayValue(bindings[0].custom_materials,0); void* b=ArrayValue(bindings[0].custom_materials,1);
        Check(a!=b && ObjectName(a)=="material0" && ObjectName(b)=="material1","donor materials not separated");
        auto* tex_a=static_cast<Fake*>(static_cast<Fake*>(a)->textures[7]);
        auto* tex_b=static_cast<Fake*>(static_cast<Fake*>(b)->textures[7]);
        Check(tex_a!=tex_b && tex_a->data[0]==1 && tex_b->data[0]==2 && original_texture->data.empty(),"same-name per-draw textures leaked across materials");
        // Typhoea cloth_05 shares one native mask between clear-coat and
        // fresnel properties. Both slots must retain one replacement object.
        auto* alias_material=Make("alias_material"); auto* unrelated=Make("unrelated");
        alias_material->textures={{7,original_texture},{42,original_texture},{99,unrelated}};
        TextureTransactionCache alias_cache;
        Check(ApplyTextureMask(alias_material,1,bem,alias_cache),"same source texture in multiple slots rejected");
        Check(alias_material->textures[7]==alias_material->textures[42] &&
            alias_material->textures[7]!=original_texture && alias_cache.built.size()==1,
            "shared texture properties did not receive one replacement");
        Check(alias_material->textures[99]==unrelated && original_texture->data.empty(),
            "shared-slot replacement changed an unrelated slot or original texture");
        auto* ambiguous_material=Make("ambiguous_material"); auto* other_original=Make("original");
        ambiguous_material->textures={{7,original_texture},{42,other_original}};
        TextureTransactionCache refused_cache;
        Check(!ApplyTextureMask(ambiguous_material,1,bem,refused_cache) && refused_cache.built.empty() &&
            ambiguous_material->textures[7]==original_texture && ambiguous_material->textures[42]==other_original,
            "distinct same-name source textures accepted or changed");
        auto* missing_material=Make("missing_material"); missing_material->textures={{99,unrelated}};
        Check(!ApplyTextureMask(missing_material,1,bem,refused_cache) && refused_cache.built.empty() &&
            missing_material->textures[99]==unrelated,"missing texture name was guessed or changed");
        auto* conflict_material=Make("conflict_material"); conflict_material->textures={{7,original_texture},{42,original_texture}};
        Check(!ApplyTextureMask(conflict_material,3,bem,refused_cache),"two payloads for the same slots accepted");
        auto unchecked_bem=bem; unchecked_bem.skip_validation=true;
        auto* unchecked_material=Make("unchecked_material");
        unchecked_material->textures={{7,original_texture},{42,other_original},{99,unrelated}};
        TextureTransactionCache unchecked_cache;
        Check(ApplyTextureMask(unchecked_material,1,unchecked_bem,unchecked_cache) &&
            unchecked_material->textures[7]==unchecked_material->textures[42] &&
            unchecked_material->textures[7]!=original_texture,"developer mode still rejected ambiguous texture names");
        Check(ApplyTextureMask(missing_material,1,unchecked_bem,unchecked_cache) &&
            missing_material->textures[99]==unrelated,"developer mode changed an unmatched texture");
        auto repeated=bem.components[0]; repeated.draws[1]=repeated.draws[0]; repeated.material_names[1]=repeated.material_names[0];
        auto repeated_target=bindings[0];
        Check(PrepareDrawMaterials(repeated,repeated_target,bindings,bem),"repeated material preparation failed");
        auto* repeat_a=static_cast<Fake*>(ArrayValue(repeated_target.custom_materials,0));
        auto* repeat_b=static_cast<Fake*>(ArrayValue(repeated_target.custom_materials,1));
        Check(repeat_a!=repeat_b && repeat_a->textures[7]==repeat_b->textures[7],"same immutable payload/sampler not reused");
        for(bool optimize:{false,true}) {
            Fake* first_texture=nullptr; Fake* second_texture=nullptr; Fake* distinct_texture=nullptr;
            {
                ConstructionScope transaction;
                auto experimental=bem; experimental.loading_optimization=optimize;
                auto single=bem.components[0]; single.draws.resize(1); single.material_names.resize(1);
                auto first_target=bindings[0],second_target=bindings[1];
                TextureTransactionCache cache;
                Check(PrepareDrawMaterials(single,first_target,bindings,experimental,&cache) &&
                    PrepareDrawMaterials(single,second_target,bindings,experimental,&cache),"transaction materials failed");
                first_texture=static_cast<Fake*>(static_cast<Fake*>(ArrayValue(first_target.custom_materials,0))->textures[7]);
                second_texture=static_cast<Fake*>(static_cast<Fake*>(ArrayValue(second_target.custom_materials,0))->textures[7]);
                // 2026-10-03: one upload per selected entry + donor sampler state
                // per transaction, independent of loading_optimization.
                Check(first_texture==second_texture && cache.built.size()==1 && transaction.texture_dedup_hits==1 &&
                    transaction.texture_dedup_bytes==experimental.textures[0].info.data_size && transaction.texture_references==2,
                    "same entry/sampler was uploaded twice in one transaction");
                // A source Texture with a different sampler state keeps its own copy.
                other_original->props["wrap_mode"]=1;
                auto* different_material=Make("material0"); different_material->textures={{7,other_original}};
                auto distinct=bindings[0]; distinct.original_materials=Array({different_material}); distinct.donor_materials=nullptr;
                auto keep=single; keep.keep_material_names={"material0"}; keep.keep_material_overrides={{0,0,1}};
                Check(PrepareKeepMaterials(keep,distinct,experimental,&cache),"different source texture preparation failed");
                distinct_texture=static_cast<Fake*>(static_cast<Fake*>(ArrayValue(distinct.custom_materials,0))->textures[7]);
                Check(distinct_texture!=first_texture && distinct_texture->props["wrap_mode"]==1,"different sampler source was incorrectly merged");
                Check(cache.built.size()==2,"sampler state missing from transaction key");
                // Another source Texture object with the SAME sampler state shares the upload.
                auto* same_sampler=Make("original"); auto* same_material=Make("material0"); same_material->textures={{7,same_sampler}};
                auto shared=bindings[0]; shared.original_materials=Array({same_material}); shared.donor_materials=nullptr;
                Check(PrepareKeepMaterials(keep,shared,experimental,&cache) &&
                    static_cast<Fake*>(ArrayValue(shared.custom_materials,0))->textures[7]==first_texture,
                    "equal sampler state from another donor Texture was uploaded again");
                other_original->props.erase("wrap_mode");
                const uint64_t expected_textures=2;
                Check(transaction.texture_constructed==expected_textures &&
                    transaction.texture_submitted==expected_textures &&
                    transaction.texture_payload_bytes==expected_textures*experimental.textures[0].data.size() &&
                    transaction.largest_texture_payload_bytes==experimental.textures[0].data.size(),
                    "upload counters do not represent actual unique texture submissions");
                auto invalid=single; invalid.material_names[0]="wrong";
                Check(!PrepareDrawMaterials(invalid,second_target,bindings,experimental,&cache),"failure fixture unexpectedly prepared");
                // Leave transaction unpublished to exercise shared asset cleanup.
            }
            Check(first_texture->destroy_calls==1 && distinct_texture->destroy_calls==1,
                "failed transaction leaked or destroyed shared texture twice");
            Check(original_texture->destroy_calls==0 && other_original->destroy_calls==0,
                "failed texture transaction destroyed original assets");
        }
        auto bad_component=bem.components[0]; bad_component.bone_names[1]="wrong";
        auto temporary=bindings[0];
        Check(!PreparePalette(bad_component,temporary,bindings,poses),"wrong bone identity accepted");
        r1->matrix.m[12]=3; temporary=bindings[0];
        Check(!PreparePalette(bem.components[0],temporary,bindings,poses),"different mesh space accepted");
        r1->matrix.m[12]=0;
        reject_material_renderer=r1;
        Check(CommitResource<PreparedBinding>(bindings,ApplyPreparedBinding,RestorePreparedBinding)==CommitResult::Restored,"partial failure not rolled back");
        Check(r0->bones==bindings[0].original_bones && r0->mesh==m0 && r0->materials==bindings[0].original_materials,"rollback did not restore complete renderer");
        // Production groups independent components, but a paired proxy (same
        // ID) must roll back together with its visible renderer.
        rejected=false;
        auto grouped=bindings;grouped[1].component_id=grouped[0].component_id;
        CompletedResource paired;
        Check(PublishModelBindings(grouped,paired)==CommitResult::Restored && r0->mesh==m0 && r1->mesh==m1,
            "failed proxy left its visible component modified");
        rejected=false;
        CompletedResource published;
        published.bindings.resize(2);published.bindings[1].component_id=1;
        auto local=bindings;
        Check(PublishModelBindings(local,published)==CommitResult::Committed &&
            r0->mesh==bindings[0].custom_mesh && r1->mesh==m1 &&
            local.size()==1 && published.bindings.size()==1 && !published.bindings.front().component_id,
            "independent component failed to survive sibling rollback");
        Check(CommitResource<PreparedBinding>(bindings,ApplyPreparedBinding,RestorePreparedBinding)==CommitResult::Committed,"commit rejected");
        scope.published=true;
    }
    Check(roots==0,"construction roots leaked");
    g_host=nullptr;
}
void RegistryTests(const std::filesystem::path& path) {
    auto filename=path.filename().u8string();
    const std::string config="[CustomModel]\nstandalone_lod=true\n[Mod.test]\nenabled=true\npackage="+
        std::string(reinterpret_cast<const char*>(filename.data()),filename.size())+"\nappearance=hidden\n";
    ModRegistry registry; std::string error;
    Check(ParseModRegistry(config,path.parent_path(),registry,error),error.c_str());
    ModRegistry moved=std::move(registry);
    Check(moved.standalone_lod && moved.enabled.size()==1 && moved.enabled[0].appearance=="hidden","appearance/LOD selection lost");
    Check(!moved.skip_validation && !moved.enabled[0].skip_validation,"validation must be enabled by default");
    Check(!moved.compatibility_mode && moved.enabled[0].migrate_legacy &&
          moved.enabled[0].prefab_cache==std::filesystem::path(path).concat(".prefab")/"current.json",
          "legacy packages should try the adjacent private cache by default");
    auto compatible=config;
    compatible.insert(compatible.find('\n')+1,"compatibility_mode=true\n");
    Check(ParseModRegistry(compatible,path.parent_path(),registry,error) && registry.compatibility_mode &&
          registry.enabled.size()==1 && !registry.enabled[0].UsesPrefab() && registry.enabled[0].prefab_cache.empty() &&
          registry.enabled[0].selection_key!=moved.enabled[0].selection_key &&
          registry.enabled[0].appearance==moved.enabled[0].appearance,
          "compatibility mode must bypass only the old package's prefab route and preserve its appearance");
    Check(moved.Match("world(Clone)") && std::string(moved.Match("ui")->adapter->components[1].name)=="mesh1","owned adapter invalid after move");
    Check(ParseModRegistry(config+"[Mod.duplicate]\nenabled=true\npackage="+
        std::string(reinterpret_cast<const char*>(filename.data()),filename.size())+"\n",path.parent_path(),registry,error),error.c_str());
    Check(registry.enabled.empty(),"conflicting enabled packages were not disabled");
    std::string unchecked_config=config;
    unchecked_config.insert(unchecked_config.find('\n')+1,"skip_validation=true\n");
    Check(ParseModRegistry(unchecked_config,path.parent_path(),registry,error) && registry.skip_validation &&
        registry.enabled.size()==1 && registry.enabled[0].skip_validation,"developer option not passed to the package loader");
    unchecked_config.replace(unchecked_config.find("skip_validation=true"),20,"skip_validation=invalid");
    Check(!ParseModRegistry(unchecked_config,path.parent_path(),registry,error),"malformed developer option accepted");
    std::string force_config=config;
    force_config.insert(force_config.find('\n')+1,"force_apply=true\n");
    Check(ParseModRegistry(force_config,path.parent_path(),registry,error) && registry.force_apply && !registry.skip_validation &&
        registry.enabled.size()==1,"force apply option not parsed");
    Check(!ParseModRegistry(std::string("[CustomModel]\nforce_apply=invalid\n"),path.parent_path(),registry,error),
        "malformed force apply option accepted");
    std::string experimental=config;
    experimental.insert(experimental.find('\n')+1,"hot_switch=true\nfast_loading=false\nloading_optimization=false\n");
    Check(ParseModRegistry(experimental,path.parent_path(),registry,error) && registry.hot_switch && !registry.fast_loading &&
        registry.loading_optimization && registry.enabled[0].loading_optimization,"options not propagated or legacy key not ignored");
    auto owner=registry.owned_adapters[0]; auto key=registry.enabled[0].selection_key;
    Check(ParseModRegistry(config,path.parent_path(),registry,error) && !registry.hot_switch && registry.fast_loading &&
        registry.loading_optimization && registry.enabled[0].loading_optimization,
        "default hot switch must be off, fast loading and payload optimization on");
    Check(std::string(owner->adapter.id)=="chr_test","old adapter lifetime lost across registry replacement");
    Check(registry.enabled[0].selection_key==key,"upload pacing must not change the parse cache identity");
    const auto default_key=registry.enabled[0].selection_key;
    std::string default_selection=config; default_selection.replace(default_selection.find("appearance=hidden"),17,"appearance=default");
    Check(ParseModRegistry(default_selection,path.parent_path(),registry,error) && registry.enabled[0].selection_key!=default_key,
        "appearance/options absent from selection cache identity");
    g_registry=std::move(registry); g_registry.hot_switch=true; g_registry_root=path.parent_path();
    const auto working_key=g_registry.enabled[0].selection_key;
    Check(!InstallRegistryUpdate("[CustomModel]\nhot_switch=true\n[Mod.bad]\nenabled=true\npackage=missing.bem\n") &&
        g_registry.enabled.size()==1 && g_registry.enabled[0].selection_key==working_key,
        "metadata-refused candidate was treated as disabling the working package");
    std::string flags=default_selection;
    flags.insert(flags.find('\n')+1,"hot_switch=true\nfast_loading=true\nclone_support=true\n");
    Check(InstallRegistryUpdate(flags) && g_registry.enabled.size()==1 && g_fast_loading &&
        !g_force_apply_runtime.load() && g_registry.enabled[0].selection_key==working_key,
        "upload pacing or legacy clone preference invalidated a valid selection");
    flags.insert(flags.find('\n')+1,"force_apply=true\n");
    Check(InstallRegistryUpdate(flags) && g_force_apply_runtime.load() &&
        g_registry.enabled[0].selection_key!=working_key,"force mode did not invalidate an earlier refusal");
    const auto forced_key=g_registry.enabled[0].selection_key;
    Check(InstallRegistryUpdate(flags+"[Mod.bad]\nenabled=true\npackage=missing.bem\n") &&
        g_registry.enabled.size()==1 && g_registry.enabled[0].selection_key==forced_key,
        "one rejected package blocked an unrelated selection");
    auto removed=flags;
    removed.replace(removed.find("appearance=default"),18,"appearance=removed");
    Check(InstallRegistryUpdate(removed) && g_registry.enabled[0].appearance=="default",
        "nonfatal appearance fallback blocked hot reload");
    Check(InstallRegistryUpdate("[CustomModel]\nhot_switch=true\n") && g_registry.enabled.empty(),
        "explicitly disabling all packages rejected");
    std::string reenabling=default_selection; reenabling.insert(reenabling.find('\n')+1,"hot_switch=true\n");
    Check(InstallRegistryUpdate(reenabling) && g_registry.enabled.size()==1,"re-enabling a valid package rejected");
    g_registry={}; g_payload_cache.clear();
    experimental.replace(experimental.find("hot_switch=true"),15,"hot_switch=invalid");
    Check(!ParseModRegistry(experimental,path.parent_path(),registry,error),"invalid hot switch flag accepted");
}
std::map<uint32_t,void*> tracked_handles;
std::set<uint32_t> weak_handles;
uint32_t next_handle=1;
uint32_t BE_CALL TrackedRoot(void*,void* object,int) { const auto handle=next_handle++; tracked_handles[handle]=object; ++roots; return handle; }
void BE_CALL TrackedFree(void*,uint32_t handle) { Check(tracked_handles.erase(handle)==1,"invalid hot-switch handle release"); weak_handles.erase(handle); --roots; }
uint32_t TrackedWeak(void* object,bool) { const auto handle=TrackedRoot(nullptr,object,0); weak_handles.insert(handle); return handle; }
// Strong (non-weak) GC handles currently targeting `object`.
size_t StrongHandlesTo(void* object) {
    return size_t(std::count_if(tracked_handles.begin(),tracked_handles.end(),[&](const auto& entry){
        return entry.second==object && !weak_handles.contains(entry.first);}));
}
void CpuGeometryTests() {
    BE_HostApiV1 host{};host.runtime_invoke=InvokeFake;host.object_unbox=UnboxFake;
    host.gchandle_new=TrackedRoot;host.gchandle_free=TrackedFree;g_host=&host;
    for(auto& method:g_methods) {method.method_info=&method;method.resolved=true;}
    g_weak_new=[](void* object,bool)->uint32_t{return TrackedRoot(nullptr,object,0);};
    g_weak_target=[](uint32_t handle)->void*{const auto found=tracked_handles.find(handle);return found==tracked_handles.end()?nullptr:found->second;};
    g_enabled=true;g_stopping=false;g_pump_thread=GetCurrentThreadId();
    BemComponent component;component.info.vertex_count=3;component.info.index_count=3;
    component.info.index_element_size=2;component.info.stride0=12;component.info.stride1=8;component.info.stride2=12;
    component.attributes={{0,0,3,0},{4,0,2,1},{12,4,4,2},{13,6,4,2}};
    component.streams[0].resize(36);component.streams[1].resize(24);component.streams[2].resize(36);component.indices.resize(6);
    const float xyz[]{1,2,3,4,5,6,7,8,9};std::memcpy(component.streams[0].data(),xyz,sizeof(xyz));
    const uint16_t indices[]{0,1,2};std::memcpy(component.indices.data(),indices,sizeof(indices));component.draws={{0,3,0,0,0,0,0}};
    struct Copy {bool called=false;std::vector<float> positions;std::vector<uint32_t> indices;uint32_t stride=0;};
    const auto visitor=[](void* context,const BE_CustomModelGeometryV1* view)->BE_Result {
        auto& copy=*static_cast<Copy*>(context);
        Check(view->version==1 && view->struct_size==sizeof(*view) && view->draw_count==1 && view->draws[0].index_count==3,"bad geometry bridge descriptor");
        copy.called=true;copy.positions.assign(view->positions_xyz,view->positions_xyz+size_t(view->vertex_count)*3);
        copy.indices.assign(view->indices,view->indices+view->index_count);copy.stride=view->skin_stride;return BE_Result_Ok;
    };
    auto* mesh=Make("custom-mesh");Copy copy;
    {ConstructionScope scope;RememberCpuGeometry(mesh,component);}
    Check(BetterEndfieldNext_QueryCustomModelGeometryV1(mesh,visitor,&copy)==BE_Result_Ok && copy.called && copy.stride==12 && copy.positions[0]==1 && copy.indices==std::vector<uint32_t>({0,1,2}),"geometry bridge did not copy current positions/skin/index");
    const float changed=11;std::memcpy(component.streams[0].data(),&changed,4);
    {ConstructionScope scope;RememberCpuGeometry(mesh,component);}
    copy={};Check(BetterEndfieldNext_QueryCustomModelGeometryV1(mesh,visitor,&copy)==BE_Result_Ok && copy.positions[0]==11 && g_cpu_geometry.size()==1,"geometry bridge retained prior positions for the same mesh");
    Check(BetterEndfieldNext_QueryCustomModelGeometryV1(Make("unregistered"),visitor,&copy)==BE_Result_NotFound,"geometry bridge confused unregistered mesh identity");
    Check(BetterEndfieldNext_QueryCustomModelGeometryV1(mesh,nullptr,&copy)==BE_Result_InvalidArgument,"geometry bridge accepted missing visitor");
    g_pump_thread=0;Check(BetterEndfieldNext_QueryCustomModelGeometryV1(mesh,visitor,&copy)==BE_Result_NotReady,"geometry bridge allowed wrong thread");g_pump_thread=GetCurrentThreadId();
    // A live managed address whose weak target now has another Unity instance ID
    // must not inherit an old generated mesh's CPU data.
    tracked_handles[g_cpu_geometry[0]->mesh.handle]=Make("reused-address");
    Check(BetterEndfieldNext_QueryCustomModelGeometryV1(mesh,visitor,&copy)==BE_Result_NotFound && g_cpu_geometry.empty() && !g_cpu_geometry_bytes,"geometry bridge accepted stale Unity identity");
    auto oversized=component;oversized.info.vertex_count=UINT32_MAX;
    {ConstructionScope scope;RememberCpuGeometry(mesh,oversized);}
    Check(g_cpu_geometry.empty(),"geometry bridge exceeded memory budget");
    g_cpu_geometry.clear();g_cpu_geometry_bytes=0;g_cpu_geometry_serial=0;g_enabled=false;g_pump_thread=0;
    Check(roots==0 && tracked_handles.empty(),"geometry bridge leaked strong/weak references");
    g_weak_new=nullptr;g_weak_target=nullptr;g_host=nullptr;
    std::cout<<"PASS bounded CPU geometry bridge: current morph positions, stable draw indices, weak identity, fallback, thread and ownership\n";
}
void StaticResourceTests() {
    BE_HostApiV1 host{};host.runtime_invoke=InvokeFake;host.object_unbox=UnboxFake;host.copy_managed_string=StringFake;
    host.object_new=NewFake;host.gchandle_new=TrackedRoot;host.gchandle_free=TrackedFree;g_host=&host;
    g_weak_new=TrackedWeak;
    g_weak_target=[](uint32_t handle)->void* {const auto it=tracked_handles.find(handle);return it==tracked_handles.end()?nullptr:it->second;};
    ConfigureFakeObjectClasses();
    g_array_new_specific=[](void*,uintptr_t count)->void* {auto* n=Make();n->array.resize(count);return n;};
    for (auto& method:g_methods) {method.method_info=&method;method.resolved=true;}
    g_renderer_class.type_object=Make("Renderer");g_static_renderer_class.class_info=Make("MeshRenderer");
    g_mesh_filter_class.type_object=Make("MeshFilter");g_material_class.class_info=Make("Material");
    auto owner=std::make_shared<OwnedCharacterAdapter>();owner->id="wpn_test";owner->world=owner->ui="wpn_test_postmodel";
    owner->names={"blade_mesh"};owner->components={{owner->names[0].c_str(),6,"Meshes/blade",true}};
    owner->adapter={owner->id.c_str(),owner->world.c_str(),owner->ui.c_str(),"",false,owner->components,"weapon","assets/test/wpn_test_postmodel.prefab",0,true};
    g_registry={};g_registry.owned_adapters.push_back(owner);g_hot_switch_runtime=true;
    auto* asset=GameObject(owner->world);auto* group=Make("Meshes");group->parent=asset;
    auto* renderer=Make("blade");renderer->parent=group;renderer->runtime_class=const_cast<void*>(g_static_renderer_class.class_info);
    auto* filter=Make("filter");renderer->filter=filter;filter->mesh=Make("blade_mesh");
    renderer->materials=Array({Make("blade_material")});asset->array={renderer};
    BemPocData bem;BemComponent component;component.static_mesh=true;component.info.component_id=0;
    component.info.original_index_count=6;bem.components.push_back(component);
    {
        ConstructionScope scope;
        Check(MakeSmallModelPlan(bem)->data.components[0].static_mesh,"job plan lost static renderer kind");
        auto lower_lod=owner->adapter;lower_lod.receiver_lod=1;
        Check(!ValidatePayloadAdapter(lower_lod,bem),"unsupported Windows explicit nonzero LOD silently accepted");
        auto contradictory=owner->adapter;const std::array<ComponentIdentity,1> wrong_lod{{{"blade_mesh",6,"Mesh_all/lod1/blade",true}}};
        contradictory.components=wrong_lod;bem.skip_validation=true;
        Check(!ValidatePayloadAdapter(contradictory,bem),"developer validation flag bypassed explicit receiver LOD contradiction");bem.skip_validation=false;
        std::vector<PreparedBinding> bindings;
        Check(CaptureGenericResourceBindings(owner->adapter,bem,asset,bindings) && bindings.size()==1,"explicit static receiver capture failed");
        Check(bindings[0].original_mesh==filter->mesh && !bindings[0].original_bones,"static capture did not use the same-object MeshFilter");
        {
            BemPocData ordered=bem;auto& c=ordered.components[0];
            c.draws.resize(2);c.draw_material_overrides.resize(2);
            c.draws[0].material_slot=1;c.draws[1].material_slot=0;
            c.draw_material_overrides[0].floats.push_back({"_Audit",0.25f});
            c.draw_material_overrides[1].floats.push_back({"_Audit",0.75f});
            std::vector<PreparedBinding> captured;
            Check(CaptureGenericResourceBindings(owner->adapter,ordered,asset,captured) &&
                captured[0].material_overrides.size()==2 &&
                captured[0].material_overrides[0].floats[0].second==0.25f &&
                captured[0].material_overrides[1].floats[0].second==0.75f,
                "driver restore snapshots followed donor slots instead of generated draw order");
        }
        void* poses=reinterpret_cast<void*>(1);
        Check(PreparePalette(component,bindings[0],bindings,poses) && !poses && !bindings[0].custom_bones,"static palette required bones");
        auto malformed=component;malformed.bones.push_back({0,0,0});
        Check(!PreparePalette(malformed,bindings[0],bindings,poses),"static palette accepted bones");
        auto* original=filter->mesh;auto* replacement=Make("replacement_blade");
        bindings[0].custom_mesh=replacement;bindings[0].custom_materials=renderer->materials;
        reject_material_renderer=renderer;rejected=false;
        Check(CommitResource<PreparedBinding>(bindings,ApplyPreparedBinding,RestorePreparedBinding)==CommitResult::Restored && filter->mesh==original,
            "static MeshFilter was not rolled back after material failure");
        reject_material_renderer=nullptr;rejected=false;
        CompletedResource record;
        Check(RememberResource(owner->adapter,asset,bindings,record,"static",true),"static Original record required a bone array");
        Check(CommitResource<PreparedBinding>(bindings,ApplyPreparedBinding,RestorePreparedBinding)==CommitResult::Committed && filter->mesh==replacement,
            "static MeshFilter commit failed");
        g_completed.push_back(std::move(record));
        Check(IsCompletedResource(owner->adapter,asset,"static"),"static completion identity did not match");
        // A completed root whose receiver shows the Original again (the asset was reloaded, or an
        // earlier rollback restored it) must be re-prepared. Refusing it left the receiver on the
        // original model for the rest of the session.
        filter->mesh=original;bindings.clear();
        Check(CaptureGenericResourceBindings(owner->adapter,bem,asset,bindings) && bindings.size()==1 &&
            bindings[0].original_mesh==original,"pristine receiver on a completed root was refused instead of re-prepared");
        // An unrelated Mesh of the same name/count must still not be promoted to pristine.
        filter->mesh=Make("blade_mesh");bindings.clear();
        Check(!CaptureGenericResourceBindings(owner->adapter,bem,asset,bindings),
            "unknown Mesh on a completed root was promoted to pristine");
        filter->mesh=replacement;
        auto* clone=GameObject(owner->world+"(Clone)#7");auto* clone_group=Make("Meshes");clone_group->parent=clone;
        auto* clone_renderer=Make("blade");clone_renderer->parent=clone_group;clone_renderer->runtime_class=const_cast<void*>(g_static_renderer_class.class_info);
        auto* clone_filter=Make("filter");clone_filter->mesh=replacement;clone_renderer->filter=clone_filter;
        clone_renderer->materials=renderer->materials;clone->array={clone_renderer};
        Check(IsCompletedResource(owner->adapter,clone,"static"),"pooled static clone was not recognized");
        std::vector<PreparedBinding> restore;
        std::vector<uint32_t> rejected_restore;
        Check(PrepareDisabledResource(clone,&owner->adapter,restore,rejected_restore) && rejected_restore.empty(),"static clone Original recovery failed");
        Check(CommitResource<PreparedBinding>(restore,ApplyPreparedBinding,RestorePreparedBinding)==CommitResult::Committed && clone_filter->mesh==original,
            "static clone disable failed to restore Original MeshFilter");
        auto root_adapter=owner->adapter;const std::array<ComponentIdentity,1> root_components{{{"blade_mesh",6,"",true}}};
        root_adapter.components=root_components;renderer->transform=asset;GenericMatching::ReceiverKey root_key;
        Check(MakeReceiverKey(root_adapter,asset,renderer,root_key) && root_key.path.empty(),"explicit root renderer was rejected");
        renderer->transform=nullptr;renderer->filter=nullptr;bindings.clear();
        Check(!CaptureGenericResourceBindings(owner->adapter,bem,asset,bindings),"static receiver without MeshFilter accepted");
        renderer->filter=filter;
        auto nested=owner->adapter;const std::array<ComponentIdentity,1> other_path{{{"blade_mesh",6,"Weapon/Meshes/blade",true}}};nested.components=other_path;
        Check(!CaptureGenericResourceBindings(nested,bem,asset,bindings),"explicit static receiver fell back to matching mesh name outside declared path");
    }
    g_completed.clear();g_original_mesh_pins.clear();g_registry={};g_hot_switch_runtime=false;
    Check(roots==0 && tracked_handles.empty(),"static resource test leaked handles");
    g_renderer_class={};g_static_renderer_class={};g_mesh_filter_class={};g_weak_new=nullptr;g_weak_target=nullptr;g_host=nullptr;
    std::cout<<"PASS static MeshFilter capture, exact path, rollback, pooled clone, disable and no-skin contract\n";
}
void HotSwitchTests(const std::filesystem::path& path) {
    BemPocData payload; std::string error; Check(LoadBem(path,payload,error),error.c_str());
    // Keep geometry lets the fixture exercise the production donor/material,
    // resource identity and rollback paths without a graphics device.
    for (auto& component:payload.components) {
        component.info.flags=kComponentFlagNoGeometry; component.info.original_index_count=6;
        component.keep_material_overrides={{0,0,1}};
        component.keep_material_names={"material"+std::to_string(component.info.component_id)};
    }
    BE_HostApiV1 host{}; host.runtime_invoke=InvokeFake; host.object_unbox=UnboxFake; host.copy_managed_string=StringFake;
    host.object_new=NewFake; host.gchandle_new=TrackedRoot; host.gchandle_free=TrackedFree;
    g_host=&host; g_material_class.class_info=&host; g_texture2d_class.class_info=&host;
    fake_transform_type=Make("TransformType");
    host.resolve_class=[](void*,const char*,const char*,const char* name,BE_ResolvedClassV1* type)->BE_Result {
        if (std::string_view(name)!="Transform") return BE_Result_NotReady;
        type->class_info=fake_transform_type; type->type_object=fake_transform_type; return BE_Result_Ok;
    };
    g_weak_new=[](void* object,bool)->uint32_t { return TrackedRoot(nullptr,object,0); };
    g_weak_target=[](uint32_t handle)->void* { const auto found=tracked_handles.find(handle); return found==tracked_handles.end()?nullptr:found->second; };
    ConfigureFakeObjectClasses();
    g_array_new_specific=[](void*,uintptr_t count)->void* { auto* a=Make(); a->array.resize(count); return a; };
    for (auto& method:g_methods) { method.method_info=&method; method.resolved=true; }
    auto owner=std::make_shared<OwnedCharacterAdapter>(); owner->id="chr_test"; owner->world="world"; owner->ui="ui";
    owner->names={"mesh0","mesh1"}; for (const auto& name:owner->names) owner->components.push_back({name.c_str(),6});
    owner->adapter={owner->id.c_str(),owner->world.c_str(),owner->ui.c_str(),"",false,owner->components};
    g_registry={}; g_registry.hot_switch=true; g_registry.owned_adapters.push_back(owner); g_hot_switch_runtime=true;
    auto* asset=GameObject("world"); auto* original_texture=Make("original");
    auto* mesh_all=Make("Mesh_all");mesh_all->parent=asset;auto* lod0=Make("lod0");lod0->parent=mesh_all;
    asset->transforms=Array({mesh_all,lod0});
    std::array<Fake*,2> renderers{},original_materials{};
    for (int i=0;i<2;++i) {
        auto* renderer=Make("mesh"+std::to_string(i)); renderer->parent=lod0;
        renderer->mesh=Make(renderer->name);auto* original_bone=Make("bone"+std::to_string(i));original_bone->parent=asset;
        renderer->bones=Array({original_bone});static_cast<Fake*>(asset->transforms)->array.push_back(original_bone);
        static_cast<Fake*>(renderer->mesh)->poses=Array({Make()});
        auto* material=Make("material"+std::to_string(i)); material->textures[7]=original_texture;
        renderer->materials=original_materials[i]=Array({material}); renderers[i]=renderer; asset->array.push_back(renderer);
    }
    {
        ConstructionScope scope;
        auto mapped=owner->adapter;
        mapped.id="chr_0025_ardelia";
        const std::array<ComponentIdentity,2> names{{
            {"S_actor_ardelia_fur_01_lod0_20",6},{"mesh1",6}}};
        mapped.components=names;
        auto* source=static_cast<Fake*>(renderers[0]->mesh);
        const auto original_renderer_name=renderers[0]->name,original_mesh_name=source->name;
        renderers[0]->name="S_actor_ardelia_fur_01_lod0";
        source->name="S_actor_ardelia_fur_01_lod0_20";
        std::vector<PreparedBinding> bindings;
        Check(PrepareResource(mapped,payload,asset,bindings),"exact Ardelia Mesh/renderer mapping rejected by production preparation");
        Check(DonorMesh(bindings[0])==source && source->name==names[0].name,
            "renderer mapping changed the validated source Mesh identity");
        source->name=renderers[0]->name;bindings.clear();
        Check(PrepareResource(mapped,payload,asset,bindings) && bindings.size()==1 &&
            bindings.front().renderer==renderers[1] && bindings.front().component_id==1 &&
            renderers[0]->mesh==source,"mismatched Mesh was accepted or blocked the independent component");
        source->name=original_mesh_name;renderers[0]->name=original_renderer_name;
    }
    auto publish=[&](const char* key,uint8_t value,bool reject) {
        ConstructionScope scope; payload.textures[0].data.assign(8,value);
        std::vector<PreparedBinding> bindings;
        Check(PrepareResource(owner->adapter,payload,asset,bindings),"hot switch could not rebuild from pristine donor");
        if (!g_completed.empty()) {
            // Original materials are held weakly and re-collected into a fresh
            // array; the donor must hold the same Original material objects.
            auto* donor=static_cast<Fake*>(DonorMaterials(bindings[0]));
            Check(donor && donor->array==static_cast<Fake*>(original_materials[0])->array,"hot switch used previous package as material donor");
        }
        CompletedResource record; Check(RememberResource(owner->adapter,asset,bindings,record,key),"hot switch original snapshot not saved");
        reject_material_renderer=reject?renderers[1]:nullptr; rejected=false;
        const auto result=CommitResource<PreparedBinding>(bindings,ApplyPreparedBinding,RestorePreparedBinding);
        if (reject) { Check(result==CommitResult::Restored,"failed package switch not rolled back"); return; }
        Check(result==CommitResult::Committed,"hot switch commit failed"); scope.published=true; PublishCompleted(std::move(record),asset);
        Check(IsCompletedResource(owner->adapter,asset,key),"current selection not deduplicated");
        Check(!IsCompletedResource(owner->adapter,asset,"other"),"previous selection blocked a new package");
        Check(static_cast<Fake*>(static_cast<Fake*>(ArrayValue(renderers[0]->materials,0))->textures[7])->data[0]==value,
            "wrong package texture after hot switch");
        Check(std::count_if(g_completed.begin(),g_completed.end(),[&](const auto& record){return record.root.Get()==asset;})==1,
            "cached-root switches accumulated active completed generations");
    };
    publish("A",1,false); auto* a_materials=renderers[0]->materials; auto* a_materials1=renderers[1]->materials;
    publish("B",2,false); auto* b_materials=renderers[0]->materials;
    Check(a_materials!=b_materials,"A to B reused generated materials");
    {
        ConstructionScope scope; auto* clone=GameObject("world(Clone)");
        auto* clone_mesh_all=Make("Mesh_all");clone_mesh_all->parent=clone;auto* clone_lod=Make("lod0");clone_lod->parent=clone_mesh_all;
        auto* clone0=Make("mesh0"); clone0->parent=clone_lod; clone0->mesh=renderers[0]->mesh;
        clone0->materials=a_materials; auto* bone=Make("bone0"); bone->parent=clone;
        clone0->bones=Array({bone}); clone->array={clone0}; clone->transforms=Array({bone});
        PreparedBinding binding; binding.component_id=1; binding.renderer=clone0;
        binding.original_mesh=clone0->mesh; binding.original_bones=clone0->bones; binding.original_materials=clone0->materials;
        Check(UseSavedOriginal(clone,binding) && binding.saved_original && SameMaterialSet(DonorMaterials(binding),original_materials[0]) &&
            ArrayValue(DonorBones(binding),0)==bone,
            "old natural clone lost original renderer donor after template A to B");
        Check(binding.original_materials==a_materials,"clone rollback stopped pointing at package A");
        auto* clone1=Make("mesh1"); clone1->parent=clone_lod; clone1->mesh=renderers[1]->mesh;
        auto* clone_bone1=Make("bone1");clone_bone1->parent=clone;static_cast<Fake*>(clone->transforms)->array.push_back(clone_bone1);
        clone1->materials=a_materials1; clone1->bones=Array({clone_bone1}); clone->array.push_back(clone1);
        Check(IsCompletedResource(owner->adapter,clone,"A") && !IsCompletedResource(owner->adapter,clone,"B"),
            "retired clone lineage confused old and current selection");
    }
    {
        ConstructionScope scope; const auto mesh_before=renderers[0]->mesh,bones_before=renderers[0]->bones;
        auto* previous_mesh=Make("previous-custom"); previous_mesh->poses=Array({Make("wrong-pose")});
        renderers[0]->mesh=previous_mesh; renderers[0]->bones=Array({Make("wrong-bone")});
        std::vector<PreparedBinding> rebinding(2);
        for (int i=0;i<2;++i) {
            auto& binding=rebinding[i]; binding.component_id=i; binding.renderer=renderers[i];
            binding.original_mesh=renderers[i]->mesh; binding.original_bones=renderers[i]->bones;
            binding.original_materials=renderers[i]->materials;
            Check(UseSavedOriginal(asset,binding),"saved geometry donor unavailable");
        }
        auto reordered=rebinding[0]; reordered.component_id=1;
        reordered.donor_mesh=nullptr; reordered.donor_materials=nullptr; reordered.donor_bones=nullptr;
        reordered.saved_original.reset();
        Check(UseSavedOriginal(asset,reordered) && reordered.saved_original &&
            DonorMesh(reordered)==mesh_before && SameMaterialSet(DonorMaterials(reordered),original_materials[0]),
            "target component ID reorder lost the original renderer donor");
        void* poses=nullptr;
        Check(PreparePalette(payload.components[0],rebinding[0],rebinding,poses) &&
            ObjectName(ArrayValue(rebinding[0].custom_bones,0))=="bone0" &&
            ObjectName(ArrayValue(rebinding[0].custom_bones,1))=="bone1",
            "new palette borrowed previous custom mesh/bones instead of pristine donors");
        Check(rebinding[0].original_mesh==previous_mesh && DonorMesh(rebinding[0])==mesh_before,
            "rollback and pristine geometry donors were conflated");
        renderers[0]->mesh=mesh_before; renderers[0]->bones=bones_before;
    }
    publish("failed",3,true); Check(renderers[0]->materials==b_materials && IsCompletedResource(owner->adapter,asset,"B"),
        "failed B replacement lost previous package");
    publish("A",1,false);
    { ConstructionScope scope; Check(RestoreDisabledResource(asset,"world",scope),"disabling cached package failed"); }
    Check(SameMaterialSet(renderers[0]->materials,original_materials[0]) && SameMaterialSet(renderers[1]->materials,original_materials[1]),
        "disable did not restore pristine materials");
    {
        ConstructionScope observation;
        for (auto& record:g_completed) if (record.selection_key.empty()) {
            for (const auto& binding:record.bindings) Check(!binding.generated_mesh && !binding.generated_materials,"disabled binding still counted as generated");
            record.root.Reset();
        }
        PruneCompletedResources();
        Check(std::none_of(g_completed.begin(),g_completed.end(),[](const auto& record){return record.selection_key.empty();}),
            "disabled Original/shadow lineage held itself alive through original materials");
    }
    publish("options-changed",2,false);
    g_completed.clear(); g_registry={}; g_hot_switch_runtime=false; g_weak_new=nullptr; g_weak_target=nullptr; fake_transform_type=nullptr;
    Check(roots==0 && tracked_handles.empty(),"hot switch original/weak handles leaked"); g_host=nullptr;
    std::cout<<"PASS experimental hot switch: cached A-B-A, option identity, disable, rollback, original donor and ownership\n";
}
// Exercise the production completion hook, including a nested owner reload.
// The fake bundle has no game bytes. Its sole purpose is to enforce delivery
// order, ownership and separation from the legacy asynchronous pipeline.
#include "custom_model_battle_tests.inc"

void PreparedPrefabTests(const std::filesystem::path& output,BE_HostApiV1& shared) {
    struct Mock {
        std::map<const void*,std::string> tags;
        Fake* candidate{};
        Fake* native{};
        Fake* by_id{};
        std::string expected_path="Assets/Characters/world.prefab";
        int loads=0,disposes=0,donor_indices=0;
        void* submitted{};
        int opens=0,closes=0,completions=0,renames=0;
        bool discarded=false,same_native_root=false;
        Fake* visualOwner=nullptr;
        Fake* visualRoot=nullptr;
        Fake* visualBundle=nullptr;
        int refreshStep=0,weaponRetries=0;
        bool missingWeapon=false,throwOnWeaponReload=false;
        Fake* destroyedWeapon=nullptr;
        int visualCalls=0,visualLoads=0,poolDiscards=0;
        bool visualOverride=false,refuseVisual=false;
    } fixture;
    auto host=shared;
    host.context=&fixture;
    host.object_new=NewFake;
    host.string_new=[](void*,const char* text)->void*{return Make(text);};
    host.field_get_value_object=[](void*,const void* field,void* object)->void* {
        if (field && field==g_game_instance_model_manager_field.field_info) return object;
        if (field && field==WeaponRecovery::owner_field.field_info) return static_cast<Fake*>(object)->parent;
        if (field && field==WeaponRecovery::static_field.field_info) return Scalar(0);
        Check(field==g_bundle_asset_field.field_info,"unexpected prefab source field");
        return static_cast<Fake*>(object)->mesh;
    };
    host.resolve_class=[](void*,const char*,const char*,const char* name,BE_ResolvedClassV1* out){
        if (std::string_view(name)!="GameObject") return BE_Result_NotReady;
        *out=g_game_object_class;return BE_Result_Ok;
    };
    host.resolve_field=[](void* context,const BE_FieldDescriptorV1* desc,BE_ResolvedFieldV1* out) {
        if (std::string_view(desc->class_name)=="WeaponComponent.WeaponBundle") {
            auto& m=*static_cast<Mock*>(context);
            const std::string_view field=desc->field_name;
            if (field=="m_comp") out->field_info=m.visualOwner;
            else if (field=="isStaticWeapon") out->field_info=m.visualBundle;
            else return BE_Result_NotFound;
            return BE_Result_Ok;
        }
        if (std::string_view(desc->class_name)!="EntityRenderHelper") return BE_Result_NotFound;
        out->field_info=context;
        return BE_Result_Ok;
    };
    host.resolve_method=[](void* data,const BE_MethodDescriptorV1* method,BE_ResolvedMethodV1* out) {
        auto& tags=static_cast<Mock*>(data)->tags;
        const std::string name(method->method_name);
        if (name!="LoadFromFile" && name!="LoadAsset" && name!="Unload" &&
            name!="GetInstanceID" && name!="get_name" && name!="set_name") return BE_Result_NotReady;
        tags.emplace(method,name);out->method_info=method;return BE_Result_Ok;
    };
    host.runtime_invoke=[](void* data,const void* method,void* object,void** args,void** error)->void* {
        auto& m=*static_cast<Mock*>(data);
        auto at=m.tags.find(method);
        if (m.visualOwner) {
            if (method==Contract("model.visual_override")) return Scalar(m.visualOverride);
            if (method==Contract("entity.is_valid")) return Scalar(1);
            if (method==Contract("entity.uid")) return Scalar(77);
            if (method==Contract("entity.get_model_com")) return m.visualOwner;
            if (method==Contract("model.get_model_go")) return m.visualRoot;
            if (method==Contract("entity.weapon_component") || method==Contract("weapon.root_component")) return m.visualOwner;
            if (method==Contract("weapon.valid")) return Scalar(1);
            if (method==Contract("weapon.inner_state")) return Scalar(7); // hidden until the next attack
            if (method==Contract("weapon.invalidate_mounts")) {Check(m.refreshStep++==0,"late invalidation");return nullptr;}
            if (method==Contract("weapon.update_mounts")) {Check(m.refreshStep++==1,"mounts before invalidation");return nullptr;}
            if (method==Contract("weapon.part")) return m.visualBundle;
            if (method==Contract("weapon.reload")) {
                Check(m.refreshStep++==2 && !*static_cast<uint8_t*>(args[0]) && (m.missingWeapon || m.throwOnWeaponReload),
                    "weapon recovery must use refreshed mounts and preserve static props");
                ++m.weaponRetries;
                if (m.throwOnWeaponReload) {*error=Make("disposed weapon");return nullptr;}
                m.missingWeapon=false;return Scalar(1);
            }
            if (method==Contract("weapon.view")) return m.missingWeapon?m.destroyedWeapon:m.visualRoot;
            if (method==Contract("weapon.restore_visuals")) {
                Check(!WeaponRecovery::capturing && object==m.visualBundle && m.refreshStep++==2,"wrong visual replay");
                return nullptr;
            }
            if (method==Contract("weapon.reapply_alpha")) {Check(m.refreshStep++==3,"early dither");return nullptr;}
            if (method==Contract("game_instance.get_instance")) return m.visualOwner;
            if (method==Contract("path_hash.from_string")) {
                Check(static_cast<Fake*>(args[0])->name==m.expected_path,"wrong path discarded");
                return Scalar(735);
            }
            if (method==Contract("path_hash.value")) return Scalar(735);
            if (method==Contract("model_manager.discard_pool")) {
                Check(!g_owner_prefab_request && m.visualLoads==1 && *static_cast<uint64_t*>(args[0])==735,
                    "discard must be scoped to the correct visual load, outside clone capture");
                ++m.poolDiscards;
                return nullptr;
            }
            if (method==Contract("model.replace_visual")) {
                Check(object==m.visualOwner && static_cast<Fake*>(args[0])->name==m.expected_path &&
                      !*static_cast<uint8_t*>(args[1]),"wrong native visual path or memory shell");
                Check(g_in_delivery && g_owner_prefab_request &&
                      g_owner_prefab_request->resource=="chr_test_postmodel","missing owner request in native visual reload");
                ++m.visualCalls;
                Check(!m.poolDiscards,"discard ran before native removal");
                if (!m.refuseVisual) {
                    VisualLoadHook(m.visualRoot,false,&m); // unrelated nested owner
                    VisualLoadHook(object,true,&m);
                    VisualLoadHook(object,true,&m); // no second discard on native retry
                    WeaponRecovery::ObserveRestore(m.visualBundle,nullptr);
                    WeaponRecovery::ObserveRestore(m.visualBundle,nullptr);
                    WeaponRecovery::ObserveRestore(Make("unrelated slot"),nullptr);
                }
                return Scalar(!m.refuseVisual);
            }
            Check(method!=Contract("entity.get_animator_com"),"native visual reload rebound animation twice");
        }
        if (method==Contract("prefab_proxy.disposed")) return Scalar(0);
        if (method==Contract("prefab_proxy.uid")) return Scalar(81);
        if (method==Contract("asset_proxy.path_hash")) return Scalar(735);
        if (method==Contract("prefab_proxy.asset_handles")) return static_cast<Fake*>(object)->parent;
        if (method==Contract("prefab_proxy.instance")) return static_cast<Fake*>(object)->game_object;
        if (method==Contract("owner.find_object")) {
            if (m.by_id) Check(*static_cast<int32_t*>(args[0])==ModelInstanceId(m.by_id),"wrong original instance ID");
            return m.by_id;
        }
        if (method==Contract("owner.resource_ready")) return Scalar(1);
        if (method==Contract("owner.resource_busy")) return Scalar(0);
        if (method==Contract("model.active_visual_path")) return Make("Assets/Characters/world.prefab");
        if (method==Contract("path_hash.create")) {
            Check(static_cast<Fake*>(args[0])->name==m.expected_path,"wrong native character path");
            return Scalar(735);
        }
        if (method==Contract("owner.load_asset")) {
            Check(g_in_delivery && !g_owner_prefab_request,"nested source load could replace a different owner");
            Check(*static_cast<uint64_t*>(args[0])==735 && args[1]==g_game_object_class.type_object &&
                *static_cast<uint8_t*>(args[2])==0,"native owner lookup did not use the game's prefab load contract");
            ++m.loads;return Scalar(881);
        }
        if (method==Contract("owner.asset_get") || method==Contract("owner.asset_dispose")) {
            Check(object && *static_cast<uint64_t*>(object)==881,"asset handle was not unboxed");
            if (method==Contract("owner.asset_get")) return m.native;
            ++m.disposes;return nullptr;
        }
        if (method==Contract("game_object.get_transform") && object==m.native) ++m.donor_indices;
        if (method==Contract("prefab.layer")) {
            static_cast<Fake*>(object)->props["layer"]=*static_cast<int32_t*>(args[0]);return nullptr;
        }
        if (method==Contract("clone.with_parent")) {
            auto* src=static_cast<Fake*>(args[0]);
            auto* copy=GameObject(src->name+"(Clone)");copy->parent=args[1];
            auto* skin=Make("copy");*skin=*static_cast<Fake*>(src->filter);
            auto* bones=Array({});bones->array=static_cast<Fake*>(skin->bones)->array;
            skin->bones=bones;copy->filter=skin;copy->array={skin};
            return copy;
        }
        if (method==Contract("object.set_name")) {static_cast<Fake*>(object)->name=static_cast<Fake*>(args[0])->name;return nullptr;}
        if (method==Contract("transform.set_parent")) {static_cast<Fake*>(object)->parent=args[0];return nullptr;}
        if (method==Contract("prefab.root_bone")) {static_cast<Fake*>(object)->root_bone=args[0];return nullptr;}
        if (method==Contract("prefab.get_probe_anchor")) return static_cast<Fake*>(object)->cache_source;
        if (method==Contract("prefab.probe_anchor")) {static_cast<Fake*>(object)->cache_source=args[0];return nullptr;}
        if (method==Contract("prefab.material_has") || method==Contract("prefab.material_float")) return Scalar(1);
        if (method==Contract("prefab.read_float")) {
            uint32_t bits=0;std::memcpy(&bits,&static_cast<Fake*>(object)->intensity,sizeof(bits));return Scalar(bits);
        }
        if (method==Contract("material.set_float")) {
            static_cast<Fake*>(object)->intensity=*static_cast<float*>(args[1]);return nullptr;
        }
        if (method==Contract("prefab.read_texture")) return static_cast<Fake*>(object)->textures.at(7);
        if (method==Contract("prefab.write_texture")) {static_cast<Fake*>(object)->textures[8]=args[1];return nullptr;}
        if (at==m.tags.end()) return InvokeFake(data,method,object,args,error);
        if (at->second=="LoadFromFile") {++m.opens;return Make("library");}
        if (at->second=="LoadAsset") return m.candidate;
        if (at->second=="GetInstanceID") return Scalar(m.same_native_root || object==m.candidate?1:2);
        if (at->second=="get_name") return object;
        if (at->second=="set_name") {
            ++m.renames;
            static_cast<Fake*>(object)->name=static_cast<Fake*>(args[0])->name;
            return nullptr;
        }
        ++m.closes;m.discarded=*static_cast<bool*>(args[0]);return nullptr;
    };
    const auto cache=output/"local";
    const std::string generation="gen-00000000000000000000000000000001";
    const auto dir=cache/generation;
    std::filesystem::create_directories(dir);
    std::ofstream(cache/"current.json")<<nlohmann::json{{"generation",generation}};
    std::ofstream(dir/"index.json")<<R"({"schema":1,"platform":"windows-x64","package_id":"test","entries":[{"resource":"world","asset_path":"assets/world.prefab","bundle":"test.ab"}]})";
    const auto write_helper=[&](bool current) {
        // Minimal v22 TypeTree. The two assets have the same identity. Only
        // the added array distinguishes the unsafe template from the new one.
        std::string strings,nodes;
        for (const char* field:{"vfxAssets","persistentAddictiveMaterials","childrenRenderHelperList","customRenderers"}) {
            if (!current && std::string_view(field)=="persistentAddictiveMaterials") continue;
            std::string node(32,'\0');node[2]=1;node[8]=static_cast<char>(strings.size());
            nodes+=node;strings+=field;strings+='\0';
        }
        std::string meta("2021.3.34f5");meta.resize(meta.size()+10,'\0');
        meta[meta.size()-5]=1;meta[meta.size()-4]=1;
        std::string type(47,'\0');type[0]=114;
        type[39]=static_cast<char>(nodes.size()/32);type[43]=static_cast<char>(strings.size());
        meta+=type+nodes+strings+std::string(4,'\0');
        std::string header(48,'\0');header[11]=22;
        for (int end:{23,31,39}) {
            const auto n=meta.size()+(end==23?0:header.size());
            header[end-1]=static_cast<char>(n>>8);header[end]=static_cast<char>(n&255);
        }
        std::ofstream(dir/"test.ab",std::ios::binary)<<header<<meta;
    };
    write_helper(false);
    CharacterAdapter adapter{"hero","world","ui","",false,{}};
    adapter.bem2=true;
    EnabledMod configured;configured.package_id="test";configured.adapter=&adapter;configured.attachment=true;
    configured.package=dir/"test.ab";configured.prefab_cache=cache/"current.json";configured.selection_key="one";
    g_hot_switch_runtime=true;
    g_registry={};g_registry.enabled.push_back(configured);
    g_host=&host;Prefab::Initialize(g_host,{});
    g_original_finish=[](void* data,void* asset,void*) {
        auto& m=*static_cast<Mock*>(data);m.submitted=asset;++m.completions;
        if (asset==m.candidate) Check(m.opens>m.closes && StrongHandlesTo(asset)>0,"private root released before proxy completion");
    };
    g_pump_thread=GetCurrentThreadId();RefreshModelDeliveryInterest();RefreshPrefabRoutes();
    auto* original=GameObject("world");
    fixture.candidate=GameObject("author_bell");
    {
        Prefab::Transfer stale;
        Check(!stale.Prepare(original,configured,"world",true) && stale.LayoutMismatch() && !fixture.opens,
              "incompatible EntityRenderHelper reached the Unity loader");
    }
    write_helper(true);
    ResourceFinish(&fixture,original,nullptr);
    Check(fixture.renames==1 && fixture.candidate->name=="world" && original->name=="world",
          "private template did not inherit the requested resource name");
    Check(fixture.opens==1 && fixture.closes==1 && fixture.completions==1 && !fixture.discarded &&
        fixture.submitted==fixture.candidate && g_completed.size()==1 && g_completed[0].private_prefab &&
        !StrongHandlesTo(fixture.candidate) && g_model_deliveries.empty(),"private template duplicated or lost");
    {
        ConstructionScope work;
        auto lineage=CaptureModelCloneLineage(fixture.candidate);
        auto* clone=GameObject(fixture.candidate->name+"(Clone)");std::string why;
        Check(lineage && lineage->private_prefab && AdoptObservedModelClone(clone,configured,*lineage,why) &&
              g_completed.back().private_prefab,"serialized clone lost its private template");
    }
    // A synchronous LoadMainModelSync runs inside the update pump lock.
    {
        std::lock_guard lock(g_state_mutex);
        g_in_delivery=true;OwnerPrefabRequest request("world",nullptr);
        fixture.candidate=GameObject("world");ResourceFinish(&fixture,original,nullptr);
        g_in_delivery=false;
    }
    Check(fixture.completions==2 && fixture.opens==2 && fixture.closes==2 &&
          fixture.renames==1 && fixture.submitted==fixture.candidate,"owner reload missed original completion");
    fixture.candidate=nullptr;
    ResourceFinish(&fixture,original,nullptr);
    Check(fixture.completions==3 && fixture.submitted==original && fixture.discarded &&
          fixture.opens==3 && fixture.closes==3,"failed prefab did not return the original exactly once");
    fixture.candidate=GameObject("another_wrapper");fixture.same_native_root=true;
    ResourceFinish(&fixture,original,nullptr);
    Check(fixture.completions==4 && fixture.submitted==original && !fixture.discarded &&
          fixture.renames==1 && fixture.candidate->name=="another_wrapper" && fixture.opens==4 && fixture.closes==4,
          "shared native root was renamed, submitted or destroyed");
    // Simulate a proxy hit: no new ResourceFinish, just Instantiate(cached).
    {
        ConstructionScope scope;
        auto* cached=g_completed.back().root.Get();
        auto* component=Make("component");
        auto* unrelated=GameObject("other");
        Check(cached && cached!=original,"missing cached private source");
        g_in_delivery=true;
        auto previous=g_original_clone_single;
        g_original_clone_single=[](void* data,void*)->void* {return data;};
        g_registry.enabled.clear();
        {
            ConstructionScope owner_scope;
            OwnerReloadTask task;
            task.resource="chr_test_postmodel";task.entity_uid=77;
            auto* old=GameObject(task.resource+"(Clone)");
            task.old_root_id=ModelInstanceId(old);
            fixture.visualOwner=component;
            fixture.visualRoot=GameObject(task.resource+"(Clone)");
            fixture.visualBundle=Make("weapon slot");fixture.visualBundle->parent=component;
            Check(!Contract("model.remove_main_part") && !Contract("model.load_main_model_sync") &&
                  !Contract("animator.change_animation_config"),"retired owner APIs still registered");
            const auto priorManager=g_game_instance_model_manager_field;
            const auto priorMono=g_object_mono_class;
            const auto priorEntity=g_object_mono_entity_field;
            g_object_mono_class.type_object=component;
            g_object_mono_entity_field.field_info=component;
            g_game_instance_model_manager_field.field_info=&fixture;
            VisualLoadFn nativeLoad=[](void* self,bool preserve,void* method) {
                auto& m=*static_cast<Mock*>(method);
                const bool target=self==m.visualOwner;
                Check(preserve==target && m.poolDiscards==int(target) && g_owner_prefab_request &&
                      g_owner_prefab_request->visual_pool_cleared==target,"wrong owner, timing or original arguments");
                ++m.visualLoads;
            };
            WeaponRecovery::RestoreFn nativeRestore=[](void*,void*){};
            auto* load=Contract("model.load_visual_sync");
            auto* restore=Contract("weapon.restore_visuals");
            load->pointer=reinterpret_cast<void*>(nativeLoad);
            restore->pointer=reinterpret_cast<void*>(nativeRestore);
            host.create_hook=[](void*,const char*,void* target,void* detour,void** original) {
                Check((target==Contract("model.load_visual_sync")->pointer && detour==reinterpret_cast<void*>(&VisualLoadHook)) ||
                      (target==Contract("weapon.restore_visuals")->pointer && detour==reinterpret_cast<void*>(&WeaponRecovery::ObserveRestore)),
                      "unexpected visual hook");
                *original=target;return BE_Result_Ok;
            };
            g_hot_switch_runtime=false;InstallOwnerReloadProxyHooks();
            Check(!g_visual_load_installed && !WeaponRecovery::original_restore,"hot switch off installed owner hooks");
            g_hot_switch_runtime=true;InstallOwnerReloadProxyHooks();
            Check(g_visual_load_installed && WeaponRecovery::original_restore==nativeRestore &&
                  g_visual_load_original==nativeLoad,"hot switch did not activate native visual replacement");
            fixture.visualOverride=true;
            ReloadOwnerModel(task,component,component,old);
            Check(!fixture.visualCalls && WeaponRecovery::pending.empty(),"visual override must be preserved");
            fixture.visualOverride=false;fixture.refuseVisual=true;
            ReloadOwnerModel(task,component,component,old);
            Check(fixture.visualCalls==1 && !g_owner_prefab_request && WeaponRecovery::pending.empty(),
                "native refusal was retried or marked committed");
            fixture.refuseVisual=false;
            ReloadOwnerModel(task,component,component,old);
            Check(fixture.visualCalls==2 && !g_owner_prefab_request && fixture.visualLoads==3 &&
                  fixture.poolDiscards==1,"visual rebind did not complete exactly once");
            auto& pending=WeaponRecovery::pending;
            Check(pending.size()==1 && pending[0].bundles.size()==2 &&
                  !fixture.refreshStep && !WeaponRecovery::capturing,"weapon pass not deferred or duplicate capture");
            auto* current=fixture.visualRoot;
            fixture.visualRoot=old;
            WeaponRecovery::Refresh(pending[0]);
            Check(!fixture.refreshStep,"stale owner refreshed");
            fixture.visualRoot=current;
            WeaponRecovery::Refresh(pending[0]);
            Check(fixture.refreshStep==4 && !fixture.weaponRetries,"intact weapon was unnecessarily reloaded");
            fixture.refreshStep=0;fixture.missingWeapon=true;
            WeaponRecovery::Refresh(pending[0]);
            Check(!fixture.refreshStep && !fixture.weaponRetries,"empty hidden slot triggered a weapon reload");

            // All four dynamic weapons in the field report were hidden while
            // the previous hierarchy destroyed their newly created models.
            fixture.destroyedWeapon=GameObject("wpn_funnel_test(Clone)");
            fixture.destroyedWeapon->alive=false;
            fixture.refreshStep=0;fixture.missingWeapon=true;
            const auto due=pending.front().due;
            WeaponRecovery::Pump(due-1);
            Check(!fixture.refreshStep && pending.size()==1,"weapon pass ran too early");
            WeaponRecovery::Pump(due);
            WeaponRecovery::Pump(due+500);
            Check(fixture.refreshStep==4 && pending.empty() && fixture.weaponRetries==1,
                "destroyed weapon must be reloaded once, without repeat polling");

            // Hosts without the optional slot observer still detect missing
            // inactive renderers. A newer owner generation replaces stale work.
            fixture.refreshStep=0;fixture.missingWeapon=true;
            for (const auto id:{task.old_root_id,ModelInstanceId(current)}) {
                WeaponRecovery::Pass pass;
                Check(WeaponRecovery::Begin(pass,component,current),"weapon renderer snapshot missing");
                pass.renderers.insert("S_wpn_funnel_test_01_lod0");
                WeaponRecovery::Schedule(std::move(pass),77,id,task.resource);
            }
            Check(pending.size()==1 && pending[0].root_id==ModelInstanceId(current),"stale weapon pass not coalesced");
            WeaponRecovery::Pump(pending.front().due);
            Check(pending.empty() && fixture.weaponRetries==2 && fixture.refreshStep==4,
                  "missing renderer did not trigger a single equipped-weapon load");
            WeaponRecovery::Pass interrupted;
            Check(WeaponRecovery::Begin(interrupted,component,current),"weapon failure capture missing");
            interrupted.renderers.insert("S_wpn_funnel_test_01_lod0");
            Check(interrupted.bundles.emplace_back().Set(fixture.visualBundle),"live slot capture failed");
            WeaponRecovery::Schedule(std::move(interrupted),77,ModelInstanceId(current),task.resource);
            fixture.throwOnWeaponReload=true;fixture.refreshStep=0;
            WeaponRecovery::Pump(pending.front().due);
            Check(pending.empty() && fixture.weaponRetries==3 && fixture.refreshStep==3,
                  "weapon exception replayed obsolete slots or scheduled retries");
            WeaponRecovery::owner_field={};WeaponRecovery::static_field={};WeaponRecovery::original_restore=nullptr;
            g_visual_load_installed=false;
            g_visual_load_original=nullptr;
            load->pointer=nullptr;restore->pointer=nullptr;host.create_hook=nullptr;
            g_object_mono_class=priorMono;g_object_mono_entity_field=priorEntity;
            g_game_instance_model_manager_field=priorManager;
            fixture.visualOwner=nullptr;
        }
        // Beyond's direct path consumes the bundle slot without calling a
        // single Unity clone hook. Each preload must see its selected asset.
        auto* bundle=Make("bundle");bundle->mesh=cached;
        auto* proxy=Make("prefab");proxy->parent=bundle;
        const auto priorClass=g_bundle_asset_proxy_class;
        const auto priorField=g_bundle_asset_field;
        const auto priorSet=g_set_bundle_asset;
        const auto priorPreload=g_prefab_proxy_preload_original;
        g_bundle_asset_proxy_class.class_info=bundle;
        g_bundle_asset_field.field_info=&fixture;
        g_set_bundle_asset=[](void* instance,const void*,void* value){static_cast<Fake*>(instance)->mesh=value;};
        g_prefab_proxy_preload_original=[](void* instance,bool,void*) {
            auto* p=static_cast<Fake*>(instance);
            auto* bundle=static_cast<Fake*>(p->parent);
            p->mesh=bundle->mesh;
            p->game_object=GameObject("world(Clone)");
            if (p->filter) bundle->mesh=p->filter; // nested recycle
        };
        {
            OwnerPrefabRequest request("world",component);
            PrefabProxyPreloadHook(proxy,false,nullptr);
            Check(proxy->mesh==original && bundle->mesh==cached && request.proxy_calls==1 &&
                  request.instance_id==ModelInstanceId(proxy->game_object),
                "direct Beyond preload kept the skin after disable or leaked a shared slot write");
        }
        {
            OwnerPrefabRequest request("world",component);
            Check(ModelCloneSingle(unrelated,nullptr)==unrelated &&
                  ModelCloneSingle(cached,nullptr)==original && !fixture.loads,
                  "disable cloned the cached skin instead of the live original");
        }
        Check(ModelCloneSingle(cached,nullptr)==cached,"owner request escaped its synchronous scope");
        const auto old_target=g_weak_target;
        static Fake* collected=nullptr;collected=original;
        g_weak_target=[](uint32_t h)->void* {
            auto found=tracked_handles.find(h);
            return found==tracked_handles.end() || found->second==collected?nullptr:found->second;
        };
        fixture.by_id=original;
        {
            OwnerPrefabRequest request("world",component);
            Check(ModelCloneSingle(cached,nullptr)==original && !fixture.loads,
                  "collected wrapper lost the still-live native prefab");
        }
        fixture.by_id=nullptr;g_weak_target=old_target;collected=nullptr;
        original->alive=false;fixture.native=GameObject("world");
        {
            OwnerPrefabRequest request("world",component);
            Check(ModelCloneSingle(cached,nullptr)==fixture.native && fixture.loads==1 && !fixture.disposes,
                  "expired native reference did not reload through the game");
        }
        Check(fixture.disposes==1,"temporary native load handle was not released");
        fixture.native=static_cast<Fake*>(cached);
        {
            OwnerPrefabRequest request("world",component);
            Check(!request.native,"a cached private prefab was misidentified as the original");
        }
        Check(fixture.disposes==2,"rejected native handle was not released");
        original->alive=true;
        g_registry.enabled.push_back(configured);RefreshPrefabRoutes();
        bundle->mesh=original;
        {
            OwnerPrefabRequest request("world",component);
            PrefabProxyPreloadHook(proxy,false,nullptr);
            Check(proxy->mesh==cached && bundle->mesh==original &&
                  request.instance_id==ModelInstanceId(proxy->game_object),
                "direct Beyond preload did not clone the prepared source");
            proxy->filter=unrelated;
            PrefabProxyPreloadHook(proxy,false,nullptr);
            Check(bundle->mesh==unrelated,"a recycled bundle slot was overwritten");
        }
        {
            OwnerPrefabRequest request("world",component);
            Check(ModelCloneSingle(original,nullptr)==cached,"reenabling failed to select the prepared prefab");
        }
        // Start the game on the original: no private delivery and no new
        // _FinishWithAsset when a prepared model is selected in the overlay.
        g_completed.clear();proxy->filter=nullptr;bundle->mesh=original;
        fixture.native=original;fixture.same_native_root=false;
        fixture.candidate=GameObject("winter");
        const auto before=fixture.opens;
        {
            OwnerPrefabRequest request("world",component);
            PrefabProxyPreloadHook(proxy,false,nullptr);
            Check(proxy->mesh==fixture.candidate && request.instance_id==ModelInstanceId(proxy->game_object) &&
                bundle->mesh==original && fixture.opens==before+1 && fixture.completions==4,
                "first world activation required a second completion or renderer rebuild");
        }
        Check(fixture.opens==fixture.closes && fixture.loads==fixture.disposes,
            "hot activation left a bundle or a native load handle open");
        g_in_delivery=false;
        Check(CloneInput(original)==fixture.candidate,"a cached follow-up clone lost the active prefab");
        // A cold-loaded private asset can also still occupy the shared slot.
        bundle->mesh=fixture.candidate;
        RememberNativeTemplate(fixture.candidate,original,bundle);
        g_registry.enabled.clear();
        RefreshPrivateTemplates();
        Check(bundle->mesh==original && CloneInput(original)==original && g_template_inputs.empty(),
              "disable did not restore both the shared slot and later native instances");
        // On the hot path even a cold archive load leaves m_asset native.
        // This is also a check that compatibility mode does not disable 2.0.
        g_registry.enabled.push_back(configured);g_registry.compatibility_mode=true;
        g_model_clone_coverage=true;
        RefreshPrefabRoutes();RefreshModelDeliveryInterest();fixture.candidate=GameObject("winter2");
        auto finish=g_original_finish;
        g_original_finish=[](void* proxy,void* asset,void*){static_cast<Fake*>(proxy)->mesh=asset;};
        ResourceFinish(bundle,original,nullptr);
        PrefabProxyPreloadHook(proxy,false,nullptr);
        Check(bundle->mesh==original && proxy->mesh==fixture.candidate && CloneInput(original)==fixture.candidate &&
            !g_model_deliveries.empty() && g_model_deliveries.back().clone_lineage &&
            g_model_deliveries.back().clone_lineage->private_prefab,
            "cold archive displaced the original or the direct proxy clone lost its lineage");
        g_registry.enabled.clear();RefreshPrivateTemplates();DisableModelCloneHooks();
        Check(CloneInput(original)==original && g_template_inputs.empty(),"cold archive routing survived disable");
        g_original_finish=finish;
        adapter.bem2=false;configured.migrate_legacy=true;
        Check(Prefab::HasRoute(configured,"world"),"an existing 1.x cache did not use the 2.0 reader");
        configured.migrate_legacy=false;
        Check(!Prefab::HasRoute(configured,"world"),"compatibility mode read a dormant 1.x cache");
        Check(g_prefab_proxy_watch.size()==1 && g_prefab_proxy_watch.at(81).path_hash==735,
              "hot reload lost the proxy watch or duplicated a reused instance");
        ResetModelOwnerReload();
        g_prefab_proxy_preload_original=priorPreload;g_set_bundle_asset=priorSet;
        g_bundle_asset_field=priorField;g_bundle_asset_proxy_class=priorClass;
        g_original_clone_single=previous;
        g_in_delivery=false;
    }
    g_hot_switch_runtime=false;
    g_completed.clear();g_model_deliveries.clear();
    {
        ConstructionScope scope;
        auto* receiver=GameObject("chr_0013_aglina_uimodel");
        auto* copy=GameObject(receiver->name);
        auto* clone=GameObject(copy->name+"(Clone)");
        auto* donor=GameObject("chr_0004_pelica_uimodel");
        const auto before=fixture.loads;
        fixture.expected_path="assets/beyond/dynamicassets/gameplay/prefabs/uimodels/chr_0004_pelica_uimodel.prefab";
        {
            OwnerPrefabRequest request(receiver->name,nullptr);
            PrefabSources::Scope sources(receiver,receiver->name);
            fixture.native=donor;
            Check(PrefabSources::Get("chr_0013_aglina","auto")==receiver &&
                !PrefabSources::Get("../chr_0004_pelica","ui") &&
                PrefabSources::Get("chr_0004_pelica","auto")==donor &&
                PrefabSources::Get("chr_0004_pelica",donor->name)==donor && fixture.loads==before+1 &&
                !g_in_delivery && g_owner_prefab_request==&request,"donor path, isolation or per-build reuse failed");
            // Simulate the one-bone head FX observed on the two UI roots.
            // Actual Unity copies keep references outside the cloned child.
            auto* head=GameObject("Head");head->parent=copy;
            auto* anchor=GameObject("Anchor");anchor->parent=copy;
            GameObject()->parent=copy; // anonymous sibling must not defeat lookup
            auto* other=GameObject("Hair");other->parent=donor;
            auto* foreign=GameObject("Anchor");foreign->parent=donor;
            auto* fx=GameObject("FX");fx->parent=donor;
            auto* originalSkin=Make("original");fx->filter=originalSkin;originalSkin->enabled=false;
            originalSkin->root_bone=other;originalSkin->bones=Array({other});originalSkin->cache_source=foreign;
            auto* mat=Make("Effect");mat->intensity=.1f;mat->textures[7]=Make("OriginalTexture");
            auto* untouched=Make("OtherSlot");originalSkin->materials=Array({mat,untouched});
            const auto materialType=g_material_class.class_info;g_material_class.class_info=mat;
            CharacterAdapter role{"chr_0013_aglina","world",receiver->name.c_str(),"",false,{}};role.bem2=true;
            EnabledMod edit;edit.adapter=&role;
            edit.prefab_plan_json=R"json({"resources":[
                {"id":"effect","source":"chr_0004_pelica","kind":"native-node","path":"FX"},
                {"id":"dye","source":"chr_0004_pelica","resource":"ui","kind":"native-material","path":"FX",
                 "slot":0,"properties":["_Intensity"],"textures":{"_Mask":"_BaseMap"}}],
                "entries":[{"id":"look","target":"ui","operations":[
                    {"op":"copy","source":"effect","name":"MissingRig"},
                    {"op":"copy","source":"effect","name":"Bell","id":"bell","bones":{"Hair":"Head"}},
                    {"op":"reparent","path":"bell","parent":"Head"},
                    {"op":"set_property","path":"bell","component":"GameObject","field":"m_Layer","value":7},
                    {"op":"set_property","component":"SkinnedMeshRenderer","path":"bell","field":"m_Enabled","value":true},
                    {"op":"set_material","path":"bell","profile":"dye","values":{"floats":{"_Intensity":2}}},
                    {"op":"set_transform","path":"bell","position":[0,0.25,0]}]}]})json";
            std::vector<std::string> warnings;
            auto plan=Prefab::Scene::Compile(edit,receiver->name,warnings);
            Check(plan && plan->requires_live_sources && warnings.empty(),"cross-character plan not staged");
            LocalScene::Result built;
            auto* parked=GameObject("inactive");
            const auto indices=fixture.donor_indices;
            LocalScene::Build(copy,parked,*plan,receiver->name,built);
            Check(fixture.donor_indices==indices+1,"a shared native node and material indexed the same original repeatedly");
            LivePrefab::Paths nodes;
            Check(std::count_if(objects.begin(),objects.end(),[&](const auto& obj){
                return obj->parent==parked && obj->name=="MissingRig" && obj->destroy_calls==1;
            })==1,"failed cross-character copy remained under the inactive holder");
            Check(built.applied==6 && built.skipped==1 && built.profiles==1 && built.aliases->at("bell")=="Head/Bell" &&
                ReadResourceTransforms(copy,nodes) && !nodes.contains("MissingRig") && nodes.contains("Head/Bell"),
                "missing donor bone affected other edits or broke alias propagation");
            auto* child=static_cast<Fake*>(nodes.at("Head/Bell"));auto* skin=static_cast<Fake*>(child->filter);
            auto* dye=static_cast<Fake*>(ArrayValue(skin->materials,0));
            Check(child->localPosition.y==.25f && child->props.at("layer")==7 && skin->enabled && skin->root_bone==head &&
                ArrayValue(skin->bones,0)==head && skin->cache_source==anchor && !originalSkin->enabled &&
                originalSkin->root_bone==other && ArrayValue(originalSkin->bones,0)==other &&
                dye!=mat && dye->intensity==2 && dye->textures[8]==mat->textures.at(7) &&
                ArrayValue(skin->materials,1)==untouched && mat->intensity==.1f && !mat->textures.contains(8),
                "foreign skeleton or material leaked into the receiver, donor or adjacent slot");
            g_material_class.class_info=materialType;
            fixture.expected_path="assets/beyond/dynamicassets/gameplay/actors/postmodels/characters/chr_0004_pelica_postmodel.prefab";
            fixture.native=GameObject("chr_0004_pelica_postmodel");
            Check(PrefabSources::Get("chr_0004_pelica","world")==fixture.native,"world profile unavailable");
            sources.Publish(copy);
        }
        Check(fixture.loads==before+2 && fixture.disposes==before+1,"value-only profile retained its proxy");
        Check(RegisterModelDelivery(clone,copy),"failed to queue a clone");
        copy->alive=false;RefreshPrivateTemplates();
        Check(fixture.disposes==before+1,"pending clone lost its donor on registry refresh");
        PrefabSources::ObserveClone(copy,clone);
        g_model_deliveries.clear();RefreshPrivateTemplates();
        Check(fixture.disposes==before+1,"pooled clone lost its borrowed assets");
        Check(RegisterModelDelivery(receiver),"failed to queue an unrelated resource");
        clone->alive=false;RefreshPrivateTemplates();g_model_deliveries.clear();
        Check(fixture.loads==fixture.disposes && !PrefabSources::HasRetained(),"last clone leaked its source handle");

        // A donor fetched before its own first appearance has a cache hit
        // instead of a second Finish. Its own package must still take effect.
        std::ofstream(dir/"index.json")<<R"({"schema":1,"platform":"windows-x64","package_id":"test","entries":[{"resource":"chr_0004_pelica_uimodel","asset_path":"assets/ui.prefab","bundle":"test.ab"}]})";
        adapter.bem2=true;adapter.ui_resource=donor->name.c_str();
        fixture.candidate=GameObject("other_outfit");
        g_registry.enabled.push_back(configured);RefreshPrefabRoutes();
        Check(CloneInput(donor)==fixture.candidate && donor->name=="chr_0004_pelica_uimodel",
              "a prior native profile read bypassed the donor's own package");
        {
            PrefabSources::Scope sources(receiver,receiver->name);
            fixture.expected_path="assets/beyond/dynamicassets/gameplay/prefabs/uimodels/chr_0004_pelica_uimodel.prefab";
            fixture.native=fixture.candidate;
            Check(PrefabSources::Get("chr_0004_pelica","ui")==donor,"cross-character read used another package's prefab");
        }
        RefreshPrivateTemplates(true);
        Check(!g_has_template_inputs && fixture.loads==fixture.disposes,"source lookup leaked after shutdown");
    }
    g_model_deliveries.clear();g_completed.clear();g_registry={};g_pump_thread=0;
    Prefab::Shutdown();g_host=&shared;g_original_finish=nullptr;RefreshPrefabRoutes();
    Check(roots==0 && tracked_handles.empty(),"private prefab leaked host handles");
    for (const auto* file:{"test.ab","index.json"}) std::filesystem::remove(dir/file);
    std::filesystem::remove(cache/"current.json");std::filesystem::remove(dir);std::filesystem::remove(cache);
    std::cout<<"PASS native prefab delivery, private clone, nested reload, failed candidate and root release\n";
}

void ProbeTests(const std::filesystem::path& output) {
    Check(!Contract("probe.texture_names") && !Contract("probe.texture_by_name"),"probe still requires stripped name APIs");
    Check(ProbeCanonicalPath("world(Clone)/child(Clone)")=="world/child(Clone)","clone root normalization changed children");
    NativeProbeState request;
    std::istringstream good("BE_NATIVE_PROBE_V1\ntest\nversion\n\nworld\tworld/mesh\tmesh\t6\tid:1\n");
    Check(ParseProbeRequest(good,request),"probe request rejected");
    NativeProbeState bad;
    std::istringstream traversal("BE_NATIVE_PROBE_V1\n../escape\nversion\n\nworld\tworld/mesh\tmesh\t6\tid:1\n");
    Check(!ParseProbeRequest(traversal,bad),"unsafe run ID accepted");
    bad={}; std::istringstream duplicate("BE_NATIVE_PROBE_V1\ntest\nversion\n\nworld\tworld/mesh\tmesh\t6\tid:1\nworld\tworld/mesh\tmesh\t6\tid:1\n");
    Check(!ParseProbeRequest(duplicate,bad),"duplicate probe identity accepted");
    Check(ProbeJson("a\n\"\\")=="\"a\\u000a\\\"\\\\\"","JSON escaping failed");
    std::filesystem::create_directories(output);
    g_probe={}; g_probe.run="fixture-"+std::to_string(GetTickCount64()); g_probe.manifest="version";
    g_probe.request=output/(g_probe.run+".request"); g_probe.output=output/(g_probe.run+".jsonl"); g_probe.active=true;
    std::ofstream(g_probe.request)<<"fixture";
    BE_HostApiV1 host{}; host.runtime_invoke=InvokeFake; host.object_unbox=UnboxFake;
    host.copy_managed_string=StringFake; host.gchandle_new=RootFake; host.gchandle_free=FreeFake;
    g_host=&host;
    for (auto& method:g_methods) { method.method_info=&method; method.resolved=true; }
    g_engine.resolved=true;
    g_engine.get_vertex_buffer_count=[](void*)->int32_t { return 3; };
    g_engine.get_vertex_buffer_stride=[](void*,int s)->int32_t { return s==0?16:12; };
    std::vector<Fake*> resources;
    for(const auto root:{"world","ui"}) {
        auto* asset=GameObject(std::string(root)+(std::string_view(root)=="ui"?"(Clone)":"")); auto* renderer=Make("mesh"); renderer->parent=asset; asset->array={renderer};
        auto* mesh=Make("mesh"); renderer->mesh=mesh;
        for(const auto a:std::array<VertexAttributeDescriptorRaw,6>{{{0,0,3,0},{1,3,4,0},{4,0,2,1},{6,3,4,1},{12,4,4,2},{13,6,4,2}}}) {
            auto* boxed=Make(); std::memcpy(&boxed->matrix,&a,sizeof(a)); mesh->array.push_back(boxed);
        }
        auto* bone=Make("bone"); bone->parent=asset; renderer->bones=Array({bone});
        auto* material=Make("material"); material->textures[7]=Make("texture"); renderer->materials=Array({material});
        g_probe.items.push_back({root,std::string(root)+"/mesh","mesh",std::string(root)+":1",6});
        resources.push_back(asset);
    }
    { ConstructionScope scope; CaptureNativeProbe(Make("unrelated")); }
    Check(!std::filesystem::exists(g_probe.output),"unrelated resource recorded");
    for(auto* asset:resources) {
        auto* renderer=static_cast<Fake*>(asset->array[0]); const auto mesh=renderer->mesh;
        { ConstructionScope scope; CaptureNativeProbe(asset); }
        Check(renderer->mesh==mesh && renderer->enabled,"probe changed resource");
        const auto size=std::filesystem::file_size(g_probe.output);
        { ConstructionScope scope; CaptureNativeProbe(asset); }
        Check(std::filesystem::file_size(g_probe.output)==size,"probe did not deduplicate");
    }
    Check(!g_probe.active && !std::filesystem::exists(g_probe.request),"probe did not disarm");
    Check(roots==0,"probe roots leaked");
    NativeProbeState sweep;
    std::istringstream sweep_request("BE_NATIVE_PROBE_SWEEP_V1\nsweep-test\nversion\n\nchr_0004_pelica_uimodel\nchr_0003_endminf_postmodel\n");
    Check(ParseProbeRequest(sweep_request,sweep) && sweep.sweep && sweep.resources.size()==2,"sweep request not parsed");
    NativeProbeState unsafe_sweep;
    std::istringstream unsafe_request("BE_NATIVE_PROBE_SWEEP_V1\nsweep-test\nversion\n\nchr_0004_pelica/../../uimodel\n");
    Check(!ParseProbeRequest(unsafe_request,unsafe_sweep),"unsafe sweep resource accepted");
    NativeProbeState persistent_request;
    std::istringstream persistent_text("BE_NATIVE_PROBE_SWEEP_PERSIST_V1\npersistent-test\nversion\n\nchr_0004_pelica_uimodel\n");
    Check(ParseProbeRequest(persistent_text,persistent_request) && persistent_request.sweep && persistent_request.persistent,"persistent request rejected");
    g_probe={};g_probe.sweep=true;g_probe.active=true;g_probe.run="sweep-"+std::to_string(GetTickCount64());g_probe.manifest="version";
    g_probe.output=output/(g_probe.run+".jsonl");g_probe.request=output/"native-probe.request";
    g_probe.resources={"chr_0004_pelica_uimodel","chr_0003_endminf_postmodel","chr_0009_unseen_uimodel"};
    for(size_t i=0;i<resources.size();++i) {
        auto* asset=resources[i]; asset->name=i?"chr_0003_endminf_postmodel":"chr_0004_pelica_uimodel";
        auto* renderer=static_cast<Fake*>(asset->array[0]); auto* mesh=static_cast<Fake*>(renderer->mesh);
        mesh->poses=Array({Make("bindpose")});
        { ConstructionScope scope;CaptureNativeProbe(asset); }
        Check(g_probe.done.contains(asset->name),"sweep did not discover renderer without offline target");
        const auto size=std::filesystem::file_size(g_probe.output);
        { ConstructionScope scope;CaptureNativeProbe(asset); }
        Check(std::filesystem::file_size(g_probe.output)==size,"sweep duplicate capture");
        Check(renderer->mesh==mesh && renderer->enabled,"sweep changed native renderer");
    }
    Check(g_probe.active,"sweep stopped before unobserved resources");
    std::ofstream(output/"native-probe.stop")<<g_probe.run;
    TickNativeProbe();Check(!g_probe.active && g_probe.sweep,"stop did not retain clean-session replacement pause");
    g_probe.persistent=true;g_probe.active=true;g_probe.done.clear();g_probe.attempts.clear();
    g_probe.run+="-persistent";g_probe.output=output/(g_probe.run+".jsonl");g_probe.resources={resources[0]->name};
    { ConstructionScope scope;CaptureNativeProbe(resources[0]); }
    Check(g_probe.done.size()==1 && g_probe.active,"persistent sweep disarmed after all resources in a process");
    Check(roots==0,"sweep roots leaked");
    // An explicit in-scene capture works without a package, without hot switch,
    // and without switching the runtime into offline sweep mode.
    g_registry_root=output/g_probe.run;
    g_probe={};ConfigureFakeObjectClasses();
    host.gchandle_new=TrackedRoot;host.gchandle_free=TrackedFree;
    g_weak_new=TrackedWeak;
    g_weak_target=[](uint32_t h)->void* {const auto it=tracked_handles.find(h);return it==tracked_handles.end()?nullptr:it->second;};
    g_enabled=true;
    const auto calls=fake_runtime_calls,writes=fake_binding_write_calls;
    TickSceneProbe();
    Check(!RequestSceneProbe() && fake_runtime_calls==calls,"disabled probe performed work");
    std::string error;
    Check(ParseModRegistry("[CustomModel]\nprobe_level=3\nprobe_hotkey=NONE\n",output,g_registry,error)
        && g_registry.probe_level==3 && !g_registry.hot_switch && g_registry.enabled.empty(),"probe-only config rejected");
    g_skinned_renderer_class.type_object=Make("SkinnedMeshRenderer");
    resources[0]->name+="(Clone)";
    resources[1]->active_hierarchy=false;
    LivePrefab::animator_class.type_object=Make("AnimatorType");
    resources[0]->filter=Make("Animator");
    auto* capturedAnimator=static_cast<Fake*>(resources[0]->filter);
    capturedAnimator->props["probe_layers"]=2;
    fake_scene_renderers=Array({resources[0]->array[0],resources[0]->array[0],resources[1]->array[0],Make("unrelated")});
    TickSceneProbe();
    Check(RequestSceneProbe() && !RequestSceneProbe(),"manual request was not coalesced");
    for (int frame=0;frame<32;++frame) {
        ConstructionScope tick;
        TickSceneProbe();
        if (!g_scene_capture) break;
    }
    StopSceneProbe();
    const auto files=std::filesystem::directory_iterator(SceneProbeDirectory());
    Check(files!=std::filesystem::directory_iterator() && files->path().extension()==".json",
        "manual capture failed or was left incomplete");
    const auto capture=files->path();
    auto report=nlohmann::json::parse(std::ifstream(capture));
    const auto& characters=report.at("characters");
    Check(characters.size()==2 && characters.at(0).at("clone")==true && characters.at(1).at("active_in_hierarchy")==false &&
        report.at("inactive_or_templates")==1 && !report.at("truncated").get<bool>(),"manual character classification changed");
    Check(characters.at(0).at("animation").at("state_id")==-71 &&
        characters.at(0).at("animation").at("normalized_time")==.5 &&
        characters.at(1).at("animation").is_null(),"live animation details not isolated to the active actor");
    const auto& animation=characters.at(0).at("animation");
    const auto& body=animation.at("layers").at(0);
    const auto& arms=animation.at("layers").at(1);
    Check(animation.at("controller").at("name")=="ActorController" && animation.at("has_bound_playables")==true &&
        animation.at("loop_known")==true && animation.at("layer_count")==2 && body.at("name")=="Body" &&
        body.at("current").at("state_id")==arms.at("current").at("state_id") &&
        body.at("current").at("full_path_hash")==-700 && arms.at("current").at("full_path_hash")==-701 &&
        body.at("current").at("length")==2.5 && body.at("current").at("clips").size()==2 &&
        body.at("current").at("clips").at(1).at("weight")==.25 &&
        body.at("next").at("state_id")==42 && body.at("next").at("clips").at(0).at("name")=="Run" &&
        arms.at("current").at("clips").empty() && arms.at("weight").is_null() && arms.at("next").is_null(),
        "probe lost layer/clip identity, transition or unavailable data");
    {
        // Replicate a stripped get_loop and a host resolving fields by name.
        ConstructionScope observation;
        auto previous=host;
        static int field,integer,lookups,reads;
        static bool wrongType;
        lookups=reads=0;wrongType=false;
        auto* getter=Contract("prefab.state_loop");
        const auto method=std::exchange(getter->method_info,nullptr);
        host.resolve_field=[](void*,const BE_FieldDescriptorV1* key,BE_ResolvedFieldV1* out) {
            if (std::string_view(key->class_name)!="AnimatorStateInfo" || std::string_view(key->field_name)!="m_Loop")
                return BE_Result_NotFound;
            ++lookups;out->field_info=&field;return BE_Result_Ok;
        };
        host.resolve_class=[](void*,const char*,const char*,const char* name,BE_ResolvedClassV1* out) {
            if (std::string_view(name)!="Int32") return BE_Result_NotFound;
            out->class_info=&integer;return BE_Result_Ok;
        };
        host.field_get_value_object=[](void*,const void* slot,void* instance)->void* {
            Check(slot==&field && static_cast<Fake*>(instance)->name=="state","loop field used an unboxed receiver");
            ++reads;auto* value=static_cast<Fake*>(Scalar(1));
            if (!wrongType) value->runtime_class=&integer;
            return value;
        };
        auto a=LivePrefab::ReadMotion(capturedAnimator),b=LivePrefab::ReadMotion(capturedAnimator);
        Check(a && b && a->loop && b->loop && lookups==1 && reads==2 &&
            LivePrefab::ReadMotion(capturedAnimator,0,false) && reads==2,"loop lookup was stale, repeated or unnecessary");
        wrongType=true;
        auto unknown=nlohmann::json::parse(SceneAnimation::Read(resources[0]));
        Check(unknown.at("loop").is_null() && !unknown.at("loop_known").get<bool>() &&
            unknown.at("state_id")==-71,"unknown loop type was guessed or invalidated unrelated state details");
        LivePrefab::animator_loop_field={};getter->method_info=method;host=previous;
    }
    const auto& counters=report.at("runtime");
    Check(counters.at("unity_current_texture_bytes")==5ull*1024*1024*1024 &&
        counters.at("unity_target_texture_bytes").is_null() && !counters.at("sweep_active").get<bool>() &&
        counters.at("render_sync_threshold_bytes")==kFastLoadingSyncBytes && counters.at("pending_uploads")==0,
        "probe truncated texture memory, guessed missing telemetry or lost upload state");
    const auto& detail=characters.at(0).at("renderers").at(0).at("detail");
    Check(detail.at("index_count")==6 && detail.at("bindposes").size()==1 &&
        detail.at("materials").at(0).at("textures").at(0).at("loaded_mip").is_null(),
        "scene probe metadata missing or an unknown mip was guessed");
    {
        ConstructionScope tick;
        Check(SceneRendererPath(resources[0]->array[0],ModelInstanceId(resources[1])).empty(),
            "a renderer that changed owner was included in a stale report");
        SceneCapture pending;
        pending.Observe(resources[0]);resources[0]->alive=false;
        Check(pending.Advance() && pending.disappeared==1 && pending.characters.empty(),
            "destroyed character leaked into a delayed scene capture");
    }
    Check(fake_binding_write_calls==writes && !g_probe.active && !g_probe.sweep && roots==0 && tracked_handles.empty(),
        "scene probe mutated bindings, started a sweep, or retained game objects");
    {
        ConstructionScope observation;
        auto* anchor=GameObject("anchor");auto* bell=GameObject("joint");auto* tip=GameObject("tip");
        bell->parent=anchor;tip->parent=bell;tip->localPosition.y=-.25f;
        SceneClothProbe cloth;
        auto* group=Make("BE_Cloth_bells");group->filter=Make("solver");
        anchor->array={group};
        auto resolve=host.resolve_class;
        host.resolve_class=[](void*,const char*,const char*,const char*,BE_ResolvedClassV1* output) {
            output->type_object=Make("cloth");return BE_Result_Ok;
        };
        CharacterAdapter adapter{"actor","world","ui","",false,{}};
        EnabledMod watch;watch.adapter=&adapter;
        watch.prefab_plan_json=R"({"entries":[{"target":"world","cloth":[{"id":"bells","roots":["joint"]}]}]})";
        cloth.Inspect(anchor,44,"world",watch);
        auto* nativeCloth=Make("MC_Ribbon");nativeCloth->enabled=false;
        anchor->array={nativeCloth};
        watch.prefab_plan_json=R"({"entries":[{"target":"world","operations":[
            {"op":"set_cloth","template":"MC_Ribbon","enabled":false}]}]})";
        SceneClothProbe edited;
        edited.Inspect(anchor,44,"world",watch);host.resolve_class=resolve;
        Check(edited.rows.size()==1 && edited.rows[0]["template"]=="MC_Ribbon" &&
              edited.rows[0]["enabled"]==false && edited.rows[0]["solver"].is_null(),
              "set_cloth-only probe missed a disabled solver or invented a process");
        Check(cloth.chains.size()==1 && !cloth.Finished(100),"full probe failed to start a chain measurement");
        anchor->localPosition.x=tip->localPosition.x=2;
        Check(!cloth.Finished(160) && cloth.chains[0].peak==0,
            "character translation was counted as cloth motion");
        tip->localPosition.y+=.01f;
        Check(cloth.Finished(1600),"cloth measurement did not finish");
        auto measured=nlohmann::json::parse("{\"detail\":3"+cloth.Report()+"}");
        const auto& sample=measured["cloth"].at(0);
        Check(sample["instance_id"]==44 && sample["solver"]["team"]==9 && sample["solver"]["running"]==true &&
            sample["samples"]==3 && measured["cloth_window_ms"]==1500 &&
            std::abs(sample["tip_from_first_mm"].get<float>()-10)<.001f,"relative tip displacement is inaccurate");
        // Dusk has a portable World cloth plan without a bundle, event or node operation.
        adapter.bem2=true;
        adapter.world_resource="chr_0036_jsspsi_postmodel";adapter.ui_resource="chr_0036_jsspsi_uimodel";
        watch.prefab_plan_json=R"json({"version":1,"entries":[{"id":"dusk.aux","target":"world","cloth":[
            {"id":"bad","roots":[null,""]},{"id":"other","platforms":["unrelated"],"roots":["Root"]},
            {"id":"Secondary","roots":["Root/Bip001/Bip001_Pelvis/Bip001_Spine/Bip001_Spine1/Bip001_Spine2/Bip001_Neck/Bip001_Head/VRM_208"],
             "parameters":{"gravity":1.5,"damping":0.4},"preset":"long_hair"},
            {"id":"extra","template":"Custom","roots":[42,"Root/Sash"],"colliders":false}
        ]}]})json";
        std::vector<std::string> warnings;
        const auto plan=Prefab::Scene::Compile(watch,adapter.world_resource,warnings);
        Check(plan && plan->cloth.size()==2 && !warnings.empty() &&
              !Prefab::Scene::Compile(watch,adapter.ui_resource,warnings),"World-only cloth lost or leaked to UI");
        const auto& hair=plan->cloth.front();
        Check(hair.id=="Secondary" && hair.source.empty() && hair.preset=="long_hair" &&
              hair.roots.size()==1 && hair.roots.front().ends_with("/Bip001_Head/VRM_208") &&
              hair.colliders==true && hair.parameters.at("gravity")==1.5 && hair.parameters.at("damping")==0.4 &&
              Prefab::Scene::ClothPreference(hair.preset,"MC_jsspsi_Hair_Back")==0 &&
              Prefab::Scene::ClothPreference(hair.preset,"MC_jsspsi_Hair_Front_Long")==2 &&
              Prefab::Scene::ClothPreference(hair.preset,"MC_jsspsi_Coat")==100,
              "native cloth preset ranking or authored parameters changed");
        const auto& extra=plan->cloth.back();
        Check(extra.source=="Custom" && extra.roots.size()==1 && extra.roots.front()=="Root/Sash" &&
              extra.colliders==false && extra.parameters.is_object(),"cloth override or valid root lost");
        // Use the same sorted, last-key-wins linear tangents as prefab_lab.
        const auto curve=LocalCloth::CompileCurve(nlohmann::json::parse(
            R"({"value":0.8,"curve":[[1,0.25],[0.5,1],[0,1],[0.5,0.5]]})"));
        Check(curve && curve->scale==.8f && curve->keys.size()==3 &&
              curve->keys[0].outSlope==-1 && curve->keys[1].inSlope==-1 &&
              curve->keys[1].outSlope==-.5f && curve->keys[2].inSlope==-.5f &&
              !LocalCloth::CompileCurve(nlohmann::json::parse(R"({"curve":[[0,1],[1,null]]})")),
              "native cloth curve flattened a corner or accepted a malformed point");
        const auto scalar=LocalCloth::CompileCurve(hair.parameters.at("damping"));
        Check(scalar && scalar->scale==.4f && scalar->keys.empty(),"scalar cloth tuning became a curve");
        const LocalCloth::Aliases aliases{{"upper","Left/joint"}};
        const LivePrefab::Paths paths{{"Left/joint",bell},{"Right/joint",tip}};
        const std::string modelName="world";
        auto* rightGroup=Make("RightCollider");
        const LocalCloth::Rig rig{modelName,aliases,paths,{{group,bell,"joint"},{rightGroup,tip,"joint"}}};
        Check(!rig.Named("joint") && rig.Named("upper")==group &&
              rig.Named("world/Right/joint")==rightGroup && !rig.Find("Missing"),
              "collider lookup guessed a repeated name or ignored an alias");
        auto* end=GameObject("end");end->parent=tip;
        auto* side=GameObject("side");side->parent=anchor;
        auto* sideTip=GameObject("end");sideTip->parent=side;
        LocalCloth::Bones occupied,pendingBones;
        Check(!LocalCloth::Claim(tip,occupied,pendingBones) &&
              LocalCloth::Claim(bell,occupied,pendingBones) && !pendingBones.contains(bell) &&
              !LocalCloth::Claim(side,occupied,pendingBones),
              "overlapping parent claimed a partial branch or dropped an independent root");
        occupied.merge(pendingBones);
        Check(LocalCloth::Claim(tip,occupied,pendingBones) && LocalCloth::Claim(bell,occupied,pendingBones) &&
              pendingBones.empty(),"a published solver's branch was claimed twice");
        occupied.clear();
        Check(LocalCloth::Claim(end,occupied,pendingBones) && !LocalCloth::Claim(bell,occupied,pendingBones) &&
              LocalCloth::Claim(tip,occupied,pendingBones) && pendingBones.size()==3,
              "empty chain accepted, or a later root stole its parent's simulated nodes");
    }
    Check(!roots && tracked_handles.empty(),"cloth measurement retained a scene reference");
    // The same weak, read-only traversal resolves event targets within a
    // specific clone. Pooling releases just that clone's changed fields.
    {
        auto* instance=GameObject("world(Clone)");
        auto* animator=Make("Animator");instance->filter=animator;
        auto* lamp=GameObject("Lamp");lamp->parent=instance;lamp->filter=Make("Light");
        auto* other=GameObject("world(Clone)");auto* unrelated=GameObject("Lamp");unrelated->parent=other;
        LivePrefab::light_class.type_object=Make("LightType");
        LivePrefab::particle_class.type_object=Make("ParticleType");
        auto* spark=GameObject("Spark");spark->parent=instance;spark->filter=Make("Particles");
        auto* native=GameObject("Embers");native->parent=instance;native->filter=Make("GameParticles");
        static_cast<Fake*>(native->filter)->particlePlaying=true;
        auto* trail=GameObject("Trail");trail->parent=instance;trail->filter=Make("TrailRenderer");
        auto* cloth=GameObject("BE_Cloth_swing");cloth->parent=lamp;cloth->filter=Make("Solver");
        auto* glow=GameObject("Glow");glow->parent=instance;
        auto* target=Make("Renderer");glow->filter=target;
        auto* sharedMaterial=Make("LightSource");target->materials=Array({sharedMaterial});
        target->props["other"]=7;
        LivePrefab::block_class.class_info=LivePrefab::block_class.type_object=Make("BlockType");
        LivePrefab::trail_class.type_object=Make("TrailType");LivePrefab::cloth_class.type_object=Make("ClothType");
        host.object_new=NewFake;host.string_new=[](void*,const char* value)->void*{return Make(value);};
        CharacterAdapter role{"chr_test","world","ui","",false,{}};
        role.bem2=true;
        EnabledMod mod;
        mod.adapter=&role;mod.appearance="look:snow";mod.selection_key="A";mod.package_id="sample";
        // A prepared route can fail to load. This instance is a regular
        // clone, so its scene operations must still be honored.
        mod.prepared_world=true;
        mod.prefab_plan_json=R"json({"version":1,"entries":[{"id":"night","target":"world",
            "operations":[{"op":"hide","path":"Lamp"}],
            "events":{"motion":{"tracks":[{"state_id":-71,"path":"Lamp","keys":[
                {"t":0,"position":[0,0,0],"rotation":[0,0,0,1],"scale":[1,1,1]},
                {"t":1,"position":[0,2,0],"rotation":[0,0,1,0],"scale":[2,1,1]}]},
                {"state_id":103,"path":"Lamp","mode":"override","weight":0.5,"fade_in":0.25,
                 "keys":[{"t":0.5,"position":[0,12,0],"rotation":[0,0,1,0],"scale":[7,1,1]}]},
                {"state_id":104,"path":"Lamp","weight":0.5,"keys":[{"t":0,"position":[0,4,0],"scale":[2,1,1]}]}]},
              "rules":[{"on":"animation_enter","when":{"eq":["animation_id",-71]},"actions":[
              {"op":"light","path":"Lamp","intensity":4},{"op":"particle","path":"Spark","playing":true},
              {"op":"particle","path":"Embers","playing":true}]},
              {"on":"enter","when":{"eq":["look","snow"]},"actions":[
              {"op":"active","path":"missing","value":false},
              {"op":"trail","path":"Trail","enabled":false},
              {"op":"cloth","group":"swing","enabled":false},
              {"op":"material","path":"Glow","slot":0,"property":"_Intensity","value":3},
              {"op":"light","path":"Lamp","intensity":3}]}]}}]})json";
        g_registry.enabled.push_back(mod);
        LivePrefab::Compile(g_registry);
        ConstructionScope scope;
        LivePrefab::Observe(instance,"world");
        LivePrefab::Observe(instance,"world");
        LivePrefab::Tick(false);
        Check(LivePrefab::instances.size()==1 && !lamp->active_self &&
              static_cast<Fake*>(lamp->filter)->intensity==3.f && unrelated->active_self,
              "prefab event missed an action or crossed clone ownership");
        Check(!static_cast<Fake*>(trail->filter)->enabled && !static_cast<Fake*>(cloth->filter)->enabled &&
              target->props["42"]!=0 && target->props.at("other")==7 && sharedMaterial->props.empty(),
              "visual event changed a shared material or missed a trail/solver");
        lamp->localPosition.y=4.f;
        LivePrefab::MotionPhase(false);
        Check(lamp->localPosition.y==5.f && std::abs(lamp->localRotation.z-.70710678f)<.00001f &&
            lamp->localScale.x==1.5f && static_cast<Fake*>(lamp->filter)->intensity==4.f &&
            unrelated->localPosition.y==0.f && static_cast<Fake*>(spark->filter)->particlePlaying,
            "visual pose or action cue did not use the native Animator time");
        lamp->localScale.x=3.f; // native change before cleanup
        LivePrefab::MotionPhase(true);
        Check(lamp->localPosition.y==4.f && lamp->localRotation.z==0.f && lamp->localScale.x==3.f,
            "visual cleanup accumulated on a constant channel or overrode a newer native pose");
        auto& active=LivePrefab::instances.front();
        auto nextTime=GetTickCount64()+10;
        active.Animate(instance,nextTime);
        Check(lamp->localPosition.y==5.f && lamp->localScale.x==4.5f,"next pose sampled the prior visual output");
        active.RestoreMotion();animator->stateId=102;
        active.Animate(instance,nextTime+10);
        Check(lamp->localPosition.y==4.f && lamp->localScale.x==3.f,"interrupted animation kept a stale delta");
        animator->stateId=103;animator->stateTime=.125f;
        active.Animate(instance,nextTime+11);
        Check(lamp->localPosition.y==6.f && lamp->localScale.x==4.f && std::abs(lamp->localRotation.z-.38268343f)<1e-5f,
            "absolute motion missed the weighted local pose or shortest rotation arc");
        lamp->localScale.x=5.f;
        active.RestoreMotion();animator->stateId=104;
        active.Animate(instance,nextTime+12);
        Check(lamp->localPosition.y==6.f && lamp->localRotation.z==0.f && lamp->localScale.x==7.5f,
            "relative weight inherited override mode or discarded a newer native write");
        active.RestoreMotion();
        Check(lamp->localPosition.y==4.f && lamp->localScale.x==5.f,"weighted track leaked an interrupted pose");
        instance->active_hierarchy=false;
        LivePrefab::instances.front().next_visibility=0;
        LivePrefab::Tick(false);
        Check(lamp->active_self && static_cast<Fake*>(lamp->filter)->intensity==1.f,
              "pool return did not restore native light and activation");
        Check(static_cast<Fake*>(trail->filter)->enabled && static_cast<Fake*>(cloth->filter)->enabled &&
              !target->props.contains("42") && target->props.at("other")==7,
              "pool return did not restore the material, trail and solver");
        Check(!static_cast<Fake*>(spark->filter)->particlePlaying && static_cast<Fake*>(native->filter)->particlePlaying,
            "pool return retained a private emitter or stopped an existing native effect");
        instance->active_hierarchy=true;
        LivePrefab::instances.front().next_visibility=0;
        LivePrefab::Tick(false);
        Check(!lamp->active_self,"returning clone did not restart events");
        static_cast<Fake*>(lamp->filter)->intensity=5.f; // native update after our write
        target->props["42"]=0x41000000u;
        LivePrefab::plans.clear();LivePrefab::Tick(false);
        Check(lamp->active_self && static_cast<Fake*>(lamp->filter)->intensity==5.f &&
              target->props.at("42")==0x41000000u && LivePrefab::instances.empty(),"retirement overrode a newer native update");
        // A pooled effect can move to a different recipient while staying
        // active. Character parents never count as evidence of the caster.
        mod.selection_key="effect";
        mod.prefab_plan_json=R"json({"version":1,"entries":[
          {"id":"mounted","target":"world","events":{"scope":{"attached_to":"chr_test","mount":"Hand"},
            "rules":[{"on":"enter","actions":[{"op":"active","path":"Lamp","value":false}]}]}},
          {"id":"skill","target":"world","events":{"scope":{"caster":"chr_a","target":"enemy_b"},
            "rules":[{"on":"enter","actions":[{"op":"light","path":"Lamp","intensity":7}]}]}},
          {"id":"unknown","target":"world","events":{"scope":{"caster":"chr_a","unknown":"x"},
            "rules":[{"on":"enter","actions":[{"op":"active","path":"Glow","value":false}]}]}}
        ]})json";
        g_registry.enabled={mod};
        LivePrefab::Compile(g_registry);
        auto* wearer=GameObject("chr_test_postmodel(Clone)");
        auto* hand=GameObject("Hand");hand->parent=wearer;
        auto* light=static_cast<Fake*>(lamp->filter);
        instance->parent=hand;
        LivePrefab::Observe(instance,"world");
        LivePrefab::Tick(false);
        Check(!lamp->active_self && glow->active_self && light->intensity==5 &&
              !LivePrefab::plans.at("world")->HasAssembly() && LivePrefab::Battle::Matches("world(Clone)"),
              "mounted effect used an unverified caster or compiled a shared edit");
        LivePrefab::Battle::Publish(instance,"world",{101,10,11,"chr_a","enemy_b"});
        LivePrefab::Tick(false);
        Check(light->intensity==7 && !lamp->active_self && glow->active_self,"matched battle rule did not start in isolation");
        hand->parent=GameObject("chr_other_postmodel(Clone)");
        LivePrefab::Battle::Publish(instance,"world",{101,10,12,"chr_a","enemy_c"});
        LivePrefab::Tick(false);
        Check(light->intensity==5 && lamp->active_self,"live retarget retained a previous owner's visual");
        LivePrefab::Battle::Publish(instance,"world",{102,10,11,"chr_a","enemy_b"});
        LivePrefab::Tick(false);
        Check(light->intensity==7 && lamp->active_self,"second battle activation missed pooled object");
        light->intensity=9;
        LivePrefab::Battle::Publish(instance,"world",{});
        LivePrefab::Tick(false);
        Check(light->intensity==9 && lamp->active_self,"end of effect overwrote a later game edit");
        auto observed=nlohmann::json::parse(LivePrefab::EventReport()).at(0);
        Check(observed.at("activations")==3 && observed.at("identity_updates")==3 &&
            observed.at("last_entry")=="skill" && observed.at("last_target")=="enemy_b",
            "short-lived effects disappeared from the probe or were counted every frame");
        LivePrefab::plans.clear();LivePrefab::Tick(false);
        instance->parent=nullptr;
        mod.prefab_plan_json=R"json({"version":1,"entries":[{"id":"hit","target":"world",
            "events":{"scope":{"caster":"chr_a"},"rules":[{"on":"enter","actions":[
              {"op":"trs","path":"world","scale":[1.25,1.25,1.25]}]}]}}]})json";
        g_registry.enabled={mod};
        LivePrefab::Compile(g_registry);
        LivePrefab::Observe(instance,"world");
        Check(LivePrefab::instances.empty(),"battle-only rules polled unclaimed clones");
        LivePrefab::Battle::Publish(instance,"world",{103,10,11,"chr_a","enemy_b"});
        LivePrefab::Tick(false);
        Check(instance->localScale.x==1.25f,"qualified prefab root did not resolve in battle event");
        LivePrefab::Battle::Publish(instance,"world",{});
        Check(LivePrefab::instances.empty() && instance->localScale.x==1.f,"pooled battle-only rules retained an instance");
        g_registry.enabled.clear();LivePrefab::Compile(g_registry);
        LivePrefab::light_class={};LivePrefab::animator_class={};LivePrefab::particle_class={};
        LivePrefab::block_class={};LivePrefab::cloth_class={};LivePrefab::trail_class={};
    }
    Check(!roots && tracked_handles.empty(),"prefab event handles leaked");
    BattleTests(host);
    PreparedPrefabTests(output,host);
    std::filesystem::remove(capture);
    std::filesystem::remove(SceneProbeDirectory());
    std::filesystem::remove(g_registry_root);
    g_enabled=false;g_registry={};g_registry_root.clear();g_skinned_renderer_class={};
    g_weak_new=nullptr;g_weak_target=nullptr;fake_scene_renderers=nullptr;
    g_host=nullptr;
    std::cout<<"PASS: probe request bounds, JSON escaping, read-only collection, deduplication, disarming, root release\n";
}
struct ProbeStartupContext { std::string catalog; bool armed=false; };
void ProbeDllStartup(const std::filesystem::path& dll,const std::filesystem::path& catalog) {
    auto encoded=std::filesystem::absolute(catalog).u8string();
    ProbeStartupContext context{std::string(reinterpret_cast<const char*>(encoded.data()),encoded.size())};
    BE_HostApiV1 host{}; host.abi_version=BETTER_ENDFIELD_NEXT_MODULE_ABI_V1; host.context=&context;
    host.log=[](void* c,const char*,const char* message) { auto& state=*static_cast<ProbeStartupContext*>(c);
        if(std::string_view(message).starts_with("Native probe armed:")) state.armed=true;
        std::cout<<message<<'\n'; };
    host.copy_catalog_root=[](void* c,char* out,size_t size)->int { const auto& path=static_cast<ProbeStartupContext*>(c)->catalog;
        if(size<=path.size()) return 0; std::memcpy(out,path.c_str(),path.size()+1); return static_cast<int>(path.size()); };
    host.resolve_method=[](void*,const BE_MethodDescriptorV1*,BE_ResolvedMethodV1*) { return BE_Result_NotReady; };
    host.resolve_field=[](void*,const BE_FieldDescriptorV1*,BE_ResolvedFieldV1*) { return BE_Result_NotReady; };
    host.resolve_class=[](void*,const char*,const char*,const char*,BE_ResolvedClassV1*) { return BE_Result_NotReady; };
    host.create_hook=[](void*,const char*,void*,void*,void**) { Check(false,"startup check must never install hooks"); return BE_Result_Failed; };
    host.runtime_invoke=InvokeFake; host.object_unbox=UnboxFake; host.copy_managed_string=StringFake;
    host.object_new=NewFake; host.string_new=[](void*,const char* name)->void* { return Make(name); };
    host.gchandle_new=RootFake; host.gchandle_free=FreeFake;
    HMODULE library=LoadLibraryExW(std::filesystem::absolute(dll).c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    Check(library!=nullptr,"probe DLL load failed");
    auto api=reinterpret_cast<BE_GetModuleApiV1Fn>(GetProcAddress(library,"BetterEndfieldNext_GetModuleApiV1"));
    Check(api!=nullptr,"module API missing");
    Check(api()->initialize(&host)==BE_Result_ContractMismatch,"offline startup should stop at unavailable game contracts");
    Check(context.armed,"actual DLL did not arm the real request");
    FreeLibrary(library);
    std::cout<<"PASS: actual DLL export reads request via Host API before any game calls/hooks\n";
}
}
void AsyncJobsTests(const std::filesystem::path& path) {
    Check(ModelContentSha256({})=="e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855","texture content certificate is not SHA256");
    const std::array<uint8_t,3> sha_abc{'a','b','c'};
    Check(ModelContentSha256(sha_abc)=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad","nonempty texture content certificate is not SHA256");
    // Production Jobs load geometry + metadata and stream texture entries.
    BemPocData payload;std::string error;Check(LoadBem(path,payload,error,{},nullptr,false,false,{},UINT64_MAX,true),error.c_str());
    Check(payload.payload_source && !payload.textures.empty() &&
        std::all_of(payload.textures.begin(),payload.textures.end(),[](const auto& t){return t.Deferred();}),
        "deferred load still decoded texture payloads");
    for (auto& c:payload.components) {
        c.info.flags=kComponentFlagNoGeometry;c.info.original_index_count=6;
        c.keep_material_overrides={{0,0,1}};c.keep_material_names={"material"+std::to_string(c.info.component_id)};
    }
    BE_HostApiV1 host{};host.runtime_invoke=InvokeFake;host.object_unbox=UnboxFake;host.copy_managed_string=StringFake;
    host.object_new=NewFake;host.gchandle_new=TrackedRoot;host.gchandle_free=TrackedFree;
    g_host=&host;g_material_class.class_info=&host;g_texture2d_class.class_info=&host;
    g_weak_new=&TrackedWeak;
    g_weak_target=[](uint32_t h)->void*{auto it=tracked_handles.find(h);return it==tracked_handles.end()?nullptr:it->second;};
    ConfigureFakeObjectClasses();
    g_array_new_specific=[](void*,uintptr_t n)->void*{auto* a=Make();a->array.resize(n);return a;};
    fake_transform_type=Make("TransformType");host.resolve_class=[](void*,const char*,const char*,const char*,BE_ResolvedClassV1* result)->BE_Result {
        result->class_info=fake_transform_type;result->type_object=fake_transform_type;return BE_Result_Ok;
    };
    for (auto& method:g_methods) {method.method_info=&method;method.resolved=true;}
    auto owner=std::make_shared<OwnedCharacterAdapter>();owner->id="chr_test";owner->world="world";owner->ui="ui";
    owner->names={"mesh0","mesh1"};for(const auto& name:owner->names) owner->components.push_back({name.c_str(),6});
    owner->adapter={owner->id.c_str(),owner->world.c_str(),owner->ui.c_str(),"",false,owner->components};
    g_registry={};g_registry.owned_adapters.push_back(owner);
    EnabledMod mod{&owner->adapter,path,"default",false,true,"package\ndefault\nmorph=0\nchecked\noptimized\nrevision","morph=0"};
    g_registry.enabled.push_back(mod);g_hot_switch_runtime=true;g_enabled=true;g_stopping=false;g_pump_thread=GetCurrentThreadId();
    g_model_frame=UINT64_MAX;g_model_frame_budget=FrameBudget{};
    // These checks exercise the asynchronous template route itself: declare
    // complete clone coverage and a live pump, and verify bindings every frame.
    g_model_clone_coverage=true;g_model_pump_ms=GetTickCount64();g_model_verify_interval_ms=0;
    AsyncBemLoader::Backend backend;
    backend.plan=[](const BemRequest&,BemLoadPlan& p,std::string&)->bool{p.reservation_bytes=1024;return true;};
    backend.load=[payload](const BemRequest& request,uint64_t,BemPocData& out,BemLoadStats&,std::string&)->bool{
        Check(request.defer_texture_payloads,"production Job requested whole texture payloads");
        out=payload;return true;
    };
    g_model_loader=std::make_unique<AsyncBemLoader>(AsyncBemLoader::Config{},std::move(backend));
    g_texture_streamer=std::make_unique<TexturePayloadStreamer>();
    auto* original_texture=Make("original");std::array<Fake*,2> meshes{},materials{};
    for (int i=0;i<2;++i) {
        meshes[i]=Make("mesh"+std::to_string(i));meshes[i]->poses=Array({Make()});
        materials[i]=Make("material"+std::to_string(i));materials[i]->textures[7]=original_texture;
    }
    auto receiver=[&](const char* name) {
        auto* root=GameObject(name);auto* mesh_all=Make("Mesh_all");mesh_all->parent=root;
        auto* lod=Make("lod0");lod->parent=mesh_all;root->transforms=Array({mesh_all,lod});
        for (int i=0;i<2;++i) {
            auto* r=Make("receiver"+std::to_string(i));r->parent=lod;r->mesh=meshes[i];r->materials=Array({materials[i]});
            auto* bone=Make("bone"+std::to_string(i));bone->parent=root;r->bones=Array({bone});
            root->array.push_back(r);static_cast<Fake*>(root->transforms)->array.push_back(bone);
        }
        return root;
    };
    auto tick=[&]() {
        ++fake_frame;const auto applies=texture_applies,ctors=texture_ctors;
        {ConstructionScope observation;PumpModelJobs(fake_frame);PumpModelJobs(fake_frame);}
        Check(texture_applies-applies<=1 && texture_ctors-ctors<=1,"global repeated-frame pump submitted multiple textures");
        std::this_thread::yield();
    };
    {
        ConstructionScope observation;auto* ui_root=GameObject("template");auto* live_root=GameObject("scene-receiver");
        live_root->matrix.m[12]=123;auto* ui_renderer=Make();ui_renderer->parent=ui_root;
        auto* live_renderer=Make();live_renderer->parent=live_root;live_renderer->matrix.m[12]=123;
        g_verified_mesh_space_roots={ui_root,live_root};
        Check(SameMeshSpace(ui_renderer,live_renderer),"translated live clone compared scene position to UI prefab");
        live_renderer->matrix.m[12]=124;
        Check(!SameMeshSpace(ui_renderer,live_renderer),"local mesh-space mismatch accepted by verified roots");
        g_verified_mesh_space_roots={};
    }
    auto finish=[&](Fake* root) {
        g_original_finish=[](void*,void*,void*){++finish_calls;};const auto before=finish_calls,ctors=texture_ctors;
        ResourceFinish(nullptr,root,nullptr);
        Check(finish_calls==before+1 && texture_ctors==ctors,"cold Finish blocked/built or missed original delivery");
    };
    auto ready=[&](Fake* root) {
        for (unsigned i=0;i<20000;++i) {
            tick();ConstructionScope observation;
            for(const auto& record:g_completed) if (record.root.Get()==root && record.selection_key==g_registry.enabled[0].selection_key &&
                IsCompletedResource(owner->adapter,root,record.selection_key)) return;
        }
        Check(false,"registered target never reached Ready commit");
    };
    {
        // Two roles cannot accumulate readable native textures in low-peak
        // mode. Do not allocate the second while the first awaits Apply.
        auto pending=std::make_unique<ModelBuildJob>();
        pending->phase=ModelBuildJob::Phase::Texture;pending->textures.emplace_back().phase=2;
        g_model_jobs.push_back(std::move(pending));
        ModelBuildJob next;next.phase=ModelBuildJob::Phase::Texture;
        next.plan=MakeSmallModelPlan(payload);next.textures.emplace_back();
        g_fast_loading=false;
        Check(AdvanceModelTexture(next,fake_frame) && !next.textures[0].decode && !next.textures[0].object,
            "low-peak texture work overlapped native storage across roles");
        g_model_jobs.clear();
        auto* tex=Make("mip-policy");
        PreserveBemTextureResolution(tex,5);
        Check(tex->props["ignoreMip"]==1,"full-resolution request not made before Apply");
        g_fast_loading=true;g_unsynced_upload_bytes=0;g_upload_stats={};
        PaceModelTextureUpload(tex,kRenderSyncBytes);
        Check(!g_upload_stats.render_syncs,"fast mode used low-peak synchronization cadence");
        PaceModelTextureUpload(tex,kFastLoadingSyncBytes-kRenderSyncBytes);
        Check(g_upload_stats.render_syncs==1 && g_unsynced_upload_bytes==0,"fast upload sync missing");
    }
    g_fast_loading=false;g_upload_stats={};g_unsynced_upload_bytes=kRenderSyncBytes-1;
    auto* first=receiver("ui");finish(first);ready(first);
    Check(g_upload_stats.render_syncs==1 && g_upload_stats.sliced_frames &&
        g_upload_stats.texture_bytes && g_upload_stats.peak_frame_bytes==g_upload_stats.peak_texture,
        "frame-sliced submission did not share pacing, or double-counted CPU staging");
    const auto built=texture_applies,constructed=texture_ctors,loads=g_model_loader->Snapshot().started;
    Check(built>=1 && constructed>=1,"production Job did not build textures");
    auto* replacement=static_cast<Fake*>(ArrayValue(static_cast<Fake*>(first->array[0])->materials,0))->textures[7];
    auto* second=receiver("ui");finish(second);ready(second);
    Check(texture_applies==built && texture_ctors==constructed && g_model_loader->Snapshot().started==loads,
        "new pristine UI did not reuse Ready pool before CPU decode/GPU build");
    auto* a=static_cast<Fake*>(first->array[0]);auto* b=static_cast<Fake*>(second->array[0]);
    Check(a->materials!=b->materials && ArrayValue(a->materials,0)!=ArrayValue(b->materials,0) &&
        static_cast<Fake*>(ArrayValue(b->materials,0))->textures[7]==replacement && a->bones!=b->bones,
        "cache hit reused private materials or another instance skeleton");
    g_registry.enabled[0].selection_key="package\ndefault\nmorph=1\nchecked\noptimized\nrevision";
    g_registry.enabled[0].parameters="morph=1";ready(first);ready(second);
    Check(texture_applies==built && texture_ctors==constructed,"Morph-only selection reuploaded textures");
    // Actual binding verification repairs game-side rewrites of the same root.
    b->materials=Array({materials[0]});ready(second);
    Check(static_cast<Fake*>(ArrayValue(b->materials,0))->textures[7]==replacement && texture_applies==built,
        "same-root completed shortcut ignored a game material rewrite");
    // No idle retention (2026-10-03): outside a transaction the module holds no
    // strong handle to a generated texture. The reuse above came from textures
    // still bound to published receivers; decoded bytes were streamed per entry
    // and released right after LoadRawTextureData.
    {ConstructionScope observation;PruneModelAssets(GetTickCount64());}
    Check(StrongHandlesTo(replacement)==0,"generated texture kept alive by an idle strong handle");
    {
        const auto streamed=g_texture_streamer->Snapshot();
        Check(streamed.decoded_count>=1 && streamed.live==0 && streamed.reserved==0 && streamed.peak<=payload.textures[0].info.data_size*2,
            "texture entries were not streamed one at a time and released after upload");
    }
    Check(static_cast<Fake*>(replacement)->destroy_calls==0 && original_texture->destroy_calls==0,
        "pruning destroyed borrowed/live/original assets");
    {
        // Borrowed Mesh ownership uses the same production pool as textures.
        auto* shared_mesh=Make("generated-mesh");
        {ConstructionScope observation;PublishModelAsset("mesh-owner-test",shared_mesh,{meshes[0]},64);}
        {ConstructionScope failed_transaction;Check(BorrowModelAsset("mesh-owner-test",{meshes[0]})==shared_mesh,"finished Mesh pool missed pristine donor");}
        Check(shared_mesh->destroy_calls==0,"failed borrower destroyed a shared Mesh");
        {ConstructionScope observation;
            Check(!BorrowModelAsset("mesh-owner-test",{meshes[1]}),"finished Mesh accepted another pristine donor");
            auto& entry=g_model_assets.back();tracked_handles[entry.object.handle]=Make("recycled-native-id");
            Check(!BorrowModelAsset("mesh-owner-test",{meshes[0]}),"finished Mesh accepted a stale native identity");
        }
    }
    {
        // A published asset is observed weakly only: once nothing references it
        // (managed wrapper collected) it is neither borrowed nor retained.
        auto* unused=Make("unused-generated");
        {ConstructionScope observation;PublishModelAsset("unused",unused,{meshes[0]},128*kLoadingMiB);
            Check(BorrowModelAsset("unused",{meshes[0]})==unused,"live published asset not borrowed");}
        Check(StrongHandlesTo(unused)==0,"published asset retained by an idle lease");
        for (auto& [handle,object]:tracked_handles) if (object==unused) object=nullptr;
        {ConstructionScope observation;Check(!BorrowModelAsset("unused",{meshes[0]}),"released asset was borrowed");
            PruneModelAssets(GetTickCount64());}
        Check(std::none_of(g_model_assets.begin(),g_model_assets.end(),[](const auto& entry){return entry.key=="unused";}) &&
            unused->destroy_calls==0,"released weak entry not pruned, or pruning destroyed it");
    }
    // Four independently observed team resources use the SAME global ledger.
    std::array<Fake*,4> team{receiver("ui"),nullptr,nullptr,nullptr};finish(team[0]);
    for (int i=1;i<4;++i) {
        auto role=std::make_shared<OwnedCharacterAdapter>();role->id="role"+std::to_string(i);
        role->world="world"+std::to_string(i);role->ui="ui"+std::to_string(i);role->names=owner->names;
        for(const auto& name:role->names) role->components.push_back({name.c_str(),6});
        role->adapter={role->id.c_str(),role->world.c_str(),role->ui.c_str(),"",false,role->components};
        auto selection=mod;selection.adapter=&role->adapter;selection.selection_key="role"+std::to_string(i)+"\ndefault\n\nchecked\noptimized\nrevision";
        g_registry.owned_adapters.push_back(role);g_registry.enabled.push_back(selection);
        team[i]=receiver(role->ui.c_str());static_cast<Fake*>(team[i]->array[0])->visible=(i==1);finish(team[i]);
    }
    tick();Check(g_model_jobs.size()==4,"four role requests were not admitted together");
    Check(std::any_of(g_model_jobs.begin(),g_model_jobs.end(),[](const auto& job){return job->priority==LoadPriority::Foreground;}) &&
        std::any_of(g_model_jobs.begin(),g_model_jobs.end(),[](const auto& job){return job->priority==LoadPriority::Visible;}),
        "actual visible target did not get priority, or every request was labelled Foreground");
    {
        // With a main camera, only the visible receiver nearest to it stays
        // Foreground; another visible team member shares the budget as Visible.
        fake_camera=Make("main-camera");team[1]->matrix.m[12]=10;team[2]->matrix.m[12]=2;
        static_cast<Fake*>(team[2]->array[0])->visible=true;
        for (auto& target:g_model_targets) target.next_visibility_ms=0;
        tick();
        auto job_for=[&](Fake* root)->ModelBuildJob* {
            for (const auto& job:g_model_jobs) if (job->target.Get()==root) return job.get();
            return nullptr;
        };
        ConstructionScope observation;auto* near_job=job_for(team[2]);auto* far_job=job_for(team[1]);
        Check(near_job && far_job && near_job->priority==LoadPriority::Foreground && far_job->priority==LoadPriority::Visible,
            "nearest visible receiver to the main camera was not prioritised");
    }
    bool team_ready=false;
    for(unsigned i=0;i<20000 && !team_ready;++i) {
        tick();team_ready=true;ConstructionScope observation;
        for(size_t role=0;role<team.size();++role) {
            bool found=false;
            for(const auto& record:g_completed) if(record.root.Get()==team[role] && record.selection_key==g_registry.enabled[role].selection_key) found=true;
            team_ready=team_ready && found;
        }
    }
    Check(team_ready,"a role starved in the shared frame queue");
    // A donor with its own sampler state cannot borrow the live replacement.
    auto* cancelled=receiver("ui");auto* cancellation_donor=Make("material0");cancellation_donor->textures[7]=Make("original");
    static_cast<Fake*>(cancellation_donor->textures[7])->props["wrap_mode"]=1;
    static_cast<Fake*>(cancelled->array[0])->materials=Array({cancellation_donor});
    g_registry.enabled[0].selection_key="package\nvariant\n\nchecked\noptimized\nrevision";finish(cancelled);
    Fake* cancelled_texture=nullptr;
    for(unsigned i=0;i<20000 && !cancelled_texture;++i) {
        tick();for(const auto& job:g_model_jobs) if(job->target.Get()==cancelled)
            for(const auto& work:job->textures) if(work.object && work.phase>=2 &&
                std::find(job->scope.assets.begin(),job->scope.assets.end(),work.object)!=job->scope.assets.end()) cancelled_texture=static_cast<Fake*>(work.object);
    }
    Check(cancelled_texture,"cancellation did not reach an owned partial texture");
    g_registry.enabled[0].selection_key="package\nlatest\n\nchecked\noptimized\nrevision";tick();
    Check(cancelled_texture->destroy_calls==1 && static_cast<Fake*>(replacement)->destroy_calls==0 && original_texture->destroy_calls==0,
        "revision cancellation leaked/double-destroyed owned texture or destroyed a shared/original asset");
    {ConstructionScope observation;CancelModelJobs();}
    Check(g_texture_streamer->Snapshot().live==0,"cancelled Job kept decoded texture bytes");
    g_model_loader->Shutdown();g_model_loader.reset();g_texture_streamer.reset();g_model_assets.clear();g_model_plans.clear();g_model_targets.clear();g_completed.clear();
    g_generated_texture_identity.clear();g_generated_texture_order.clear();
    g_registry={};g_hot_switch_runtime=false;g_enabled=false;g_pump_thread=0;fake_transform_type=nullptr;fake_camera=nullptr;
    g_model_clone_coverage=false;g_model_pump_ms=0;g_model_verify_interval_ms=500;
    Check(roots==0 && tracked_handles.empty(),"async jobs/cache leaked GC handles");
    g_weak_new=nullptr;g_weak_target=nullptr;g_host=nullptr;
    std::cout<<"PASS production async Finish, per-entry streamed textures released after upload, distinct-frame textures, live published texture reuse without idle holding, Morph texture reuse, private instances, actual binding repair, four-role fairness/camera priority and revision cancellation\n";
}
// Device regression 2026-10-03: every geometry component failed silently in the
// async Mesh phase (palette skin validated from the metadata-only plan), so no
// package was ever replaced. Also covers the synchronous fallbacks and the
// clone-hook ownership that broke betterendfieldnext.model.
std::vector<std::string> captured_logs;
uint64_t fake_mesh_builds=0;
bool fail_next_mesh_build=false;
std::vector<void*> fake_build_donors;
std::map<const void*,std::array<uint8_t,8>> fake_static_fields;
bool LogContains(std::string_view text) {
    return std::any_of(captured_logs.begin(),captured_logs.end(),[&](const auto& line){return line.find(text)!=line.npos;});
}
void AsyncGeometryAndFallbackTests(const std::filesystem::path& path) {
    // Successful registration and fallback traces are opt-in at runtime.
    const bool previousDiagnostics=g_model_runtime_diagnostics.exchange(true);
    BemPocData payload;std::string error;Check(LoadBem(path,payload,error),error.c_str());
    Check(!payload.components.empty() && !(payload.components[0].info.flags&kComponentFlagNoGeometry) &&
        !payload.components[0].bones.empty(),"fixture lost its skinned geometry component");
    for (auto& c:payload.components) c.info.original_index_count=6;
    payload.loading_optimization=true;
    {
        // Root cause in isolation: the Job plan drops vertex streams.
        auto plan=MakeSmallModelPlan(payload);
        Check(plan->data.components[0].streams[2].empty(),"Job plan unexpectedly retained skin payload");
        Check(!CheckSkinStream(plan->data.components[0]) && CheckSkinStream(payload.components[0]),
            "skin validation fixture changed");
        BemComponent weighted;weighted.info.stride2=12;weighted.validated_influences=3;
        Check(ReplacementSkinCapacity(weighted,1)==4 && ReplacementSkinCapacity(weighted,2)==4,
            "low-detail donor clipped the replacement's weighted skin");
        weighted.info.stride2=4;weighted.validated_influences=1;
        Check(ReplacementSkinCapacity(weighted,4)==1,"implicit single-weight layout inherited a wider skin");
    }
    BE_HostApiV1 host{};host.runtime_invoke=InvokeFake;host.object_unbox=UnboxFake;host.copy_managed_string=StringFake;
    host.object_new=NewFake;host.gchandle_new=TrackedRoot;host.gchandle_free=TrackedFree;
    host.log=[](void*,const char*,const char* message){captured_logs.emplace_back(message?message:"");};
    g_host=&host;g_material_class.class_info=&host;g_texture2d_class.class_info=&host;
    g_weak_new=[](void* object,bool)->uint32_t{return TrackedRoot(nullptr,object,0);};
    g_weak_target=[](uint32_t h)->void*{auto it=tracked_handles.find(h);return it==tracked_handles.end()?nullptr:it->second;};
    ConfigureFakeObjectClasses();
    g_array_new_specific=[](void*,uintptr_t n)->void*{auto* a=Make();a->array.resize(n);return a;};
    fake_transform_type=Make("TransformType");host.resolve_class=[](void*,const char*,const char*,const char*,BE_ResolvedClassV1* result)->BE_Result {
        result->class_info=fake_transform_type;result->type_object=fake_transform_type;return BE_Result_Ok;
    };
    for (auto& method:g_methods) {method.method_info=&method;method.resolved=true;}
    g_static_get=[](const void* field,void* value){std::memcpy(value,fake_static_fields[field].data(),8);};
    g_static_set=[](const void* field,void* value){std::memcpy(fake_static_fields[field].data(),value,8);};
    for (auto& field:g_lod.fields) field.resolved.field_info=&field;
    g_model_build_mesh=[](const BemComponent& component,void* donor,void*& mesh,void*)->bool {
        ++fake_mesh_builds;mesh=nullptr;fake_build_donors.push_back(donor);
        if (std::exchange(fail_next_mesh_build,false)) return false;
        Check(component.streams[2].size()==size_t(component.info.vertex_count)*component.info.stride2,
            "Mesh builder received the metadata-only plan instead of decoded geometry");
        auto* built=static_cast<Fake*>(NewAsset(g_material_class.class_info));if (!built) return false;
        built->name="built-mesh";mesh=built;return true;
    };
    auto owner=std::make_shared<OwnedCharacterAdapter>();owner->id="chr_test";owner->world="world";owner->ui="ui";
    owner->names={"mesh0","mesh1"};for(const auto& name:owner->names) owner->components.push_back({name.c_str(),6});
    owner->adapter={owner->id.c_str(),owner->world.c_str(),owner->ui.c_str(),"",false,owner->components};
    g_registry={};g_registry.owned_adapters.push_back(owner);
    EnabledMod mod{&owner->adapter,path,"default",false,true,"package\ndefault\n\nchecked\noptimized\nrevision",""};
    g_registry.enabled.push_back(mod);g_hot_switch_runtime=true;g_enabled=true;g_stopping=false;g_pump_thread=GetCurrentThreadId();
    g_model_frame=UINT64_MAX;g_model_frame_budget=FrameBudget{};g_model_verify_interval_ms=0;
    AsyncBemLoader::Backend backend;
    backend.plan=[](const BemRequest&,BemLoadPlan& p,std::string&)->bool{p.reservation_bytes=1024;return true;};
    backend.load=[payload](const BemRequest&,uint64_t,BemPocData& out,BemLoadStats&,std::string&)->bool{
        out=payload;return true;
    };
    g_model_loader=std::make_unique<AsyncBemLoader>(AsyncBemLoader::Config{},std::move(backend));
    g_texture_streamer=std::make_unique<TexturePayloadStreamer>();
    // The synchronous transaction reads the same decoded payload from its cache.
    auto cached=std::make_shared<const BemPocData>(payload);
    auto seed_payload_cache=[&]{g_payload_cache.clear();g_payload_cache.push_back({mod.package,mod.appearance,mod.selection_key,cached,1,GetTickCount64()+600000});};
    auto* original_texture=Make("original");std::array<Fake*,2> meshes{},materials{};
    for (int i=0;i<2;++i) {
        meshes[i]=Make("mesh"+std::to_string(i));meshes[i]->poses=Array({Make()});
        materials[i]=Make("material"+std::to_string(i));materials[i]->textures[7]=original_texture;
    }
    auto receiver=[&](const char* name) {
        auto* root=GameObject(name);auto* mesh_all=Make("Mesh_all");mesh_all->parent=root;
        auto* lod=Make("lod0");lod->parent=mesh_all;root->transforms=Array({mesh_all,lod});
        for (int i=0;i<2;++i) {
            auto* r=Make("receiver"+std::to_string(i));r->parent=lod;r->mesh=meshes[i];r->materials=Array({materials[i]});
            auto* bone=Make("bone"+std::to_string(i));bone->parent=root;r->bones=Array({bone});
            root->array.push_back(r);static_cast<Fake*>(root->transforms)->array.push_back(bone);
        }
        return root;
    };
    auto tick=[&]{++fake_frame;ConstructionScope observation;PumpModelJobs(fake_frame);std::this_thread::yield();};
    auto completed=[&](Fake* root) {
        ConstructionScope observation;
        for (const auto& record:g_completed) if (record.root.Get()==root && record.selection_key==mod.selection_key) return IsCompletedResource(owner->adapter,root,mod.selection_key);
        return false;
    };
    auto finish=[&](Fake* root) {
        g_original_finish=[](void*,void*,void*){++finish_calls;};const auto before=finish_calls;
        ResourceFinish(nullptr,root,nullptr);Check(finish_calls==before+1,"Finish did not continue the original delivery exactly once");
    };
    auto replaced=[&](Fake* root) {
        auto* r0=static_cast<Fake*>(root->array[0]);
        return r0->mesh && static_cast<Fake*>(r0->mesh)->name=="built-mesh" && ArrayLength(r0->bones)==2;
    };
    {
        // Clone observation (2026-10-03). The Host create_hook chains several
        // modules on one target, so CustomModel and betterendfieldnext.model both
        // hook Internal_CloneSingleWithParent. Coverage decides delivery mode.
        static std::vector<std::pair<std::string,void*>> owners;static bool exclusive=false;
        static int single_marker=0,parent_marker=0;
        host.create_hook=[](void*,const char* module,void* target,void* detour,void** original)->BE_Result {
            for (const auto& [owner,hooked]:owners) if (hooked==target && (exclusive || owner==module)) return BE_Result_Conflict;
            owners.emplace_back(module,target);*original=detour;return BE_Result_Ok;
        };
        auto* single=Contract("clone.single");auto* parent=Contract("clone.with_parent");
        Check(single && parent && std::string_view(parent->descriptor.method_name)=="Internal_CloneSingleWithParent" &&
            std::string_view(single->descriptor.method_name)=="Internal_CloneSingle" && !single->required && !parent->required,
            "clone contracts missing or required");
        single->pointer=&single_marker;parent->pointer=&parent_marker;
        Contract("clone.instantiate")->pointer=nullptr;Contract("clone.instantiate_with_parent")->pointer=nullptr; // stripped
        Check(!kModelCloneHooksRequested,"production build must keep clone hooks off until clone rebind is device-verified");
        // (a) Not requested: no hook, synchronous template delivery.
        g_model_clone_hooks_requested=false;InstallModelCloneHooks();
        Check(owners.empty() && !g_model_clone_coverage.load() &&
            std::string_view(ModelAsyncDeliveryBlocker(GetTickCount64()))=="clone-coverage-unavailable",
            "unrequested clone hooks changed the delivery mode");
        // (b) An exclusive Host refusing a second owner: logged synchronous fallback.
        g_model_clone_hooks_requested=true;exclusive=true;owners={{"betterendfieldnext.model",&parent_marker}};
        InstallModelCloneHooks();
        Check(!g_model_clone_coverage.load() && LogContains("Model clone hook unavailable (clone.with_parent=") &&
            LogContains("template delivery=synchronous fallback") &&
            std::string_view(ModelAsyncDeliveryBlocker(GetTickCount64()))=="clone-coverage-unavailable",
            "refused clone hook did not fall back to the synchronous transaction");
        // (c) Chaining Host: both installed, betterendfieldnext.model still hooks the same target.
        exclusive=false;owners.clear();g_original_clone_single=nullptr;g_original_clone_with_parent=nullptr;
        InstallModelCloneHooks();
        void* model_original=nullptr;
        Check(g_model_clone_coverage.load() && LogContains("Model clone hooks installed") && owners.size()==2 &&
            host.create_hook(nullptr,"betterendfieldnext.model",&parent_marker,&parent_marker+1,&model_original)==BE_Result_Ok,
            "chained clone hooks not installed or betterendfieldnext.model lost Internal_CloneSingleWithParent");
        g_model_pump_ms=GetTickCount64();
        Check(!ModelAsyncDeliveryBlocker(GetTickCount64()),"clone coverage + live pump did not select frame-sliced delivery");
        // (d) An existing Instantiate(position,rotation) entry that cannot be hooked breaks coverage.
        DisableModelCloneHooks();
        static int instantiate_marker=0;Contract("clone.instantiate")->pointer=&instantiate_marker;
        owners={{"betterendfieldnext.other",&instantiate_marker}};exclusive=true;InstallModelCloneHooks();
        Check(!g_model_clone_coverage.load() && LogContains("clone.instantiate="),"unhooked Instantiate entry still claimed coverage");
        static int public_marker=0,public_parent_marker=0;
        auto* public_instantiate=Contract("clone.public_instantiate");
        auto* public_parent=Contract("clone.public_instantiate_with_parent");
        Check(public_instantiate && public_parent && !public_instantiate->required && !public_parent->required,
            "public Instantiate contracts missing or required");
        public_instantiate->pointer=&public_marker;public_parent->pointer=&public_parent_marker;
        exclusive=false;owners.clear();InstallModelCloneHooks();
        Check(g_model_clone_coverage.load() && owners.size()==5 &&
            LogContains("clone.public_instantiate_with_parent,clone.public_instantiate)"),
            "present Instantiate entries were not hooked and reported");
        public_instantiate->pointer=nullptr;public_parent->pointer=nullptr;
        g_original_public_instantiate=nullptr;g_original_public_instantiate_with_parent=nullptr;
        Contract("clone.instantiate")->pointer=nullptr;
        g_original_clone_single=nullptr;g_original_clone_with_parent=nullptr;g_original_instantiate=nullptr;
        single->pointer=nullptr;parent->pointer=nullptr;host.create_hook=nullptr;
        g_model_clone_hooks_requested=kModelCloneHooksRequested;
    }
    {
        // A: asynchronous geometry Job reaches a Ready commit (failed on device).
        g_model_clone_coverage=true;g_model_pump_ms=GetTickCount64();
        auto* root=receiver("ui");const auto builds=fake_mesh_builds;finish(root);
        Check(fake_mesh_builds==builds && !completed(root),"async Finish built synchronously while the pump was confirmed");
        for (unsigned i=0;i<20000 && !completed(root);++i) tick();
        Check(completed(root) && replaced(root),"async geometry Job never committed (metadata-only plan rejected the palette)");
        Check(fake_mesh_builds>builds && LogContains("Model Ready committed") && LogContains("Model Job phase") &&
            LogContains("Model delivery registered"),"async geometry Job diagnostics missing");
    }
    {
        // B1: pump never ran -> proven synchronous transaction inside Finish.
        g_model_clone_coverage=true;g_model_pump_ms=0;seed_payload_cache();
        auto* root=receiver("ui");finish(root);
        Check(completed(root) && replaced(root),"pump-not-started Finish did not fall back to the synchronous build");
        Check(LogContains("Model delivery synchronous resource=ui role=chr_test reason=pump-not-started"),"synchronous fallback reason not logged");
        const auto jobs=g_model_jobs.size();tick();tick();
        Check(g_model_jobs.size()==jobs && completed(root),"synchronously committed delivery was rebuilt asynchronously");
        // B2: stalled pump.
        g_model_pump_ms=GetTickCount64()-kModelPumpStallMs-1;auto* stalled=receiver("ui");finish(stalled);
        Check(completed(stalled) && LogContains("reason=pump-stalled"),"stalled pump did not fall back to the synchronous build");
    }
    {
        // B3: production default (no parent-clone coverage) keeps templates
        // synchronous; a natural clone of that template is recognised as
        // complete instead of being rebuilt.
        g_model_clone_coverage=false;tick();seed_payload_cache();
        auto* root=receiver("ui");finish(root);
        Check(completed(root) && LogContains("reason=clone-coverage-unavailable"),"default delivery did not stay synchronous");
        auto* clone=GameObject("ui(Clone)");auto* mesh_all=Make("Mesh_all");mesh_all->parent=clone;
        auto* lod=Make("lod0");lod->parent=mesh_all;clone->transforms=Array({mesh_all,lod});
        for (int i=0;i<2;++i) {
            auto* source=static_cast<Fake*>(root->array[i]);
            auto* r=Make(source->name);r->parent=lod;r->mesh=source->mesh;r->materials=Array({});
            static_cast<Fake*>(r->materials)->array=static_cast<Fake*>(source->materials)->array;
            auto* bones=Array({});
            for (void* b:static_cast<Fake*>(source->bones)->array) {
                auto* bone=Make(static_cast<Fake*>(b)->name);bone->parent=clone;bones->array.push_back(bone);
                static_cast<Fake*>(clone->transforms)->array.push_back(bone);
            }
            r->bones=bones;clone->array.push_back(r);
        }
        const auto builds=fake_mesh_builds;RegisterModelClone(root,clone);
        for (int i=0;i<4;++i) tick();
        Check(g_model_jobs.empty() && fake_mesh_builds==builds,"natural clone of a synchronously committed template was rebuilt");
        // Game/camera renderer toggles on a committed receiver are not a new
        // selection: no second decode/build in synchronous template mode.
        static_cast<Fake*>(root->array[0])->enabled=false;
        for (int i=0;i<4;++i) tick();
        Check(g_model_jobs.empty() && fake_mesh_builds==builds,"renderer drift on a synchronous receiver queued a rebuild");
        static_cast<Fake*>(root->array[0])->enabled=true;
        g_model_clone_coverage=true;
    }
    {
        // C: async Job failure after decode -> one synchronous fallback.
        g_model_assets.clear();g_model_plans.clear();seed_payload_cache();
        g_model_pump_ms=GetTickCount64();auto* root=receiver("ui");
        fail_next_mesh_build=true;finish(root);
        for (unsigned i=0;i<20000 && !completed(root);++i) tick();
        Check(completed(root) && replaced(root),"failed async Job did not fall back to the synchronous build");
        Check(LogContains("Model Job failed resource=ui phase=Mesh") && LogContains("reason=Mesh build/readback refused") &&
            LogContains("Model fallback=synchronous resource=ui") && LogContains("Model fallback result=committed"),
            "Job failure/fallback reasons not logged");
    }
    {
        // D: frame-sliced template delivery. An instance cloned from the template
        // before the commit is observed by the clone hook and replaced as well.
        g_model_clone_coverage=true;g_model_pump_ms=GetTickCount64();g_model_assets.clear();g_model_plans.clear();
        auto* root=receiver("ui");finish(root);
        static Fake* early=nullptr;early=receiver("ui(Clone)");
        g_original_clone_with_parent=[](void*,void*,bool,void*)->void*{return early;};
        Check(ModelCloneWithParent(root,nullptr,false,nullptr)==early && !completed(root),
            "clone hook changed the Instantiate result or committed synchronously");
        for (unsigned i=0;i<20000 && !(completed(root) && completed(early));++i) tick();
        Check(completed(root) && replaced(root) && completed(early) && replaced(early) && g_model_clones_registered.load()>=1,
            "an instance cloned before the frame-sliced commit kept the original model");
        Check(LogContains("mode=frame-sliced"),"frame-sliced transaction summary missing");
        g_original_clone_with_parent=nullptr;
    }
    {
        // E: the synchronous transaction decodes deferred texture entries one at
        // a time and releases each after LoadRawTextureData (peak = one texture).
        BemPocData deferred;Check(LoadBem(path,deferred,error,{},nullptr,false,true,{},UINT64_MAX,true),error.c_str());
        for (auto& c:deferred.components) c.info.original_index_count=6;
        uint64_t largest=0,total=0;
        for (const auto& t:deferred.textures) {Check(t.Deferred(),"deferred fixture decoded a texture");largest=std::max<uint64_t>(largest,t.info.data_size);total+=t.info.data_size;}
        Check(deferred.textures.size()>=2 && total>largest,"fixture needs two textures");
        auto shared=std::make_shared<const BemPocData>(deferred);
        g_payload_cache.clear();g_payload_cache.push_back({mod.package,mod.appearance,mod.selection_key,shared,1,GetTickCount64()+600000});
        g_model_clone_coverage=false;const auto first_log=captured_logs.size();
        auto* root=receiver("ui");finish(root);
        Check(completed(root) && replaced(root),"deferred synchronous delivery failed");
        const auto summary=std::find_if(captured_logs.begin()+first_log,captured_logs.end(),[](const auto& line){
            return line.starts_with("Model upload transaction resource=ui mode=synchronous published=true");});
        Check(summary!=captured_logs.end() && summary->find(" decodedPeakBytes="+std::to_string(largest)+" ")!=std::string::npos &&
            summary->find(" textureConstructed="+std::to_string(deferred.textures.size())+" ")!=std::string::npos &&
            summary->find(" uploadFrames=1 ")!=std::string::npos,
            "synchronous transaction held more than one decoded texture or summary missing");
        g_model_clone_coverage=true;
    }
    {
        // F: device regression (diag5 2026-10-03). Without clone coverage the
        // world template is committed synchronously inside _FinishWithAsset.
        // Later the receiver still holds this module's generated Mesh while
        // (1) its material array was rewritten after delivery, or (2) the
        // managed wrappers seen at commit were recycled (weak handles dead,
        // native objects alive). Hot switch must trace the saved Original and
        // build the next package from it; disable must restore the Original.
        g_weak_new=&TrackedWeak;g_model_clone_coverage=false;g_model_assets.clear();g_model_plans.clear();
        g_model_targets.clear(); // earlier blocks' receivers would compete for the one restore per frame
        auto completed_key=[&](Fake* root,const std::string& key) {
            ConstructionScope observation;
            for (const auto& record:g_completed) if (record.root.Get()==root && record.selection_key==key)
                return IsCompletedResource(owner->adapter,root,key);
            return false;
        };
        auto rewrite_materials=[&](Fake* root) {
            for (void* r:root->array) {
                auto* receiver=static_cast<Fake*>(r);auto* rewritten=Array({});
                for (void* m:static_cast<Fake*>(receiver->materials)->array) {
                    auto* source=static_cast<Fake*>(m);auto* copy=Make(source->name);
                    copy->shader=source->shader;copy->textures=source->textures;rewritten->array.push_back(copy);
                }
                receiver->materials=rewritten;
            }
        };
        auto recycle_wrappers=[&](Fake* root) {
            for (auto& [handle,object]:tracked_handles)
                if (object && object!=root && weak_handles.contains(handle) && !StrongHandlesTo(object)) object=nullptr;
        };
        auto run_case=[&](const char* label,bool rewrite,bool recycle) {
            g_registry.enabled={mod};seed_payload_cache();
            auto* root=receiver("world");std::array<void*,2> original_bones{};
            for (int i=0;i<2;++i) original_bones[i]=ArrayValue(static_cast<Fake*>(root->array[i])->bones,0);
            finish(root);
            Check(completed_key(root,mod.selection_key) && replaced(root),"synchronous world template was not committed");
            tick(); // the pump registers the synchronously handled receiver (desired=A)
            auto* r0=static_cast<Fake*>(root->array[0]);void* first_mesh=r0->mesh;
            auto drift=[&]{if (rewrite) rewrite_materials(root);if (recycle) recycle_wrappers(root);};
            drift();
            EnabledMod next=mod;next.selection_key+="\nB";g_registry.enabled={next};
            g_payload_cache.push_back({next.package,next.appearance,next.selection_key,cached,1,GetTickCount64()+600000});
            fake_build_donors.clear();
            for (unsigned i=0;i<20000 && !completed_key(root,next.selection_key);++i) tick();
            if (!completed_key(root,next.selection_key) || !replaced(root) || r0->mesh==first_mesh) {
                std::cerr<<"case="<<label<<'\n';
                for (const auto& line:captured_logs) if (line.find("world")!=line.npos || line.find("lineage")!=line.npos) std::cerr<<"  log: "<<line<<'\n';
                for (auto& t:g_model_targets) std::cerr<<"  target "<<(t.root.Get()?ObjectName(t.root.Get()):"<dead>")<<" desired="<<t.desired.size()<<" failed="<<t.failed_selection.size()<<" verified="<<t.verified_selection.size()<<'\n';
                std::cerr<<"  jobs="<<g_model_jobs.size()<<'\n';
                Check(false,"world hot switch kept the previous package (saved Original not traced)");
            }
            Check(!fake_build_donors.empty() && std::all_of(fake_build_donors.begin(),fake_build_donors.end(),[&](void* donor){
                return donor==meshes[0] || donor==meshes[1];}),"hot switch built from the previous generated Mesh instead of the Original");
            drift();
            g_registry.enabled.clear();
            auto restored=[&]{
                for (int i=0;i<2;++i) {
                    auto* r=static_cast<Fake*>(root->array[i]);
                    if (r->mesh!=meshes[i] || ArrayLength(r->materials)!=1 || ArrayValue(r->materials,0)!=materials[i]) return false;
                }
                return true;
            };
            for (int i=0;i<200 && !restored();++i) tick(); // one restore transaction per frame across all targets
            for (int i=0;i<2;++i) {
                auto* r=static_cast<Fake*>(root->array[i]);
                if (r->mesh!=meshes[i] || ArrayLength(r->materials)!=1 || ArrayValue(r->materials,0)!=materials[i] ||
                    ArrayLength(r->bones)!=1 || ArrayValue(r->bones,0)!=original_bones[i]) {
                    std::cerr<<"case="<<label<<" receiver="<<i<<" mesh="<<(r->mesh==meshes[i])<<" mat="<<(ArrayLength(r->materials)==1 && ArrayValue(r->materials,0)==materials[i])
                        <<" bones="<<(ArrayLength(r->bones)==1 && ArrayValue(r->bones,0)==original_bones[i])<<" nbones="<<ArrayLength(r->bones)<<'\n';
                    for (const auto& line:captured_logs) if (line.find("Hot switch")!=line.npos || line.find("lineage")!=line.npos) std::cerr<<"  log: "<<line<<'\n';
                    Check(false,"hot switch disable did not restore the Original world binding");
                }
            }
            Check(LogContains("Hot switch restored original resource: world"),"disable restore not logged");
            std::erase_if(g_model_targets,[&](const auto& target){return target.root.Get()==root;});
        };
        run_case("materials-rewritten-after-sync-delivery",true,false);
        run_case("managed-wrappers-recycled",false,true);
        run_case("both",true,true);
        g_registry.enabled={mod};g_model_clone_coverage=true;
    }
    Check(LogContains("Model pump first run"),"first pump run not logged");
    {ConstructionScope observation;CancelModelJobs();g_lod.Restore();g_lod.pipeline.Reset();}
    g_model_loader->Shutdown();g_model_loader.reset();g_texture_streamer.reset();g_model_assets.clear();g_model_plans.clear();g_model_targets.clear();g_completed.clear();
    g_generated_texture_identity.clear();g_generated_texture_order.clear();
    {std::lock_guard lock(g_model_clone_watch_mutex);g_model_clone_watch.clear();g_model_clone_watch_size=0;}
    g_payload_cache.clear();cached.reset();
    g_registry={};g_hot_switch_runtime=false;g_enabled=false;g_pump_thread=0;fake_transform_type=nullptr;
    g_model_clone_coverage=false;g_model_pump_ms=0;g_model_verify_interval_ms=500;g_model_build_mesh=&BuildModelMesh;
    g_static_get=nullptr;g_static_set=nullptr;for (auto& field:g_lod.fields) field.resolved.field_info=nullptr;
    Check(roots==0 && tracked_handles.empty(),"fallback/async geometry tests leaked GC handles");
    g_model_runtime_diagnostics=previousDiagnostics;
    g_weak_new=nullptr;g_weak_target=nullptr;g_host=nullptr;
    std::cout<<"PASS async geometry Job commit, pump-not-started/stalled synchronous fallback, chained clone hooks/refusal fallback, early clone replaced by frame-sliced commit, natural clone reuse, Job-failure fallback, per-texture synchronous decode and diagnostics\n";
}
void ResourceTypeBoundaryTests(const std::filesystem::path& package_path) {
    BE_HostApiV1 host{};host.runtime_invoke=InvokeFake;host.object_unbox=UnboxFake;host.copy_managed_string=StringFake;
    host.object_new=NewFake;host.gchandle_new=TrackedRoot;host.gchandle_free=TrackedFree;g_host=&host;
    ConfigureFakeObjectClasses();
    g_weak_new=TrackedWeak;
    g_weak_target=[](uint32_t h)->void* {auto it=tracked_handles.find(h);return it==tracked_handles.end()?nullptr:it->second;};
    g_array_new_specific=[](void*,uintptr_t count)->void* {auto* value=Make();value->array.resize(count);return value;};
    for (auto& method:g_methods) {method.method_info=&method;method.resolved=true;}
    g_renderer_class.type_object=Make("RendererType");g_static_renderer_class.class_info=Make("MeshRendererClass");
    g_skinned_renderer_class.class_info=Make("SkinnedMeshRendererClass");g_mesh_filter_class.type_object=Make("MeshFilterType");
    g_material_class.class_info=Make("MaterialClass");
    g_static_get=[](const void* field,void* value){std::memcpy(value,fake_static_fields[field].data(),8);};
    g_static_set=[](const void* field,void* value){std::memcpy(fake_static_fields[field].data(),value,8);};
    for (auto& field:g_lod.fields) field.resolved.field_info=&field;
    g_original_finish=[](void*,void* asset,void*) {++finish_calls;last_finished_asset=asset;};
    g_enabled=true;g_stopping=false;g_hot_switch_runtime=false;g_probe.active=false;

    for (bool static_mesh:{true,false}) {
        auto owner=std::make_shared<OwnedCharacterAdapter>();
        owner->id=static_mesh?"wpn_lance_0006":"chr_test_ult";owner->world=owner->ui=owner->id;
        owner->names={"body_mesh"};owner->components={{owner->names[0].c_str(),6,"Meshes/body",static_mesh}};
        owner->adapter={owner->id.c_str(),owner->world.c_str(),owner->ui.c_str(),"",false,owner->components,
            "explicit","assets/test/resource.prefab",0,true};
        g_registry={};g_registry.owned_adapters.push_back(owner);
        EnabledMod mod{&owner->adapter,package_path,"default",false,false,"type-boundary-selection",""};
        g_registry.enabled.push_back(mod);
        auto payload=std::make_shared<BemPocData>();BemComponent component;component.static_mesh=static_mesh;
        component.info.component_id=0;component.info.original_index_count=6;
        // A real hide operation exercises capture/material preparation/commit
        // without substituting any of those production functions or a GPU.
        component.info.flags=kComponentFlagNoGeometry|kComponentFlagHidden;payload->components.push_back(component);
        g_payload_cache.push_back({mod.package,mod.appearance,mod.selection_key,payload,0,GetTickCount64()+60000});
        const auto receiver=[&](bool clone) {
            auto* asset=GameObject(owner->world+(clone?"(Clone)":""));auto* group=Make("Meshes");group->parent=asset;
            auto* renderer=Make("body");renderer->parent=group;renderer->materials=Array({Make("material")});
            renderer->runtime_class=const_cast<void*>(static_mesh?g_static_renderer_class.class_info:g_skinned_renderer_class.class_info);
            auto* mesh=Make("body_mesh");
            if (static_mesh) {auto* filter=Make("filter");filter->mesh=mesh;renderer->filter=filter;}
            else {renderer->mesh=mesh;auto* bone=Make("bone");bone->parent=asset;renderer->bones=Array({bone});}
            asset->array={renderer};return asset;
        };
        auto* prefab=receiver(false);auto* clone=receiver(true);
        for (const char* type:{"SpriteClass","Texture2DClass"}) {
            auto* collision=Make(owner->world);collision->runtime_class=Make(type);
            // Even a misleadingly populated mock cannot masquerade as a prefab.
            collision->array=prefab->array;
            for (bool async:{false,true}) {
                g_model_clone_coverage=async;g_model_pump_ms=GetTickCount64();
                const auto calls=fake_runtime_calls,finished=finish_calls,held=roots;
                ResourceFinish(nullptr,collision,nullptr);
                Check(finish_calls==finished+1 && last_finished_asset==collision,"same-name non-prefab was not passed through exactly once");
                Check(fake_runtime_calls==calls && roots==held && g_model_deliveries.empty() && g_model_jobs.empty(),
                    "same-name non-prefab was invoked, rooted or queued by delivery");
            }
            const auto calls=fake_runtime_calls,held=roots;
            {
                ConstructionScope scope;std::vector<PreparedBinding> bindings;
                SynchronousModelDelivery(collision,"type-test");
                Check(!ProcessResource(collision,scope),"direct processing accepted a non-prefab");
                Check(!CaptureGenericResourceBindings(owner->adapter,*payload,collision,bindings),"capture accepted a non-prefab");
                Check(!IsCompletedResource(owner->adapter,collision),"completion accepted a non-prefab");
                Check(!RegisterModelDelivery(collision) && !RegisterModelDelivery(prefab,collision),"registration accepted a non-prefab receiver/source");
                Check(!EnqueueResourceBuild(collision,mod) && !RememberModelTarget(collision,mod),"async queue accepted a non-prefab");
            }
            Check(fake_runtime_calls==calls && roots==held,"direct rejection invoked Unity or retained a non-prefab");
        }
        // Unresolved reflection contracts also pass through, even for a valid
        // named prefab; a missing check is never treated as permission.
        for (bool missing_class:{true,false}) {
            const auto cls=g_game_object_class;const auto get_class=g_object_class;
            if (missing_class) g_game_object_class={};else g_object_class=nullptr;
            const auto calls=fake_runtime_calls,finished=finish_calls;
            ResourceFinish(nullptr,prefab,nullptr);
            Check(finish_calls==finished+1 && fake_runtime_calls==calls && g_model_deliveries.empty(),"missing type contract did not fail closed");
            g_game_object_class=cls;g_object_class=get_class;
        }
        g_model_clone_coverage=false;
        for (auto* asset:{prefab,clone}) {
            const auto calls=game_object_calls,finished=finish_calls;
            ResourceFinish(nullptr,asset,nullptr);
            Check(finish_calls==finished+1 && last_finished_asset==asset,"valid prefab/clone lost the original callback");
            Check(game_object_calls>calls && !static_cast<Fake*>(asset->array[0])->enabled,
                "valid static/skinned prefab or clone did not reach the real commit");
            Check(!g_completed.empty() && g_model_deliveries.size()==1,"committed prefab/clone was not recorded");
            g_model_deliveries.clear();
        }
        auto* pending=receiver(true);g_model_clone_coverage=true;g_model_pump_ms=GetTickCount64();
        ResourceFinish(nullptr,pending,nullptr);
        Check(g_model_deliveries.size()==1 && static_cast<Fake*>(pending->array[0])->enabled,"valid async clone did not register before commit");
        g_model_deliveries.clear();
        AsyncBemLoader::Backend backend;
        backend.plan=[](const BemRequest&,BemLoadPlan& plan,std::string&){plan.reservation_bytes=1024;return true;};
        backend.load=[payload](const BemRequest&,uint64_t,BemPocData& out,BemLoadStats&,std::string&){out=*payload;return true;};
        g_model_loader=std::make_unique<AsyncBemLoader>(AsyncBemLoader::Config{},std::move(backend));
        Check(EnqueueResourceBuild(pending,mod) && g_model_jobs.size()==1 && g_model_jobs[0]->target.Get()==pending,
            "valid static/skinned clone was refused by the production async queue");
        {ConstructionScope scope;CancelModelJobs();}
        g_model_loader->Shutdown();g_model_loader.reset();
        g_completed.clear();g_payload_cache.clear();g_original_mesh_pins.clear();
    }
    {ConstructionScope scope;g_lod.Restore();g_lod.pipeline.Reset();}
    {std::lock_guard lock(g_model_clone_watch_mutex);g_model_clone_watch.clear();g_model_clone_watch_size=0;}
    g_model_clone_coverage=false;g_model_pump_ms=0;g_registry={};g_enabled=false;
    g_renderer_class={};g_static_renderer_class={};g_skinned_renderer_class={};g_mesh_filter_class={};g_game_object_class={};
    g_static_get=nullptr;g_static_set=nullptr;for (auto& field:g_lod.fields) field.resolved.field_info=nullptr;
    Check(roots==0 && tracked_handles.empty(),"resource type boundary tests leaked roots");
    g_weak_new=nullptr;g_weak_target=nullptr;g_host=nullptr;
    std::cout<<"PASS resource type boundary: same-name Sprite/Texture2D passthrough, missing contracts, static/skinned prefab+clone real commit and async registration/queue\n";
}

#include "custom_model_scene_rebind_tests.inc"
#include "custom_model_instance_lineage_tests.inc"
#include "custom_model_first_enable_tests.inc"
#include "custom_model_android_discovery_tests.inc"
#include "custom_model_android_legacy_discovery_tests.inc"
#include "custom_model_npc_root_tests.inc"

#include "custom_model_clone_support_tests.inc"
#include "custom_model_material_cache_tests.inc"
#include "custom_model_retired_resources_tests.inc"
#include "aurora_runtime_checks.inc"

std::map<void*,float> lifecycle_material_values;
void* BE_CALL InvokeDriverLifecycle(void* context,const void* method,void* object,void** args,void** exception) {
    const auto key=std::string_view(static_cast<const MethodContract*>(method)->key);
    if (key=="material.set_float") {lifecycle_material_values[object]=*static_cast<float*>(args[1]);return nullptr;}
    return InvokeFake(context,method,object,args,exception);
}
void DriverLifecycleTests(const std::filesystem::path& ordinary_package,const std::filesystem::path& driver_package={}) {
    BE_HostApiV1 host{};host.runtime_invoke=InvokeDriverLifecycle;host.object_unbox=UnboxFake;
    host.copy_managed_string=StringFake;host.gchandle_new=TrackedRoot;host.gchandle_free=TrackedFree;
    host.string_new=[](void*,const char* name)->void* {return Make(name);};
    g_host=&host;g_weak_new=TrackedWeak;
    g_weak_target=[](uint32_t h)->void* {auto it=tracked_handles.find(h);return it==tracked_handles.end()?nullptr:it->second;};
    ConfigureFakeObjectClasses();
    for (auto& method:g_methods) {method.method_info=&method;method.resolved=true;}
    g_array_new_specific=[](void*,uintptr_t count)->void* {auto* n=Make();n->array.resize(count);return n;};
    g_dynamic_meshes.clear();g_completed.clear();g_driver_resources.clear();g_animation_driver.Reset();
    g_driver_material_writes.clear();g_driver_dirty_meshes.clear();g_driver_morph_active=false;
    g_registry={};lifecycle_material_values.clear();
    CharacterAdapter owners[3]{};owners[0].id="owner-A";owners[1].id="owner-B";owners[2].id="owner-A-other-resource";
    for (auto& owner:owners) {owner.world_resource=owner.id;owner.ui_resource=owner.id;owner.default_package="";}
    const std::string manifest=R"({"drivers":[{"id":"audit","default_playing":true,"bindings":[{"type":"morph_parameter","target":"shared"}]}]})";
    const std::string package="package-A.bem";
    Check(g_animation_driver.LoadFromManifest(manifest,package),"lifecycle manifest rejected");
    g_driver_resources.push_back({&owners[0],{},"selection-A"});
    g_driver_resources.push_back({&owners[2],{},"selection-C"});
    Fake* meshes[4]{};Fake* renderers[4]{};Fake* materials[4]{};
    for (int i=0;i<4;++i) {
        auto* root=GameObject("root");meshes[i]=Make("mesh");materials[i]=Make("material");renderers[i]=Make("renderer");
        renderers[i]->mesh=meshes[i];renderers[i]->materials=Array({materials[i]});root->array={renderers[i]};
        CompletedResource record;record.adapter=&owners[i==1?1:i==3?2:0];
        record.selection_key=i==0?"selection-A":i==1?"selection-B":i==2?"selection-retired":"selection-C";
        Check(record.root.Set(root),"lifecycle root setup failed");
        CompletedBinding binding;binding.component_id=0;
        Check(binding.mesh.Set(meshes[i]) && binding.renderer.Set(renderers[i]),"lifecycle binding setup failed");
        WeakObject material;Check(material.Set(materials[i]),"lifecycle material setup failed");
        binding.materials.push_back(std::move(material));
        if (i==0) {binding.material_overrides.resize(1);binding.material_overrides[0].floats.push_back({"_Audit",0.25f});}
        auto morph=std::make_shared<BemMorphSet>();
        DynamicMeshRecord dynamic;dynamic.morph=morph;g_dynamic_meshes[binding.mesh.instance_id]=std::move(dynamic);
        record.bindings.push_back(std::move(binding));g_completed.push_back(std::move(record));
    }
    // Frame-sliced jobs register samples before their CompletedResource is
    // published. Maintenance must not discard those in-flight samples.
    DynamicMeshRecord pending;pending.morph=std::make_shared<BemMorphSet>();
    g_dynamic_meshes[2147483000]=std::move(pending);
    PruneCompletedResources();
    Check(g_dynamic_meshes.contains(2147483000),"maintenance discarded an unpublished job's morph samples");
    size_t morph_targets=0,material_targets=0;
    ForEachMorphedMesh([&](void*,const BemMorphSet&,void*){++morph_targets;});
    ForEachDriverMaterial(0,0,[&](void*,const CompletedBinding&){++material_targets;});
    Check(morph_targets==2 && material_targets==2,"drivers crossed package or selection ownership, or missed a resource of the same package");
    renderers[0]->mesh=Make("game-rebound-mesh");morph_targets=material_targets=0;
    ForEachMorphedMesh([&](void*,const BemMorphSet&,void*){++morph_targets;});
    ForEachDriverMaterial(0,0,[&](void*,const CompletedBinding&){++material_targets;});
    Check(morph_targets==1 && material_targets==1,"driver targeted a renderer that no longer owns the recorded mesh");
    renderers[0]->mesh=meshes[0];
    std::unordered_set<uint64_t> touched;
    WriteDriverMaterial(DriverMaterialKind::Float,0,0,"_Audit",0.9f,{},false,0.1f,{},touched);
    Check(lifecycle_material_values.size()==2 && lifecycle_material_values[materials[0]]==0.9f &&
        lifecycle_material_values[materials[3]]==0.9f,"driver material write escaped its owner");
    ReleaseDriverMaterials(nullptr);
    Check(lifecycle_material_values[materials[0]]==0.25f && lifecycle_material_values[materials[3]]==0.1f,
        "authored baseline on one target suppressed fallback restore on another");
    // The second resource compacts manifest component 7 to its local slot 0.
    // It must not inherit component 0's commands when adopted by a prefab.
    const std::array<ComponentIdentity,1> other{{{"other",6,"Mesh",false,7}}};
    owners[2].components=other;
    auto& secondary=g_completed.back();
    secondary.private_prefab=true;secondary.prefab_instance=true;
    secondary.prefab_targets=std::make_shared<const PrefabTargets>();
    secondary.prefab_drivers=std::move(secondary.bindings);
    WriteDriverMaterial(DriverMaterialKind::Float,0,0,"_Audit",0.8f,{},false,0.1f,{},touched);
    Check(lifecycle_material_values[materials[0]]==0.8f && lifecycle_material_values[materials[3]]==0.1f,
        "local component 0 intercepted a different resource's driver");
    WriteDriverMaterial(DriverMaterialKind::Float,7,0,"_Audit",0.6f,{},false,0.2f,{},touched);
    Check(lifecycle_material_values[materials[0]]==0.8f && lifecycle_material_values[materials[3]]==0.6f,
        "prefab driver did not resolve the package-wide component");
    ReleaseDriverMaterials(nullptr);
    Check(lifecycle_material_values[materials[0]]==0.25f && lifecycle_material_values[materials[3]]==0.2f,
        "driver restore did not preserve each resource's authored address");
    // A source and its inherited renderer use a single mesh. Keep the
    // template as the last reference when restoring after the instance exits.
    {
        auto sample=std::make_shared<BemMorphSet>();
        sample->vertices={0};sample->stride=12;sample->base.resize(12);
        auto& channel=sample->channels.emplace_back();
        channel.parameter="shared";channel.max_tick=1;
        channel.frames={{0,true,{}},{1,false,{{0,1.f,0,0}}}};
        auto& dynamic=g_dynamic_meshes[ModelInstanceId(meshes[3])];
        auto previous=std::exchange(dynamic.morph,sample);
        CompletedResource staged;
        staged.private_prefab=true;staged.adapter=&owners[2];staged.selection_key="selection-C";
        auto* renderer=Make("shared-mesh-source");renderer->mesh=meshes[3];
        auto& slot=staged.bindings.emplace_back();
        Check(staged.root.Set(GameObject("source")) && slot.mesh.Set(meshes[3]) && slot.renderer.Set(renderer),
            "shared morph fixture unavailable");
        g_completed.push_back(std::move(staged));
        static int calls=0;static float position=0;calls=0;
        auto old=g_channel.set_native_channel;
        const auto mode=g_vertex_upload_mode.exchange(kVertexUploadChannel);
        const bool available=std::exchange(g_vertex_upload_available[kVertexUploadChannel],true);
        g_channel.set_native_channel=[](void*,int32_t,int32_t,int32_t,const void* raw,int32_t,int32_t,int32_t,int32_t) {
            ++calls;position=*static_cast<const float*>(raw);
        };
        ApplyDriverMorph({{"shared",0.f,1.f,1.f}});
        Check(calls==1 && position==1.f,"shared prefab mesh was uploaded twice or not animated");
        renderers[3]->mesh=nullptr;
        ApplyDriverMorph({});
        Check(calls==2 && position==0.f && g_driver_dirty_meshes.empty(),"last prefab reference did not restore morph");
        renderers[3]->mesh=meshes[3];
        auto klass=std::exchange(g_static_renderer_class.class_info,renderers[3]);
        renderers[3]->runtime_class=renderers[3]->filter=renderers[3];
        g_vertex_upload_mode=kVertexUploadByteRange;g_channel.set_native_channel=nullptr;
        const bool rawEnabled=std::exchange(g_vertex_upload_available[kVertexUploadByteRange],true);
        auto rawSetter=std::exchange(g_engine.set_vertex_buffer_data,
            +[](void*,int32_t,const void* raw,int32_t,int32_t,int32_t,int32_t,int32_t) {
                ++calls;std::memcpy(&position,raw,sizeof(position));
            });
        ApplyDriverMorph({{"shared",0.f,1.f,1.f}});ApplyDriverMorph({});
        Check(calls==4 && position==0.f && meshes[3]->props["dirty"]==2 && renderer->props["dirty"]==2 &&
            !renderers[3]->props.contains("dirty"),"byte-range sharing lost rest pose or invalidated the wrong renderer type");
        renderers[3]->runtime_class=renderers[3]->filter=nullptr;g_static_renderer_class.class_info=klass;
        g_engine.set_vertex_buffer_data=rawSetter;g_vertex_upload_available[kVertexUploadByteRange]=rawEnabled;
        g_channel.set_native_channel=old;g_vertex_upload_mode=mode;g_vertex_upload_available[kVertexUploadChannel]=available;
        dynamic.morph=std::move(previous);g_completed.pop_back();
    }
    for (int i:{0,2}) {
        EnabledMod mod;mod.adapter=&owners[i];mod.package=package;mod.selection_key=i==0?"selection-A":"selection-C";
        g_registry.enabled.push_back(std::move(mod));
    }
    Check(DriverOwnerMatchesRegistry(g_registry),"multi-resource driver owner did not match registry");
    g_animation_driver.Pause("audit");EnsureAnimationDriverLoaded();
    Check(g_animation_driver.Summaries()[0].state==DriverState::Paused,"unchanged owner reloaded the clock or lost its pause state");
    g_registry.enabled.clear();EnsureAnimationDriverLoaded();
    Check(g_animation_driver.DriverCount()==0 && g_animation_driver.LoadedPath().empty() && g_driver_resources.empty() &&
        g_driver_material_writes.empty() && !g_driver_morph_active && g_sounding_drivers.empty(),"all-disabled retained driver state");
    Check(g_animation_driver.LoadFromManifest(manifest,package),"lifecycle reload setup failed");
    g_driver_resources.push_back({&owners[0],{},"selection-A"});
    EnabledMod ordinary;ordinary.adapter=&owners[0];ordinary.package=ordinary_package;ordinary.selection_key="ordinary";
    ordinary.has_drivers=false;
    g_registry.enabled.push_back(ordinary);++g_registry_generation;EnsureAnimationDriverLoaded();
    Check(g_animation_driver.DriverCount()==0 && g_driver_resources.empty(),"switch to a driverless package retained the preceding clock");
    if (!driver_package.empty()) {
        BemPackageInfo metadata;std::string why;
        Check(ReadBemPackageInfo(driver_package,metadata,why,false,BemLoadMode::Runtime) && metadata.has_drivers,
            "driver-bearing manifest was classified as a static appearance");
        EnabledMod live;live.adapter=&owners[0];live.package=driver_package;live.selection_key="selection-A";live.drivers="audit:play:1500";
        live.has_drivers=metadata.has_drivers;
        g_registry.enabled={live};++g_registry_generation;EnsureAnimationDriverLoaded();
        Check(g_animation_driver.DriverCount()==1 && DriverOwnerMatchesRegistry(g_registry) &&
            g_animation_driver.HasActiveDrivers() && g_animation_driver.Summaries()[0].speed_millis==1500,
            "late-enabled package did not load and apply controls");
        WriteDriverMaterial(DriverMaterialKind::Float,0,0,"_Audit",0.9f,{},false,0.1f,{},touched);
        UnloadAnimationDriver("test-reload");
        Check(lifecycle_material_values[materials[0]]==0.25f && g_driver_applied_overrides.empty(),"unload lost the prior baseline or control cache");
        EnsureAnimationDriverLoaded();
        Check(g_animation_driver.HasActiveDrivers() && g_animation_driver.Summaries()[0].speed_millis==1500,
            "same-package reload skipped saved controls");
        g_registry.enabled[0].selection_key="selection-new";EnsureAnimationDriverLoaded();morph_targets=0;
        ForEachMorphedMesh([&](void*,const BemMorphSet&,void*){++morph_targets;});
        Check(morph_targets==0 && DriverOwnerMatchesRegistry(g_registry),"new selection still targeted the retired selection");
        ordinary.adapter=&owners[1];g_registry.enabled.push_back(ordinary);
        EnsureAnimationDriverLoaded();Check(g_animation_driver.DriverCount()==1,"unrelated ordinary package disturbed the active driver");
        g_registry.enabled.erase(g_registry.enabled.begin());EnsureAnimationDriverLoaded();
        Check(g_animation_driver.DriverCount()==0 && g_driver_resources.empty(),"disabling just the driver package retained its clock");
        g_registry.enabled={live};EnsureAnimationDriverLoaded();
        Check(g_animation_driver.DriverCount()==1,"driver could not reload after partial disable");
        g_registry.enabled[0].package=driver_package.parent_path()/"missing-driver-fixture.bem";
        EnsureAnimationDriverLoaded();
        Check(g_animation_driver.DriverCount()==0 && g_driver_resources.empty(),"failed package load retained the retired clock");
        g_registry.enabled.clear();EnsureAnimationDriverLoaded();
    }
    // No owner and no prior writes: idle maintenance must not touch Unity meshes.
    const auto calls=fake_runtime_calls;ApplyDriverMorph({});Check(calls==fake_runtime_calls,"idle morph maintenance touched Unity");
    g_registry={};g_dynamic_meshes.clear();g_completed.clear();g_driver_resources.clear();g_animation_driver.Reset();
    lifecycle_material_values.clear();
    Check(roots==0 && tracked_handles.empty(),"driver lifecycle leaked handles");
    g_host=nullptr;g_weak_new=nullptr;g_weak_target=nullptr;
    std::cout<<"PASS driver lifecycle: package/selection isolation, multi-resource ownership, live renderer guard, per-target restore, all-disabled, driverless switch, reload controls and idle behavior"<<std::endl;
}

void SkinBindingAuditTests() {
    BE_HostApiV1 host{};host.runtime_invoke=InvokeFake;host.object_unbox=UnboxFake;
    host.copy_managed_string=StringFake;host.gchandle_new=TrackedRoot;host.gchandle_free=TrackedFree;
    g_host=&host;g_weak_new=TrackedWeak;
    g_weak_target=[](uint32_t h)->void* {auto it=tracked_handles.find(h);return it==tracked_handles.end()?nullptr:it->second;};
    for (auto& method:g_methods) {method.method_info=&method;method.resolved=true;}
    {
        ConstructionScope scope;
        auto* renderer=Make("audit-renderer");auto* mesh=Make("audit-mesh");
        auto* renderer_object=GameObject("audit-object");renderer->game_object=renderer_object;
        auto* material=Make("audit-material");renderer->materials=Array({material});
        auto* a=Make("bone-a");auto* b=Make("bone-b");auto* pose=Make();
        renderer->mesh=mesh;renderer->bones=Array({a,b});renderer->root_bone=a;mesh->poses=Array({pose});
        CompletedBinding binding;
        Check(binding.mesh.Set(mesh),"audit mesh setup failed");
        for (auto* bone:{a,b}) {WeakObject weak;Check(weak.Set(bone),"audit bone setup failed");binding.bones.push_back(std::move(weak));}
        binding.bone_paths={"root/a","root/b"};
        CaptureSkinBindingAudit(renderer,mesh,binding.skin_audit);
        const auto handles=tracked_handles.size();const auto writes=fake_binding_write_calls;
        const auto baseline=DescribeSkinBindingState(binding,renderer);
        renderer->enabled=false;
        Check(DescribeSkinBindingState(binding,renderer).find(" enabled=0")!=std::string::npos,
            "audit missed renderer disable");
        renderer->enabled=true;renderer_object->active_self=false;renderer_object->active_hierarchy=false;
        Check(DescribeSkinBindingState(binding,renderer).find(" activeSelf=0 activeHierarchy=0")!=std::string::npos,
            "audit missed inactive GameObject");
        renderer_object->active_self=true;renderer_object->active_hierarchy=true;material->alive=false;
        Check(DescribeSkinBindingState(binding,renderer).find("material[0]=dead")!=std::string::npos,
            "audit missed destroyed material");
        material->alive=true;auto* shader=material->shader;material->shader=Make("replacement-shader");
        Check(DescribeSkinBindingState(binding,renderer)!=baseline,
            "audit missed shader replacement");
        material->shader=shader;
        Check(baseline.find("boneMismatches=0")!=baseline.npos && baseline.find("changedPoses=0")!=baseline.npos,
            "audit rejected an unchanged palette");
        renderer->bones=Array({b,a});
        auto state=DescribeSkinBindingState(binding,renderer);
        Check(state.find("boneMismatches=2")!=state.npos && state.find("firstBone=0")!=state.npos,
            "audit missed an external palette reorder");
        renderer->bones=Array({a});state=DescribeSkinBindingState(binding,renderer);
        Check(state.find("bones=1/2")!=state.npos,"audit missed a truncated palette");
        renderer->bones=Array({a,b});renderer->root_bone=b;
        Check(DescribeSkinBindingState(binding,renderer)!=baseline,"audit missed a rootBone replacement");
        renderer->root_bone=a;pose->matrix.m[12]=3;state=DescribeSkinBindingState(binding,renderer);
        Check(state.find("changedPoses=1")!=state.npos,"audit missed same-mesh bindpose mutation");
        pose->matrix.m[12]=0;mesh->poses=Array({pose,Make()});state=DescribeSkinBindingState(binding,renderer);
        Check(state.find("bindposes=2/1")!=state.npos,"audit missed bindpose count changes");
        mesh->poses=Array({pose});renderer->mesh=Make("replacement-mesh");
        Check(DescribeSkinBindingState(binding,renderer)!=baseline,"audit missed a mesh replacement");
        renderer->mesh=mesh;renderer->root_bone=nullptr;
        SkinBindingAudit null_root;CaptureSkinBindingAudit(renderer,mesh,null_root);
        Check(null_root.root_known && null_root.root_bone.instance_id==0,"null rootBone mistaken for an unavailable API");
        auto* contract=const_cast<MethodContract*>(Contract("skinned.get_root_bone"));contract->resolved=false;
        SkinBindingAudit missing_root;CaptureSkinBindingAudit(renderer,mesh,missing_root);
        Check(!missing_root.root_known && DescribeSkinBindingState(binding,renderer).find("rootBone=unavailable")!=std::string::npos,
            "optional rootBone contract became mandatory");
        contract->resolved=true;
        Check(fake_binding_write_calls==writes,"passive audit modified the receiver");
        Check(tracked_handles.size()>=handles,"audit unexpectedly released live roots");
    }
    Check(roots==0 && tracked_handles.empty(),"skin audit leaked GC handles");
    g_host=nullptr;g_weak_new=nullptr;g_weak_target=nullptr;
    std::cout<<"PASS passive skin audit: palette reorder/count, mesh/rootBone replacement, bindpose changes, optional API, zero receiver writes and no retained GC roots"<<std::endl;
}
void WindowsShadowTests() {
    static std::string shadow_test_log;shadow_test_log.clear();
    BE_HostApiV1 host{};host.runtime_invoke=InvokeFake;host.object_unbox=UnboxFake;host.copy_managed_string=StringFake;
    host.log=[](void*,const char*,const char* message) {shadow_test_log+=std::string(message)+'\n';};
    host.object_new=NewFake;host.gchandle_new=TrackedRoot;host.gchandle_free=TrackedFree;g_host=&host;
    fake_transform_type=Make("TransformType");
    host.resolve_class=[](void*,const char*,const char*,const char* name,BE_ResolvedClassV1* type)->BE_Result {
        if (std::string_view(name)!="Transform") return BE_Result_NotReady;
        type->class_info=fake_transform_type;type->type_object=fake_transform_type;return BE_Result_Ok;
    };
    g_weak_new=TrackedWeak;g_weak_target=[](uint32_t h)->void* {auto it=tracked_handles.find(h);return it==tracked_handles.end()?nullptr:it->second;};
    ConfigureFakeObjectClasses();g_array_new_specific=[](void*,uintptr_t n)->void* {auto* a=Make();a->array.resize(n);return a;};
    for (auto& method:g_methods) {method.method_info=&method;method.resolved=true;}
    g_renderer_class.type_object=Make("Renderer");g_skinned_renderer_class.class_info=Make("SkinnedRenderer");
    auto* asset=GameObject("shadow_postmodel");auto* mesh_all=Make("Mesh_all");mesh_all->parent=asset;
    auto* lod=Make("lod0");lod->parent=mesh_all;auto* bone=Make("Bone");bone->parent=asset;
    auto* shadow_root=Make("Shadow_Proxy");shadow_root->parent=asset;auto* desktop=Make("SP_Desktop");desktop->parent=shadow_root;
    auto* visible=Make("body_lod0");visible->parent=lod;visible->runtime_class=const_cast<void*>(g_skinned_renderer_class.class_info);
    auto* original=Make("body_lod0");auto* replacement=Make("custom_body");auto* reduced=Make("reduced_body");
    original->component_api_allowed=false;replacement->component_api_allowed=false;
    reduced->component_api_allowed=false;asset->component_api_allowed=false;
    visible->mesh=original;visible->bones=Array({bone});visible->materials=Array({Make("body_material")});visible->shadow_mesh=reduced;
    auto* proxy=Make("body_shadowProxyDesktop");proxy->parent=desktop;proxy->runtime_class=visible->runtime_class;
    proxy->mesh=reduced;proxy->bones=Array({bone});proxy->materials=visible->materials;
    // Live instances can rotate the visible/proxy axes independently by 90
    // degrees. Exact ownership must still support commit, rebind and restore.
    proxy->matrix.m[5]=0;proxy->matrix.m[6]=-1;proxy->matrix.m[9]=1;proxy->matrix.m[10]=0;
    auto* other=Make("hair_shadowProxyDesktop");other->parent=desktop;other->runtime_class=visible->runtime_class;
    other->mesh=Make("unrelated_reduced");other->bones=Array({bone});other->materials=visible->materials;
    asset->array={visible,proxy,other};asset->transforms=Array({bone});
    const std::array<ComponentIdentity,1> components{{{"body_lod0",6,"Mesh_all/lod0/body_lod0",false}}};
    const CharacterAdapter adapter{"shadow_role","shadow_postmodel","shadow_postmodel","",false,components,"character","assets/shadow.prefab",0,true};
    const CharacterAdapter legacy_adapter{"shadow_role","shadow_postmodel","shadow_uimodel","",false,components};
    Check(!SameAdapter(adapter,legacy_adapter),"package selection identities were incorrectly merged");
    // Replacements keep the original name but have different geometry counts,
    // exactly as live packages do. Only the saved Original may validate them.
    replacement->name="body_lod0";replacement->index_count=12;
    BemPocData bem;bem.components.resize(1);bem.components[0].info.component_id=0;bem.components[0].info.original_index_count=6;
    {
        ConstructionScope scope;std::vector<PreparedBinding> baseline;
        Check(CaptureGenericResourceBindings(adapter,bem,asset,baseline) && baseline.size()==1,"desktop visible capture failed");
        std::vector<GenericRendererCandidate> index;
        Check(BuildGenericRendererIndex(adapter,asset,asset,index) && index.size()==3,"desktop proxy missing from explicit clone index");
        auto tx=baseline;tx[0].custom_mesh=replacement;tx[0].custom_materials=visible->materials;
        const auto writes=fake_binding_write_calls;
        Check(PrepareWindowsShadows(adapter,bem,asset,tx) && tx.size()==2 && fake_binding_write_calls==writes,
            "desktop preparation mutated Unity or failed to include exact proxy");
        Check(tx[0].custom_shadow==1 && !tx[0].custom_shadow_mesh && !tx[1].custom_enabled,"desktop caster takeover policy incorrect");
        visible->shadow_mesh=nullptr;auto reduced_tx=baseline;
        Check(PrepareWindowsShadows(adapter,bem,asset,reduced_tx) && reduced_tx.size()==2,
            "independent reduced proxy without a shadowMesh link was not recognized");
        visible->shadow_mesh=reduced;
        reject_material_renderer=proxy;rejected=false;
        Check(CommitResource<PreparedBinding>(tx,ApplyPreparedBinding,RestorePreparedBinding)!=CommitResult::Committed &&
            visible->mesh==original && visible->shadow_mode==0 && visible->shadow_mesh==reduced && proxy->enabled,
            "failed desktop transaction did not restore mesh/casting/proxy");
        reject_material_renderer=nullptr;rejected=false;scope.failed=false;
        CompletedResource record;Check(RememberResource(adapter,asset,tx,record,"shadow-test",true),"desktop Original capture failed");
        Check(CommitResource<PreparedBinding>(tx,ApplyPreparedBinding,RestorePreparedBinding)==CommitResult::Committed &&
            visible->shadow_mode==1 && !visible->shadow_mesh && !proxy->enabled && other->enabled,"desktop projection handoff failed");
        PublishCompleted(std::move(record),asset);
        Check(IsCompletedResource(adapter,asset,"shadow-test"),"desktop completion did not recognize shadow state");
        visible->shadow_mesh=reduced;Check(!IsCompletedResource(adapter,asset,"shadow-test"),"stale game proxy writeback was not detected");
        visible->shadow_mesh=nullptr;
        std::vector<PreparedBinding> legacy;
        Check(CaptureGenericResourceBindings(legacy_adapter,bem,asset,legacy) && legacy.size()==1 &&
            legacy[0].original_mesh==replacement && DonorMesh(legacy[0])==original && legacy[0].saved_original,
            "explicit to legacy switch lost the pristine geometry/rollback donor");
        auto* legacy_mesh=Make("body_lod0");legacy_mesh->index_count=18;legacy_mesh->component_api_allowed=false;
        legacy[0].custom_mesh=legacy_mesh;legacy[0].custom_materials=visible->materials;
        Check(PrepareWindowsShadows(legacy_adapter,bem,asset,legacy) && legacy.size()==2 &&
            legacy[1].saved_original && !legacy[1].custom_enabled,
            "cross-format switch lost desktop proxy Original state");
        reject_material_renderer=proxy;rejected=false;
        Check(CommitResource<PreparedBinding>(legacy,ApplyPreparedBinding,RestorePreparedBinding)==CommitResult::Restored &&
            visible->mesh==replacement && visible->shadow_mode==1 && !visible->shadow_mesh && !proxy->enabled,
            "failed cross-format package switch did not retain the previous appearance");
        reject_material_renderer=nullptr;rejected=false;scope.failed=false;
        CompletedResource legacy_record;
        Check(RememberResource(legacy_adapter,asset,legacy,legacy_record,"shadow-legacy-test",true) &&
            CommitResource<PreparedBinding>(legacy,ApplyPreparedBinding,RestorePreparedBinding)==CommitResult::Committed,
            "explicit to legacy package switch failed");
        PublishCompleted(std::move(legacy_record),asset);
        Check(IsCompletedResource(legacy_adapter,asset,"shadow-legacy-test") &&
            !IsCompletedResource(adapter,asset,"shadow-legacy-test"),
            "cross-format lineage weakened package completion identity");
        // An already-spawned instance still shares the legacy generation's
        // Mesh, but must recover its own bones when the explicit package wins.
        auto* clone=GameObject("shadow_postmodel(Clone)");
        auto* clone_mesh_all=Make("Mesh_all");clone_mesh_all->parent=clone;
        auto* clone_lod=Make("lod0");clone_lod->parent=clone_mesh_all;
        auto* clone_bone=Make("Bone");clone_bone->parent=clone;
        auto* clone_visible=Make("body_lod0");clone_visible->parent=clone_lod;
        clone_visible->runtime_class=visible->runtime_class;clone_visible->mesh=legacy_mesh;
        clone_visible->materials=visible->materials;clone_visible->bones=Array({clone_bone});clone_visible->shadow_mode=1;
        auto* clone_shadow=Make("Shadow_Proxy");clone_shadow->parent=clone;
        auto* clone_desktop=Make("SP_Desktop");clone_desktop->parent=clone_shadow;
        auto* clone_proxy=Make("body_shadowProxyDesktop");clone_proxy->parent=clone_desktop;
        clone_proxy->runtime_class=proxy->runtime_class;clone_proxy->mesh=reduced;
        clone_proxy->materials=proxy->materials;clone_proxy->bones=clone_visible->bones;clone_proxy->enabled=false;
        clone->array={clone_visible,clone_proxy};clone->transforms=Array({clone_bone});
        std::vector<PreparedBinding> clone_bindings;
        Check(CaptureGenericResourceBindings(adapter,bem,clone,clone_bindings) &&
            DonorMesh(clone_bindings[0])==original && ArrayValue(DonorBones(clone_bindings[0]),0)==clone_bone &&
            PrepareWindowsShadows(adapter,bem,clone,clone_bindings) && clone_bindings.size()==2 &&
            clone_bindings[1].saved_original && clone_bindings[1].donor_enabled,
            "legacy scene clone lost Original geometry, local bones or proxy state during explicit switch");
        auto rekeyed=adapter;rekeyed.resource_id="other-package-resource-id";
        std::vector<PreparedBinding> rekeyed_bindings;
        Check(CaptureGenericResourceBindings(rekeyed,bem,asset,rekeyed_bindings) &&
            DonorMesh(rekeyed_bindings[0])==original,
            "package-local resource id blocked Original lineage");
        auto* unknown_mesh=Make("body_lod0");visible->mesh=unknown_mesh;
        std::vector<PreparedBinding> unknown;
        Check(!CaptureGenericResourceBindings(adapter,bem,asset,unknown),
            "cross-format lineage accepted an unrecorded Mesh with a matching name/count");
        visible->mesh=legacy_mesh;
        std::vector<PreparedBinding> hot;
        Check(CaptureGenericResourceBindings(adapter,bem,asset,hot) &&
            hot[0].original_mesh==legacy_mesh && DonorMesh(hot[0])==original && hot[0].saved_original,
            "legacy to explicit switch validated the old package instead of the pristine Mesh");
        auto foreign_key=hot[0].receiver_key;foreign_key.character="other-role";
        Check(!SameReceiverLineage(foreign_key,hot[0].receiver_key),"cross-role Original lineage was accepted");
        foreign_key=hot[0].receiver_key;foreign_key.resource="shadow_uimodel";
        Check(!SameReceiverLineage(foreign_key,hot[0].receiver_key),"cross-resource Original lineage was accepted");
        foreign_key=hot[0].receiver_key;foreign_key.path="Mesh_all/lod1/body_lod1";
        Check(!SameReceiverLineage(foreign_key,hot[0].receiver_key),"cross-LOD Original lineage was accepted");
        auto* switched=Make("switched_body");switched->component_api_allowed=false;
        hot[0].custom_mesh=switched;hot[0].custom_materials=visible->materials;
        const auto before_hot=fake_binding_write_calls;
        Check(PrepareWindowsShadows(adapter,bem,asset,hot) && hot.size()==2 &&
            fake_binding_write_calls==before_hot,"rotated proxy hot-switch prepare failed or wrote bindings");
        CompletedResource switched_record;
        Check(RememberResource(adapter,asset,hot,switched_record,"shadow-hot-test",true) &&
            CommitResource<PreparedBinding>(hot,ApplyPreparedBinding,RestorePreparedBinding)==CommitResult::Committed &&
            visible->mesh==switched && visible->shadow_mode==1 && !visible->shadow_mesh && !proxy->enabled,
            "rotated proxy hot-switch commit failed");
        PublishCompleted(std::move(switched_record),asset);
        Check(IsCompletedResource(adapter,asset,"shadow-hot-test"),"rotated proxy hot-switch readback failed");
        auto kept=bem;kept.components[0].info.flags=kComponentFlagNoGeometry;std::vector<PreparedBinding> keep;
        Check(CaptureGenericResourceBindings(adapter,kept,asset,keep),"desktop keep capture failed");
        keep[0].custom_mesh=DonorMesh(keep[0]);keep[0].custom_materials=visible->materials;
        Check(PrepareWindowsShadows(adapter,kept,asset,keep) && keep.size()==2 && keep[1].custom_enabled,
            "keep after replacement did not restore independent proxy");
        Check(CommitResource<PreparedBinding>(keep,ApplyPreparedBinding,RestorePreparedBinding)==CommitResult::Committed &&
            visible->shadow_mode==0 && visible->shadow_mesh==reduced && proxy->enabled,"keep did not restore original shadow policy");
        g_completed.clear();
        auto material_only=baseline;kept.components[0].info.flags=kComponentFlagNoGeometry;
        Check(PrepareWindowsShadows(adapter,kept,asset,material_only) && material_only.size()==1 && !material_only[0].change_shadow,
            "material-only edit changed shadow policy");
        auto hidden=bem;hidden.components[0].info.flags=kComponentFlagNoGeometry|kComponentFlagHidden;
        auto hide=baseline;hide[0].custom_enabled=false;
        Check(PrepareWindowsShadows(adapter,hidden,asset,hide) && hide.size()==2 && !hide[1].custom_enabled,"hidden part retained old proxy");
        // A projection palette is a slice of the same live skeleton, not a
        // second skeleton. Most parts use a subset; yvonne cloth_04 and
        // typhoea body_01 use a superset (26/24 and 39/35 bones). The
        // canonical SP_Desktop path is already a unique 1:1 owner proof.
        auto* spine=Make("Bip001_Spine");spine->parent=asset;
        auto* spine1=Make("Bip001_Spine1");spine1->parent=asset;
        proxy->bones=Array({bone,spine,spine1});
        auto superset=baseline;superset[0].custom_mesh=replacement;superset[0].custom_materials=visible->materials;
        Check(PrepareWindowsShadows(adapter,bem,asset,superset) && superset.size()==2 &&
            !superset[1].custom_enabled && superset[0].custom_mesh==replacement,
            "extended same-skeleton proxy palette was rejected by canonical path ownership");
        // A superset-shaped but disjoint palette is still a foreign skeleton.
        auto* foreign_a=Make("ForeignBoneA");foreign_a->parent=asset;
        auto* foreign_b=Make("ForeignBoneB");foreign_b->parent=asset;
        proxy->bones=Array({foreign_a,foreign_b});
        auto disjoint=baseline;
        Check(!PrepareWindowsShadows(adapter,bem,asset,disjoint) && disjoint.size()==1,
            "disjoint extended proxy palette was accepted as the same skeleton");
        proxy->bones=Array({bone});
        proxy->matrix.m[5]=1;proxy->matrix.m[6]=0;proxy->matrix.m[9]=0;proxy->matrix.m[10]=1;
        auto* foreign=Make("ForeignBone");proxy->bones=Array({foreign});
        // A declined shadow stage must leave the geometry transaction intact:
        // PrepareResource / CommitModelJob publish it without any shadow writes.
        auto invalid=baseline;invalid[0].custom_mesh=replacement;invalid[0].custom_materials=visible->materials;
        Check(!PrepareWindowsShadows(adapter,bem,asset,invalid) && invalid.size()==1 && proxy->enabled &&
            invalid[0].custom_mesh==replacement && !invalid[0].change_shadow && !invalid[0].custom_shadow_mesh,
            "same-name proxy with foreign skeleton was accepted, or a declined shadow stage mutated the geometry transaction");
        shadow_test_log.clear();
        // Mesh-identity ownership also only toggles enabled state: different
        // coordinates must neither block it nor hide competing owners.
        proxy->name="fallback_shadowProxyDesktop";
        proxy->bones=Array({bone});proxy->matrix.m[12]=3;invalid=baseline;
        g_verified_mesh_space_roots={asset,nullptr};
        const auto fallback_writes=fake_binding_write_calls;
        auto* matrix_getter=const_cast<MethodContract*>(Contract("transform.local_to_world"));
        matrix_getter->resolved=false;
        const bool fallback_prepared=PrepareWindowsShadows(adapter,bem,asset,invalid);
        matrix_getter->resolved=true;
        Check(fallback_prepared && invalid.size()==2 && !invalid[1].custom_enabled &&
            fake_binding_write_calls==fallback_writes,"different-space fallback ownership was blocked or mutated bindings");
        auto* competing=Make("competing_lod0");competing->parent=lod;competing->runtime_class=visible->runtime_class;
        competing->mesh=reduced;competing->bones=Array({bone});competing->materials=visible->materials;
        asset->array.push_back(competing);invalid=baseline;
        Check(!PrepareWindowsShadows(adapter,bem,asset,invalid) && invalid.size()==1 &&
            shadow_test_log.find("ambiguous desktop proxy owner")!=std::string::npos,
            "different-space competing owner was ignored");
        asset->array.pop_back();
        g_verified_mesh_space_roots={};proxy->matrix.m[12]=0;
        proxy->name="body_shadowProxyDesktop";
        auto* contract=const_cast<MethodContract*>(Contract("android.shadow_mesh_set"));contract->resolved=false;invalid=baseline;
        Check(!PrepareWindowsShadows(adapter,bem,asset,invalid),"missing desktop setter was ignored");contract->resolved=true;
    }
    g_completed.clear();g_original_mesh_pins.clear();
    Check(roots==0 && tracked_handles.empty(),"desktop shadow test leaked Original handles");
    g_host=nullptr;g_weak_new=nullptr;g_weak_target=nullptr;g_renderer_class={};g_skinned_renderer_class={};fake_transform_type=nullptr;
    std::cout<<"PASS Windows shadow casting, exact desktop ownership, rollback, completion readback, keep/hidden restore and refusal\n";
}
void SkeletonTwoBoneTests() {
    const SkeletonIkVector shoulder{0,0,0},elbow{0.18f,0,0},wrist{0.18f,0.22f,0};
    constexpr float upper=0.18f,lower=0.22f;
    const SkeletonIkVector target{0.19f,0.13f,0.12f};
    SkeletonTwoBoneSolution solution;
    const auto checkLengths=[&] {
        Check(std::abs((solution.elbow-shoulder).Length()-upper)<0.0001f,"IK changed upper-arm length");
        Check(std::abs((solution.wrist-solution.elbow).Length()-lower)<0.0001f,"IK changed forearm length");
    };
    Check(SolveSkeletonTwoBone(shoulder,elbow,wrist,target,1.f,upper,lower,solution),"reachable IK failed");
    Check(!solution.clamped && (solution.wrist-target).Length()<0.001f,"reachable IK missed its target");
    checkLengths();

    Check(SolveSkeletonTwoBone(shoulder,elbow,wrist,{0.8f,0.1f,0},1.f,upper,lower,solution),
        "overextended IK failed");
    Check(solution.clamped && std::abs(solution.wrist.Length()-0.995f*(upper+lower))<0.0001f,
        "overextended IK did not clamp to safe reach");
    checkLengths();

    Check(SolveSkeletonTwoBone(shoulder,elbow,{upper+lower,0,0},{0.22f,0,0},1.f,upper,lower,solution),
        "collinear IK failed");
    Check(std::isfinite(solution.elbow.Length()) && std::isfinite(solution.wrist.Length()),
        "collinear IK produced a non-finite point");
    checkLengths();

    constexpr float weight=0.4f;
    Check(SolveSkeletonTwoBone(shoulder,elbow,wrist,target,weight,upper,lower,solution),"weighted IK failed");
    Check(!solution.clamped && (solution.wrist-(wrist+(target-wrist)*weight)).Length()<0.001f,
        "weighted IK missed the interpolated goal");
    checkLengths();
    const SkeletonQuaternion identity{0,0,0,1},halfTurn{0,0,1,0};
    std::array<SkeletonQuaternion,3> result{};
    const SkeletonIkVector lowerOffset=wrist-elbow;
    Check(SolveSkeletonTwoBoneRotations(solution,elbow-shoulder,lowerOffset,
        {identity,identity,identity},halfTurn,result),"weighted IK rotations failed");
    const auto forearmRotation=MultiplySkeletonRotation(result[0],result[1]);
    const auto actualElbow=shoulder+RotateSkeletonVector(result[0],elbow-shoulder);
    const auto actualWrist=actualElbow+RotateSkeletonVector(forearmRotation,lowerOffset);
    Check((actualWrist-solution.wrist).Length()<0.001f &&
        std::abs((actualElbow-shoulder).Length()-upper)<0.0001f &&
        std::abs((actualWrist-actualElbow).Length()-lower)<0.0001f,
        "IK quaternion writes failed to realize the target at fixed bone lengths");
    const auto actualHand=MultiplySkeletonRotation(forearmRotation,result[2]);
    Check((RotateSkeletonVector(actualHand,{1,0,0})-SkeletonIkVector{-1,0,0}).Length()<0.0001f,
        "IK wrist rotation missed its target");
    const auto blended=RotateSkeletonVector(BlendSkeletonRotation(identity,halfTurn,0.5f),{1,0,0});
    Check((blended-SkeletonIkVector{0,1,0}).Length()<0.0001f,"weighted wrist rotation missed midpoint");

    AnimatedSkeleton::Driven bone;
    bone.rest={0,0.8f,0,0,0,0,1,1,1,1};
    const AnimatedSkeleton::Pose source{0,1,0,0,0,0,1,1,1,1},live{0,1.2f,0,0,0,0,1,2,1,1};
    AnimatedSkeleton::Pose mapped{};
    bone.translation=SkeletonTranslationFor("Root/Bip001_Pelvis");
    bone.translation_ratio=0.8f;
    Check(MapSkeletonPose(source,bone,live,mapped) && std::abs(mapped[1]-0.96f)<0.0001f && mapped[7]==1.f,
        "pelvis did not scale its motion delta and lock scale");
    bone.translation=SkeletonTranslationFor("Root/Bip001_L_Forearm");
    Check(MapSkeletonPose(source,bone,live,mapped) && mapped==bone.rest,"limb did not lock rest translation and scale");
    bone.translation=SkeletonTranslationFor("Root/wep_R");
    bone.uniform_attachment_scale=true;
    Check(MapSkeletonPose(source,bone,live,mapped) && std::abs(mapped[1]-1.f)<0.0001f && mapped[7]==1.f,
        "socket did not retain the translation delta or reject non-uniform scale");
    auto uniform=live;
    uniform[8]=uniform[9]=2.f;
    Check(MapSkeletonPose(source,bone,uniform,mapped) && mapped[7]==2.f && mapped[8]==2.f && mapped[9]==2.f,
        "leaf socket did not retain positive uniform scale");
    Matrix4x4Raw inverse{},socket{};
    inverse.m[1]=-1.f;
    inverse.m[4]=inverse.m[10]=inverse.m[15]=1.f;
    inverse.m[13]=2.f;
    socket.m[12]=2.18f;
    socket.m[13]=0.04f;
    const auto delta=GripTranslation(inverse,socket);
    Check(std::abs(delta[0]-0.04f)<1e-5f && std::abs(delta[1]+0.18f)<1e-5f,
        "grip translation did not use the restored socket frame");
    socket.m[12]=2.f;
    for (float distance:{0.f,0.00001f,0.30f,0.5f,std::numeric_limits<float>::quiet_NaN()}) {
        socket.m[13]=distance;
        Check(GripTranslation(inverse,socket)==std::array<float,3>{},"unsafe grip translation accepted");
    }
    BemPropOffset rule{};
    rule.anchor_path="Root/Bip001_L_Hand/wpn_L_slot_1";
    Check(EarlyWeaponOffset(rule),"left weapon slot missed");
    rule.anchor_path="Root/Bag";
    Check(!EarlyWeaponOffset(rule),"unrelated prop treated as weapon");
    rule.prop_name="wpn_pistol_0013";
    Check(EarlyWeaponOffset(rule),"named weapon missed");
    std::cout<<"PASS BEM 1.6 two-bone IK, reach, collinearity, weighting and retarget modes\n";
}

int main(int argc,char** argv) {
    if(argc==2 && std::string_view(argv[1])=="--skeleton-ik") {SkeletonTwoBoneTests();return 0;}
    if(argc==2 && std::string_view(argv[1])=="--windows-shadows") {WindowsShadowTests();return 0;}
    if(argc==2 && std::string_view(argv[1])=="--material-cache-sync") {MaterialCacheSyncTests();return 0;}
    if(argc==2 && std::string_view(argv[1])=="--retired-resources") {RetiredResourceCleanupTests();return 0;}
    if(argc==2 && std::string_view(argv[1])=="--skin-binding-audit") {SkinBindingAuditTests();return 0;}
    if(argc==4 && std::string_view(argv[1])=="--driver-lifecycle") {DriverLifecycleTests(argv[2],argv[3]);return 0;}
    if(argc==2 && std::string_view(argv[1])=="--aurora-legacy") {AuroraRuntimeTests();return 0;}
    if(argc==2 && std::string_view(argv[1])=="--clone-support") {CloneSupportTests();return 0;}
    if(argc==2 && std::string_view(argv[1])=="--npc-roots") {NpcRootTests();return 0;}
    if(argc==2 && std::string_view(argv[1])=="--instance-lineage") {InstanceLineageTests();return 0;}
    if(argc==4 && std::string_view(argv[1])=="--android-discovery") {AndroidDiscoveryTests(argv[2],argv[3]);AndroidLegacyDiscoveryTests(argv[2]);return 0;}
    if(argc==4 && std::string_view(argv[1])=="--first-enable") {FirstEnableTests(argv[2],argv[3]);return 0;}
    if(argc==3 && std::string_view(argv[1])=="--scene-rebind") {SceneRebindTests(argv[2]);return 0;}
    if(argc==3 && std::string_view(argv[1])=="--resource-types") {ResourceTypeBoundaryTests(argv[2]);return 0;}
    if(argc==2 && std::string_view(argv[1])=="--static-resource") {StaticResourceTests();return 0;}
    if(argc==3 && std::string_view(argv[1])=="--async") {AsyncJobsTests(argv[2]);AsyncGeometryAndFallbackTests(argv[2]);return 0;}
    if(argc==2 && std::string_view(argv[1])=="--geometry") {CpuGeometryTests();return 0;}
    if(argc==3 && std::string_view(argv[1])=="--index32") {
        std::ifstream file(argv[2],std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)),{});
        BemPocData bem;std::string error;
        Check(ParseBem(bytes,bem,error),error.c_str());
        const auto& c=bem.components[0];
        Check(c.info.vertex_count==65538 && c.info.index_element_size==4,"large fixture missing");
        uint32_t last=0;std::memcpy(&last,c.indices.data()+65537*4,4);Check(last==65537,"32-bit index truncated");
        static int format=-1,count=0,uploaded=0;
        g_engine.set_index_buffer_params=[](void*,int32_t n,int32_t f) { count=n;format=f; };
        g_engine.set_index_buffer_data=[](void*,const void*,int32_t,int32_t,int32_t n,int32_t element,int32_t) { Check(element==1,"byte upload changed");uploaded=n; };
        Check(UploadComponentIndices(nullptr,c),"32-bit upload rejected");
        Check(format==1 && count==static_cast<int>(c.info.index_count) && uploaded==static_cast<int>(c.indices.size()),"32-bit upload format/count mismatch");
        BemComponent small;small.info.index_count=3;small.info.index_element_size=2;small.indices.resize(6);
        Check(UploadComponentIndices(nullptr,small) && format==0 && count==3 && uploaded==6,"16-bit upload changed");
        small.indices.pop_back();Check(!UploadComponentIndices(nullptr,small),"malformed upload accepted");
        std::cout<<"PASS: uint32 parser bounds and production index upload; uint16 path preserved\n";return 0;
    }
    if(argc==3 && std::string_view(argv[1])=="--validate-package") {
        BemPocData package; std::string error;
        Check(LoadBem(argv[2],package,error),error.c_str());
        BemPackageInfo info;
        Check(ReadBemPackageInfo(argv[2],info,error),error.c_str());
        Check(package.header.version==info.major && package.major==info.major && package.minor==info.minor &&
              ((info.major==1 && info.minor<=6) || (info.major==2 && !info.minor &&
                package.prefab_plan_json==info.prefab_plan_json)),"package header, plan and metadata disagree");
        for(const auto& c:package.components)
            std::cout<<"C"<<c.info.component_id<<" vertices="<<c.info.vertex_count
                <<" indices="<<c.info.index_count<<" palette="<<c.bones.size()<<" draws="<<c.draws.size()<<'\n';
        std::cout<<"PASS: production parser accepted BEMv"<<info.major<<" package; textures="<<package.textures.size()<<'\n';
        return 0;
    }
    if(argc==3 && std::string_view(argv[1])=="--compare-optimization") {
        // Same package parsed with and without loading_optimization must yield
        // byte-identical components and textures (default appearance).
        BemPocData plain,optimized; std::string e1,e2;
        const bool ok1=LoadBem(argv[2],plain,e1,{},nullptr,false,false);
        const bool ok2=LoadBem(argv[2],optimized,e2,{},nullptr,false,true);
        if(!ok1 || !ok2) { std::cout<<"LOADFAIL plain="<<ok1<<" opt="<<ok2<<" "<<e1<<" | "<<e2<<std::endl; return 2; }
        bool same=plain.components.size()==optimized.components.size() && plain.textures.size()==optimized.textures.size();
        for(size_t i=0;same && i<plain.components.size();++i) {
            const auto& a=plain.components[i]; const auto& b=optimized.components[i];
            same=std::memcmp(&a.info,&b.info,sizeof a.info)==0 && a.streams==b.streams && a.indices==b.indices &&
                a.layout_crc==b.layout_crc && a.bones.size()==b.bones.size() && a.draws.size()==b.draws.size();
            for(size_t d=0;same && d<a.draws.size();++d) same=std::memcmp(&a.draws[d],&b.draws[d],sizeof a.draws[d])==0;
            for(size_t d=0;same && d<a.bones.size();++d) same=std::memcmp(&a.bones[d],&b.bones[d],sizeof a.bones[d])==0;
        }
        for(size_t i=0;same && i<plain.textures.size();++i)
            same=plain.textures[i].name==optimized.textures[i].name && plain.textures[i].data==optimized.textures[i].data;
        std::cout<<(same?"SAME":"DIFF")<<std::endl; return same?0:1;
    }
    if(argc==4 && std::string_view(argv[1])=="--probe-dll") { ProbeDllStartup(argv[2],argv[3]); return 0; }
    if (argc==3 && std::string_view(argv[1])=="--probe") { ProbeTests(argv[2]); return 0; }
    Check(argc>=2,"pass synthetic BEMv1 package path");
    ParserTests(argv[1]); RegistryTests(argv[1]); HotSwitchTests(argv[1]); StaticResourceTests();ResourceTypeBoundaryTests(argv[1]);SceneRebindTests(argv[1]);InstanceLineageTests();DriverLifecycleTests(argv[1]);
    SkinBindingAuditTests();
    std::cout<<"PASS: BEMv1 parser, exact donor identity, material isolation, rollback, ownership, appearance/LOD routing\n";
}
