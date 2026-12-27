// Included in LocalScene. Never modify a donor, an unselected slot, or a
// game-owned shared material. Copy values first and retain only real assets.
void* MaterialRenderer(void* tr,const Json& item,const char* fallback) {
    const auto kind=Text(item,"component",fallback);
    if (auto* type=RendererType(kind)) return Component(tr,type);
    if (kind=="TrailRenderer" || kind=="ParticleSystemRenderer") return Component(tr,VisualType(kind));
    return nullptr;
}

std::optional<int> Slot(const Json& item,int fallback) {
    const auto at=item.find("slot");
    if (at==item.end()) return fallback;
    if (!at->is_number_integer() || *at<0 || *at>INT32_MAX) return {};
    return at->get<int>();
}

void* FindMaterial(void* model,const Json& profile) {
    const auto name=Text(profile,"name");
    const auto path=Text(profile,"path");
    const auto slot=Slot(profile,-1);
    if (!slot) return nullptr;
    void* result=nullptr;
    const auto collect=[&](void* renderer) {
        if (!renderer) return true;
        auto* list=Invoke(Contract("renderer.get_shared_materials"),renderer,nullptr);
        for (int i=0,n=ArrayLength(list);i<n;++i) {
            if (*slot>=0 && i!=*slot) continue;
            auto* material=ArrayValue(list,i);
            if (!material || (!name.empty() && ObjectName(material)!=name)) continue;
            if (result && result!=material) return false;
            result=material;
        }
        return true;
    };
    if (!path.empty()) {
        const auto* paths=PrefabSources::Index(model);
        if (!paths) return nullptr;
        auto* tr=Lookup(*paths,Relative(path,ObjectName(model)));
        if (!collect(MaterialRenderer(tr,profile,"Renderer"))) return nullptr;
    } else {
        if (name.empty()) return nullptr;
        bool inactive=true;void* args[]{ModelRendererType(),&inactive};
        auto* all=Invoke(Contract("game_object.renderers"),model,args);
        for (int i=0,n=ArrayLength(all);i<n;++i) if (!collect(ArrayValue(all,i))) return nullptr;
    }
    return result;
}

bool HasProperty(void* mat,void* key,const char* method,bool fallback=false) {
    uint8_t value=0;void* args[]{key};
    return InvokeValue(Contract(method),mat,args,value)?value!=0:fallback;
}
// Mobile players can strip the string overload while retaining the same
// property by ID. Use Unity's own PropertyToID on the current client.
template<class T>
bool ReadValue(void* src,void* key,const char* byName,const char* byId,T& output) {
    int32_t id=0;
    void* args[]{key};void* ids[]{&id};
    return InvokeValue(Contract(byName),src,args,output) ||
        (InvokeValue(Contract("cache.property_id"),nullptr,args,id) &&
         InvokeValue(Contract(byId),src,ids,output));
}
size_t BorrowMaterial(void* src,void* dst,const Json& profile,Json& values,bool& textured) {
    size_t count=0;
    const auto read=[&](const std::string& property,std::string_view requested) {
        if (property.empty()) return;
        auto* key=NewString(property.c_str());
        if (!key || !HasProperty(src,key,"prefab.material_has",true) ||
            !HasProperty(dst,key,"prefab.material_has",true)) return;
        if (requested=="float" || (requested.empty() && HasProperty(src,key,"prefab.material_float"))) {
            float value=0;
            if (ReadValue(src,key,"prefab.read_float","cache.get_float",value) && std::isfinite(value)) {
                values["floats"][property]=value;++count;
            }
        } else if (requested=="color" || (requested.empty() && HasProperty(src,key,"prefab.material_color"))) {
            Float4 color{};
            if (ReadValue(src,key,"prefab.read_color","cache.get_color",color)) {
                values["colors"][property]={color.x,color.y,color.z,color.w};++count;
            }
        }
    };
    if (auto props=profile.find("properties");props!=profile.end()) {
        if (props->is_array()) {
            for (const auto& p:*props) if (p.is_string()) read(p.get<std::string>(),{});
        } else if (props->is_object()) {
            for (const auto& [name,kind]:props->items()) if (kind.is_string()) read(name,kind.get<std::string>());
        }
    }
    if (auto textures=profile.find("textures");textures!=profile.end()) {
        for (const auto& [name,p]:textures->items()) {
            if (!p.is_string() || (!textures->is_object() && !textures->is_array())) continue;
            const auto& from=p.get_ref<const std::string&>();
            const auto& to=textures->is_array()?from:name;
            if (from.empty() || to.empty()) continue;
            void* key=NewString(from.c_str());
            void* output=from==to?key:NewString(to.c_str());
            if (!key || !output || !HasProperty(src,key,"prefab.material_has",true) ||
                !HasProperty(dst,output,"prefab.material_has",true)) continue;
            void* get[]{key};auto* tex=Invoke(Contract("prefab.read_texture"),src,get,false);
            int32_t id=0;void* ids[]{&id};
            if (!tex && InvokeValue(Contract("cache.property_id"),nullptr,get,id))
                tex=Invoke(Contract("material.get_texture_by_id"),src,ids,false);
            if (!tex || !IsNativeObjectAlive(tex)) continue;
            void* set[]{output,tex};void* prop[]{output};void* byId[]{&id,tex};
            if (InvokeVoid(Contract("prefab.write_texture"),dst,set) ||
                (InvokeValue(Contract("cache.property_id"),nullptr,prop,id) &&
                 InvokeVoid(Contract("material.set_texture_by_id"),dst,byId))) {++count;textured=true;}
        }
    }
    return count;
}

