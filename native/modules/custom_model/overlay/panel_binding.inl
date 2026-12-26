// Included inside the companion's private namespace, beside the GDI bindings.
using Json=Management::Json;
WebPanel panel;
std::string lastPanel,detailSection;
size_t authorRevision=0;
int ReadZoom() {
    const auto value=current.Get("CustomModel","overlay_zoom","");
    int percent=0;
    auto result=std::from_chars(value.data(),value.data()+value.size(),percent);
    return result.ec==std::errc{}&&result.ptr==value.data()+value.size()&&percent>=50&&percent<=150?percent:0;
}
std::string Artwork(const std::filesystem::path& file) {
    std::error_code ec;
    if(file.empty()||!std::filesystem::is_regular_file(file,ec)) return {};
    const auto time=std::filesystem::last_write_time(file,ec).time_since_epoch().count();
    const auto url="https://art.invalid/"+std::to_string(panel.images.size())+"-"+std::to_string(time);
    panel.images.emplace(UI::Wide(url),file);
    return url;
}
std::string Avatar(std::string id){
    if(id=="chr_0002_endminm"||id=="chr_0003_endminf")id="chr_9000_endmin";
    if(id.empty()||id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")!=id.npos)return {};
    static const auto module=[]{
        wchar_t exe[32768]{};GetModuleFileNameW(nullptr,exe,32768);
        return std::filesystem::path(exe).parent_path();
    }();
    static std::map<std::string,std::filesystem::path> files;
    auto& file=files[id];
    if(file.empty())file=BetterEndfieldNext::Resources::CoreFile(module,
        std::string(id.starts_with("wpn_")?"icons/items/":"icons/avatars/")+id+".png");
    return Artwork(file);
}
void Details(Json& item,const Management::Package& p){
    const auto& m=*p.metadata;
    if(!m.error.empty())return;
    item["author"]=m.info.author;
    item["version"]=m.info.version;
    item["targetId"]=m.info.target_id;
    if(p.error.empty()&&!p.NeedsApproval()&&panel.authorSupported&&!AuthorFile(m.path,L"index.html").empty()){
        static unsigned generation=0;
        if(panel.authorBase.empty()||panel.authorPackage!=m.path||authorRevision!=m.revision){
            authorRevision=m.revision;
            panel.authorPackage=m.path;
            panel.authorBase=L"https://author.invalid/"+std::to_wstring(++generation)+L"/";
        }
        item["base"]=NarrowText(panel.authorBase.c_str(),panel.authorBase.size());
    }else panel.authorBase.clear();
    if(!m.info.UsesOptions() && m.manifest.contains("appearances")){
        item["groups"].push_back({{"id",""},{"name",IsEnglish()?"Appearance":"外观"},
            {"value",p.selection.options},{"choices",m.manifest.at("appearances")}});
    }else for(const auto& g:m.groups){
        const auto id=g.at("id").get<std::string>();
        Json group={{"disabled",!Available(p.selection.available_groups,id)},{"id",id},{"name",g.at("name")},{"value",Settings::PairValue(p.selection.options,id)},{"choices",Json::array()}};
        for(const auto& c:g.at("choices")){
            const auto choice=c.at("id").get<std::string>();
            group["choices"].push_back({{"name",c.at("name")},{"id",choice},{"disabled",!Management::CanChoose(p,id,choice)}});
        }
        item["groups"].push_back(std::move(group));
    }
    for(const auto& s:m.parameters){
        const auto id=s.at("id").get<std::string>();
        const auto value=Settings::PairValue(p.selection.parameters_saved,id);
        item["params"].push_back({{"name",s.at("name")},{"id",id},{"min",s.at("min")},{"max",s.at("max")},
            {"step",s.at("step")},{"default",s.at("default")},{"neutral",s.at("neutral")},{"value",value.empty()?s.at("default"):Json(std::stoul(value))},
            {"disabled",!Available(p.selection.available_parameters,id)}});
    }
    for(int i=0;i<VisibleDrivers(p);++i){
        auto& d=shared->drivers[i];
        const auto id=NarrowText(d.id,Protocol::kDriverIdCapacity);
        item["drivers"].push_back({{"name",d.name[0]?NarrowText(d.name,Protocol::kDriverNameCapacity):id},{"id",id},
            {"state",static_cast<int>(d.state)},{"speed",static_cast<int>(d.speed_millis)}});
    }
}
void Publish(){
    const auto status=save_failed||message=="已保存 · 运行时拒绝变更"?StatusText():std::wstring{};
    Json state={{"items",Json::array()},{"message",NarrowText(status.c_str(),status.size())},{"autoStack",library.auto_stack},
        {"zoom",window.zoom},{"en",IsEnglish()},{"failed",save_failed},{"vertex",shared->vertex_upload_mode!=0}};
    panel.images.clear();
    if(!library.Find(detailSection))panel.authorBase.clear();
    for(const auto& p:library.packages){
        const auto& m=*p.metadata;
        const auto& info=m.info;
        const auto dir=AssetsFor(m.path);
        auto image=Artwork(dir/"thumbnail.webp");
        if(image.empty())image=Artwork(dir/"preview.png");
        const auto avatar=Avatar(info.target_id);
        const auto role=TargetName(Management::TargetKey(info));
        Json item={{"name",info.name.empty()?Management::PathUtf8(m.path.stem()):info.name},
            {"role",NarrowText(role.c_str(),role.size())},{"id",p.section},{"enabled",p.enabled},
            {"globalScope",info.HasGlobalScope()},{"review",p.NeedsApproval()},{"revision",std::to_string(m.revision)},
            {"attachment",Management::CanStack(info)&&info.IsPrefabOverlay()},{"paused",p.stack_paused},{"prepare",Management::NeedsLocalPreparation(info)},
            {"invalid",!m.error.empty()},{"error",m.error.empty()?p.error:m.error},
            {"image",image.empty()?avatar:image},{"avatar",avatar},
            {"groups",Json::array()},{"params",Json::array()},{"drivers",Json::array()}};
        if(p.section==detailSection) Details(item,p);
        state["items"].push_back(std::move(item));
    }
    auto json=state.dump(-1,' ',false,Json::error_handler_t::replace);
    if(lastPanel!=json){panel.Send(json);lastPanel=std::move(json);}
}
void AuthorRequest(const Json& request){
    const auto* p=library.Find(detailSection);
    if(!window.visible||!IsWindowVisible(window.handle)||!p||p->NeedsApproval()||p->metadata->revision!=authorRevision||panel.authorBase.empty()||
       p->metadata->path!=panel.authorPackage||UI::Wide(request.value("base",""))!=panel.authorBase)
        throw std::runtime_error("Inactive panel");
    const auto method=request.at("method").get<std::string>();
    const auto& args=request.at("args");
    if(method=="apply"||method=="reset"){
        if(save_failed)throw std::runtime_error("Pending settings error");
        const Action action{method=="reset"?ActionKind::Defaults:ActionKind::Patch,detailSection,{},args.dump()};
        std::string error;
        const bool ok=Settings::Update(ini_path,[&](Settings::Ini& ini){library.Apply(ini,action);},error);
        Refresh();
        if(!ok)throw std::runtime_error("Invalid selection or save failed");
        saved_hash=Protocol::ConfigHash(current_text);
        message=shared->runtime_hot_switch?"已保存 · 等待运行时接收":"已保存 · 重启后生效";
        return;
    }
    for(int i=0;i<VisibleDrivers(*p);++i){
        if(NarrowText(shared->drivers[i].id,Protocol::kDriverIdCapacity)!=args.at("id").get<std::string>())continue;
        if(method=="speed"){
            const auto& speed=args.at("speed");
            if(!speed.is_number_unsigned()||speed<kSpeedMin||speed>kSpeedMax)
                throw std::runtime_error("Invalid speed");
            DriverSpeed(i,speed.get<uint32_t>());
        }else if(method=="play")SetDriverState(i,1);
        else if(method=="stop")SetDriverState(i,0);
        else if(method=="pause"&&shared->drivers[i].state==1)SetDriverState(i,2);
        else throw std::runtime_error("Invalid driver command");
        return;
    }
    throw std::runtime_error("Unknown driver");
}
void DispatchPanel(const wchar_t* raw){
    const auto r=Json::parse(NarrowText(raw,wcslen(raw)));
    const auto cmd=r.value("cmd",""),id=r.value("id",""),key=r.value("key",""),value=r.value("value","");
    if(cmd=="ready"){
        window.requestedZoom=ReadZoom();
        window.Follow();
        lastPanel.clear();
        Publish();
        return;
    }
    if(cmd=="rendered"){panel.Rendered();return;}
    if(cmd=="renderFailed"&&!panel.Ready()){panel.Fail("render first state",E_FAIL);return;}
    if(!panel.Ready())return;
    if(cmd=="sdk"){
        Json reply={{"type","reply"},{"seq",r.at("seq")},{"base",r.at("base")}};
        try{AuthorRequest(r);}catch(const std::exception& e){reply["error"]=e.what();}
        Publish();
        panel.Send(reply.dump());
        return;
    }
    if(cmd=="drag"){window.DragWeb();return;}
    else if(cmd=="close"){SetVisible(false);return;}
    else if(cmd=="zoom"){
        const int percent=value=="auto"?0:std::clamp(std::stoi(value),50,150);
        window.requestedZoom=percent;
        std::string error;
        if(!Settings::Update(ini_path,[&](Settings::Ini& ini){
            ini.Set("CustomModel","overlay_zoom",std::to_string(percent));
        },error))message=error;
        window.Follow();
    }else if(cmd=="detail"){
        panel.authorBase.clear();
        detailSection=id;
        lastPanel.clear();
    }
    else if(cmd=="retry")SavePending();
    else if(cmd=="undo"){save_failed=false;pending.reset();Refresh();message="未保存的修改已撤销";}
    else if(cmd=="all")Save({ActionKind::DisableAll,{},{},{}});
    else if(cmd=="autoStack")Save({ActionKind::AutoStack,{},{},value});
    else if(const auto* p=library.Find(id)){
        if(cmd=="approve"&&id==detailSection&&window.visible&&IsWindowVisible(window.handle)){
            if(library.Approve(id,value)&&key=="enable")Save({ActionKind::Enable,id,{},{}});
        }
        else if(cmd=="disable")Save({ActionKind::Disable,id,{},{}});
        else if(p->NeedsApproval())return;
        else if(cmd=="enable")Save({ActionKind::Enable,id,{},{}});
        else if(id!=detailSection)return;
        else if(cmd=="defaults")Save({ActionKind::Defaults,id,{},{}});
        else if(cmd=="param"&&Available(p->selection.available_parameters,key))Save({ActionKind::Parameter,id,key,value});
        else if(cmd=="choice")Save({p->metadata->info.UsesOptions()?ActionKind::Option:ActionKind::Appearance,id,key,value});
        else if(cmd=="vertex"&&VisibleDrivers(*p)){
            InterlockedExchange(&shared->vertex_upload_mode,shared->vertex_upload_mode?0:1);
            InterlockedIncrement(&shared->vertex_upload_revision);
        }else if(cmd=="driver"||cmd=="speed"){
            for(int i=0;i<VisibleDrivers(*p);++i){
                if(NarrowText(shared->drivers[i].id,Protocol::kDriverIdCapacity)!=key)continue;
                if(cmd=="driver")SetDriverState(i,std::clamp(std::stoi(value),0,2));
                else DriverSpeed(i,std::clamp<uint32_t>(std::stoul(value),kSpeedMin,kSpeedMax));
                break;
            }
        }
    }
    Publish();
}
