// Uses the same fake IL2CPP host as the scene tests. No process/game hooks.
void BattleTests(BE_HostApiV1& shared) {
    namespace B=LivePrefab::Battle;
    auto host=shared;
    const auto previousHost=g_host;
    const auto previousThread=g_pump_thread.exchange(GetCurrentThreadId());
    const auto previousClass=B::battleClass;
    const auto previousId=B::templateId;
    const bool previousEnabled=B::enabled.load();
    int token=0;
    B::battleClass.class_info=&token;B::templateId.field_info=&token;
    host.field_get_value_object=[](void*,const void* field,void* object)->void* {
        Check(field==B::templateId.field_info,"unexpected effect template metadata");
        return static_cast<Fake*>(object)->mesh;
    };
    host.runtime_invoke=[](void* ctx,const void* method,void* self,void** args,void** error)->void* {
        auto* node=static_cast<Fake*>(self);
        if (method==Contract("battle.uid") || method==Contract("entity.uid")) return Scalar(node->scalar);
        if (method==Contract("battle.pooled")) return Scalar(!node->active_self);
        if (method==Contract("battle.recycled")) return Scalar(0);
        if (method==Contract("battle.valid") || method==Contract("entity.is_valid")) return Scalar(node->alive);
        if (method==Contract("battle.object")) return node->game_object;
        if (method==Contract("battle.caster") || method==Contract("battle.entity")) return node->parent;
        if (method==Contract("battle.target")) return node->filter;
        if (method==Contract("battle.template") || method==Contract("battle.name")) return self;
        return InvokeFake(ctx,method,self,args,error);
    };
    g_host=&host;
    auto plan=std::make_shared<LivePrefab::ScenePlan>();plan->has_battle=true;
    const std::string name="p_test_battle";
    Check(LivePrefab::plans.emplace(name,plan).second,"duplicate battle fixture");
    auto* root=GameObject("P_test_battle(Clone)");
    auto* caster=Make("display label");caster->scalar=1;caster->mesh=Make("chr_a");
    auto* target=Make("enemy display label");target->scalar=2;
    {
        ConstructionScope scope;
        uint32_t uid=0;std::string id;
        B::Actor(target,uid,id);
        Check(uid==2 && id.empty(),"display name was used as an unverified template ID");
        target->mesh=Make("enemy_b");
        B::Actor(target,uid,id);
        Check(uid==2 && id=="enemy_b","late template ID was not recovered for the same entity");
    }
    auto* ability=Make("ability");ability->parent=target;
    auto effect=[&](unsigned uid) {
        auto* item=Make(name);item->runtime_class=&token;item->game_object=root;
        item->scalar=uid;item->parent=caster;item->filter=ability;return item;
    };
    auto* a=effect(12);auto* b=effect(13);
    auto* other=effect(14);other->game_object=GameObject("unrelated(Clone)");
    std::vector<B::Identity> messages;
    const auto tick=[&] {
        ConstructionScope scope;
        B::Dispatch([&](void* object,const std::string& key,const B::Identity& value) {
            Check(root==object && name==key,"an unrelated effect inherited a battle rule");
            messages.push_back(value);
        });
    };
    B::Enable(true);B::Note(a,true);B::Note(other,true);
    g_pump_thread=0;B::Pump();
    Check(B::pending.load() && B::active.empty(),"worker consumed battle events outside the model pump");
    g_pump_thread=GetCurrentThreadId();tick();tick();
    Check(messages.size()==1 && messages.back()==B::Identity{12,1,2,"chr_a","enemy_b"} &&
          B::active.size()==1 && !StrongHandlesTo(a) && !StrongHandlesTo(root),
          "battle source, target or weak ownership was lost");
    ability->parent=nullptr;tick();
    Check(messages.size()==2 && messages.back().caster=="chr_a" && !messages.back().target_uid &&
          messages.back().target.empty(),"follow target was not cleared independently");
    ability->parent=target;B::Note(b,true);tick();B::Note(a,false);tick();
    Check(messages.size()==3 && messages.back().uid==13 && B::active.size()==1,
          "a late pool return stopped a new effect on the same root");
    b->active_self=false;tick();
    Check(messages.size()==4 && !messages.back().uid && B::active.empty(),"pooled effect remained owned");
    b->active_self=true;b->scalar=15;B::Note(b,true);tick();B::Note(b,false);tick();
    Check(messages.size()==6 && messages[4].uid==15 && !messages.back().uid,"ClearData missed a reused effect");
    B::Note(a,true);tick();B::Note(b,true);
    g_pump_thread=0;B::Enable(false);const auto calls=fake_runtime_calls;B::Pump();
    B::Note(a,true);B::Pump();
    Check(calls==fake_runtime_calls && tracked_handles.empty() && !roots && !B::pending.load() &&
          B::incoming.empty() && B::active.empty() && B::owners.empty(),
          "off-thread battle stop invoked Unity or left queued work");
    LivePrefab::plans.erase(name);
    B::battleClass=previousClass;B::templateId=previousId;B::Enable(previousEnabled);
    g_pump_thread=previousThread;g_host=previousHost;
}