BemMaterialOverrides Overrides(const Json& values) {
    BemMaterialOverrides result;
    for (const auto& [group,table]:values.items()) {
        if (group=="render_queue" && table.is_number_integer() && table>=INT32_MIN && table<=INT32_MAX)
            result.render_queue=table.get<int32_t>();
        if (table.is_array() && (group=="enable_keywords" || group=="disable_keywords")) {
            auto& out=group=="enable_keywords"?result.enable_keywords:result.disable_keywords;
            for (const auto& keyword:table) if (keyword.is_string() && !keyword.get_ref<const std::string&>().empty())
                out.push_back(keyword.get<std::string>());
        }
        if (!table.is_object()) continue;
        for (const auto& [name,item]:table.items()) {
            if (name.empty()) continue;
            if (group=="floats" && item.is_number()) {
                float v=item.get<float>();
                if (std::isfinite(v)) result.floats.emplace_back(name,v);
            } else if (group=="colors" || group=="vectors") {
                if (auto v=Vector<4>(table,name.c_str())) (group=="colors"?result.colors:result.vectors).emplace_back(name,*v);
            } else if (group=="shader_passes" && item.is_boolean()) {
                result.shader_passes.emplace_back(name,item.get<bool>());
            }
        }
    }
    return result;
}

void UpdateMaterialTarget(void* model,void* renderer,int slot,void* material,const BemMaterialOverrides& edits) {
    // Geometry is bound before operations. Its clone lineage and 1.5 driver
    // restore values must point to the new copy as well.
    for (auto& record:g_completed) if (record.private_prefab && record.root.Is(model)) {
        for (auto& binding:record.bindings) {
            if (!binding.renderer.Is(renderer) || size_t(slot)>=binding.materials.size()) continue;
            if (!binding.materials[slot].Set(material)) continue;
            binding.generated_materials=true;
            if (binding.material_overrides.size()<=size_t(slot)) binding.material_overrides.resize(slot+1);
            auto& out=binding.material_overrides[slot];
            const auto merge=[](auto& table,const auto& changes) {
                for (const auto& [key,value]:changes) {
                    std::erase_if(table,[&](const auto& pair){return pair.first==key;});
                    table.emplace_back(key,value);
                }
            };
            merge(out.floats,edits.floats);merge(out.colors,edits.colors);merge(out.vectors,edits.vectors);
            merge(out.shader_passes,edits.shader_passes);
            if (edits.render_queue) out.render_queue=edits.render_queue;
            for (const auto& name:edits.disable_keywords) {
                std::erase(out.enable_keywords,name);
                out.disable_keywords.push_back(name);
            }
            for (const auto& name:edits.enable_keywords) {
                std::erase(out.disable_keywords,name);
                out.enable_keywords.push_back(name);
            }
        }
    }
}

bool Material(const Plan& plan,void* model,void* tr,const Json& op,Result& result) {
    auto* renderer=MaterialRenderer(tr,op,"SkinnedMeshRenderer");
    const auto selected=Slot(op,0);
    if (!renderer || !selected) return false;
    const int slot=*selected;
    auto* array=Invoke(Contract("renderer.get_shared_materials"),renderer,nullptr);
    if (slot<0 || slot>=ArrayLength(array)) return false;
    auto* src=ArrayValue(array,slot);
    if (!src || !IsNativeObjectAlive(src)) return false;
    ConstructionScope scope;
    auto* copy=NewAsset(g_material_class.class_info);
    if (!copy || !Write(copy,"material.copy",src)) return false;
    Json values=Json::object();
    bool textured=false;
    void* donor=nullptr;
    const auto id=Text(op,"profile");
    if (!id.empty()) {
        size_t borrowed=0;
        if (const auto* spec=plan.Source(id,"native-material")) try {
            donor=PrefabSources::Get(Text(*spec,"source"),Text(*spec,"resource","world"));
            if (auto* source=donor?FindMaterial(donor,*spec):nullptr)
                borrowed=BorrowMaterial(source,copy,*spec,values,textured);
        } catch (const std::exception&) {}
        if (borrowed) ++result.profiles;
        else Log("BEM native material profile unavailable profile="+id);
    }
    if (op.contains("values") && op["values"].is_object()) {
        for (const auto& [group,items]:op["values"].items()) {
            if (items.is_object() && values.contains(group)) values[group].update(items);
            else values[group]=items;
        }
    }
    auto edits=Overrides(values);
    size_t applied=0;
    if (!edits.empty()) ApplyMaterialOverrides(copy,edits,g_registry.skip_validation,&applied);
    if (!applied && !textured) return false;
    if (applied!=OverridePropertyCount(edits))
        Log("BEM material partial path="+Text(op,"path")+" applied="+std::to_string(applied)+
            "/"+std::to_string(OverridePropertyCount(edits)));
    auto* newSlots=Invoke(Contract("array.clone"),array,nullptr);
    int index=slot;void* replace[]{copy,&index};
    if (!newSlots || !InvokeVoid(Contract("array.set_value"),newSlots,replace)) return false;
    if (!Write(renderer,"renderer.set_shared_materials",newSlots)) return false;
    scope.published=true;
    if (textured) PrefabSources::Retain(donor);
    UpdateMaterialTarget(model,renderer,slot,copy,edits);
    return true;
}
