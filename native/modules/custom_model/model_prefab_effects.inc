// Included in LivePrefab. Per-instance events use renderer property blocks,
// not Material.Set* on a shared source. Snapshot the slot once and fetch its
// current block before each edit, preserving other live property values.
BE_ResolvedClassV1 trail_class{},cloth_class{},block_class{};
void* ClassType(BE_ResolvedClassV1& result,const char* name,bool cloth=false) {
    if (!result.type_object && g_host && g_host->resolve_class)
        g_host->resolve_class(g_host->context,cloth?"BeyondDynamicBone.dll":"UnityEngine.CoreModule.dll",
            cloth?"BeyondDynamicBone":"UnityEngine",name,&result);
    return result.type_object;
}

struct SlotBlock {
    WeakObject renderer,material;
    int32_t slot=0;
    StrongReference original,working;
    bool empty=true,owned=false;
    struct Written {Field value{};bool color=false;};
    std::unordered_map<int32_t,Written> last;

    static void* NewBlock() {
        const auto* type=ClassType(block_class,"MaterialPropertyBlock")?block_class.class_info:nullptr;
        if (!type || !g_host->object_new) return nullptr;
        auto* block=RootTemporary(g_host->object_new(g_host->context,type));
        return block && InvokeVoid(Contract("prefab.block_create"),block,nullptr)?block:nullptr;
    }
    bool Access(void* target,void* block,bool write) {
        void* args[]{block,&slot};
        return InvokeVoid(Contract(write?"prefab.block_write":"prefab.block_read"),target,args);
    }
    bool Capture(void* target) {
        if (!original.handle) {
            auto* snapshot=NewBlock();
            if (!snapshot || !original.Set(snapshot)) return false;
        }
        void* block=original.Get();
        uint8_t value=0;
        if (!block || !Access(target,block,false) ||
            !InvokeValue(Contract("prefab.block_empty"),block,nullptr,value)) return false;
        empty=value!=0;
        last.clear();owned=false;
        return true;
    }
    static bool Value(void* block,int32_t id,bool color,Field& value) {
        void* args[]{&id};
        return color?InvokeValue(Contract("prefab.block_get_vector"),block,args,value):
                     InvokeValue(Contract("prefab.block_get_float"),block,args,value[0]);
    }
    bool Unchanged(void* block) const {
        for (const auto& [id,write]:last) {
            Field now{};
            if (Value(block,id,write.color,now) && now!=write.value) return false;
        }
        return true;
    }
    bool Set(void* target,const Action& action) {
        if (!working.handle) {
            auto* value=NewBlock();
            if (!value || !working.Set(value)) return false;
        }
        auto* block=working.Get();
        if (!block || !Access(target,block,false)) return false;
        if ((!owned || !Unchanged(block)) && !Capture(target)) return false;
        if (!owned && empty) {
            // A newly introduced per-slot block shadows the renderer-wide
            // one. Preserve the inherited overrides for this slot.
            void* args[]{block};
            InvokeVoid(Contract("prefab.block_global"),target,args);
        }
        int32_t id=0;void* key[]{NewString(action.property.c_str())};
        if (!key[0] || !InvokeValue(Contract("cache.property_id"),nullptr,key,id)) return false;
        const bool color=action.color.has_value();
        auto value=action.color.value_or(Field{action.scalar.value_or(0.f)});
        void* set[]{&id,value.data()};
        if (!InvokeVoid(Contract(color?"prefab.block_color":"prefab.block_float"),block,set) ||
            !Access(target,block,true)) return false;
        // SetColor can store linearized channels. Compare the native value.
        Value(block,id,color,value);
        last[id]={value,color};
        owned=true;
        return true;
    }
    void Restore() {
        auto* target=renderer.Get();
        auto* block=working.Get();
        if (!owned || !target || !block) return;
        auto* list=Invoke(Contract("renderer.get_shared_materials"),target,nullptr,false);
        if (slot>=ArrayLength(list) || !material.Is(ArrayValue(list,slot))) return;
        if (Access(target,block,false) && Unchanged(block)) Access(target,empty?nullptr:original.Get(),true);
    }
};

bool ApplyProperty(std::vector<SlotBlock>& blocks,void* tr,const Action& action) {
    void* args[]{ModelRendererType()};
    auto* renderer=args[0]?Invoke(Contract("component.get_component"),tr,args,false):nullptr;
    if (!renderer) return false;
    auto* list=Invoke(Contract("renderer.get_shared_materials"),renderer,nullptr,false);
    if (action.slot<0 || action.slot>=ArrayLength(list)) return false;
    auto* material=ArrayValue(list,action.slot);
    if (!material) return false;
    auto at=std::find_if(blocks.begin(),blocks.end(),[&](const auto& e) {
        return e.slot==action.slot && e.renderer.Is(renderer);
    });
    if (at==blocks.end() || !at->material.Is(material)) {
        SlotBlock entry;
        if (!entry.renderer.Set(renderer) || !entry.material.Set(material)) return false;
        entry.slot=action.slot;
        if (at!=blocks.end()) *at=std::move(entry);
        else {blocks.emplace_back(std::move(entry));at=std::prev(blocks.end());}
    }
    return at->Set(renderer,action);
}
