#include "../../../shared/game_resources.h"
#include "win32_overlay_window.h"
#include "model_library.h"
#include "../runtime_ini_win32.h"
#include "../model_overlay_protocol.h"
#include "../model_overlay_hotkey.h"
#include <shellapi.h>
#include <optional>
#include <fstream>
#include <iomanip>
#ifdef BE_MODEL_WEBVIEW
#include "web_panel.h"
#endif

namespace BetterEndfieldNext::CustomModel::ModelOverlay {
namespace {
namespace UI=Win32Overlay;
namespace Management=ModelManagement;
namespace Protocol=OverlayProtocol;
using namespace Gdiplus;
using Management::Action;
using Management::ActionKind;
UI::Window window;
Management::Library library;
std::filesystem::path ini_path;
HANDLE game_process=nullptr,mapping=nullptr,single_instance=nullptr;
Protocol::Shared* shared=nullptr;
Settings::Ini current;
std::string current_text,filter,message;
std::set<std::string> expanded,expanded_groups;
bool filter_open=false,key_down=false,save_failed=false;
int binding=VK_OEM_PLUS;
// Section 13 driver hotkeys, configured by the manager GUI and executed here.
// One entry per bound driver of the package whose drivers are live; `held` is
// the previous key state so a binding fires on the press edge only.
struct DriverHotkey { std::string id; int key=0; bool held=false; };
std::vector<DriverHotkey> driver_hotkeys;
std::string driver_hotkeys_source;
float scroll=0,content_height=0;
ULONGLONG last_scan=0,last_save=0;
std::optional<Action> pending;
uint64_t saved_hash=0;
std::filesystem::file_time_type observed_mtime{};
uintmax_t observed_size=0;
bool observed_ini=false;
struct Control {
    RectF rect;
    bool enabled=true;
    std::function<void()> click;
    std::optional<Action> slider;
    // >= 0 marks a section 13 speed slider: it edits the shared driver block
    // instead of runtime.ini, so releasing it must not queue an ini save.
    int driver=-1;
    uint32_t min=0,max=1000,step=1;
};
std::vector<Control> controls;
std::optional<Control> pressed,drag_slider;
constexpr float kContentTop=136;
const Color accent(255,67,201,255),text(255,241,244,249),disabled(150,140,148,162);

bool IsEnglish() {
    static ULONGLONG last=0;static bool english=false;
    const auto now=GetTickCount64();if(last&&now-last<3000) return english;last=now;
    const auto profile=library.root.parent_path().parent_path()/L"BetterEndfieldNext.ini";
    wchar_t language[64]{};
    GetPrivateProfileStringW(L"Launcher",L"Language",L"",language,64,profile.c_str());
    english=language[0]?(_wcsicmp(language,L"en")==0||_wcsicmp(language,L"en-US")==0||
        _wcsicmp(language,L"en_US")==0||_wcsicmp(language,L"English")==0):
        PRIMARYLANGID(GetUserDefaultUILanguage())!=LANG_CHINESE;
    return english;
}
const wchar_t* T(const wchar_t* zh,const wchar_t* en) {return IsEnglish()?en:zh;}
const std::filesystem::path& ModuleDirectory() {
    static const auto directory=[] {
        wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);
        return std::filesystem::path(executable).parent_path();
    }();
    return directory;
}
std::wstring CharacterName(const std::string& id) {
    static std::map<std::string,std::string> chinese,english;
    static bool loaded=false;
    if(!loaded) {
        loaded=true;
        for(const auto& [filename,target]:std::initializer_list<std::pair<const wchar_t*,std::map<std::string,std::string>*>>{
                {L"model/character-names.json",&chinese},{L"model/character-names-en.json",&english}}) {
            try {
                const auto names=Management::Json::parse(Settings::ReadFile(BetterEndfieldNext::Resources::CoreFile(ModuleDirectory(),std::filesystem::path(filename).string())));
                if(names.is_object()) for(const auto& [key,value]:names.items())
                    if(value.is_string()) target->emplace(key,value.get<std::string>());
            } catch(const std::exception&) { }
        }
    }
    const auto& names=IsEnglish()?english:chinese;
    const auto found=names.find(id);return UI::Wide(found==names.end()?id:found->second);
}
std::wstring TargetName(const std::string& key) {
    const auto split=key.find(':');const auto id=split==key.npos?key:key.substr(split+1);
    if(key.starts_with("weapon:")) {
        static const auto weapons=[] {
            std::ifstream input(BetterEndfieldNext::Resources::CoreFile(ModuleDirectory(),"combat/combat-dictionary.json"));
            return Management::WeaponNames(input);
        }();
        return UI::Wide(weapons.Label(id,IsEnglish()));
    }
    if(key.starts_with("character:"))return CharacterName(id);
    return UI::Wide(key);
}
std::wstring StatusText() {
    if(IsEnglish()) {
        static const std::map<std::string,std::string> labels{
            {"已保存 · 等待运行时接收","Saved · pending runtime"},{"已保存 · 重启后生效","Saved · restart required"},
            {"未保存的修改已撤销","Unsaved changes discarded"},{"已保存 · 运行时已接收","Saved · accepted by runtime"},
            {"已保存 · 运行时拒绝变更","Saved · rejected by runtime"}};
        const auto found=labels.find(message);if(found!=labels.end()) return UI::Wide(found->second);
    }
    return UI::Wide(message);
}

void Refresh(bool force=true) {
    std::error_code te,se;
    const auto mtime=std::filesystem::last_write_time(ini_path,te);
    const auto size=std::filesystem::file_size(ini_path,se);
    if(force||!observed_ini||mtime!=observed_mtime||size!=observed_size) {
        const auto source=Settings::ReadLocked(ini_path);Settings::Ini latest(source);
        const int hotkey=ParseModelOverlayHotkey(latest.Get("CustomModel","overlay_hotkey","PLUS"));
        current=std::move(latest);current_text=source;binding=hotkey;
        observed_ini=true;observed_mtime=mtime;observed_size=size;
    }
    library.Refresh(current); // package cache uses mtime/size, including failed reads
}
bool SavePending() {
    if(!pending) return true;
    const auto action=*pending;std::string error;
    const bool ok=Settings::Update(ini_path,[&](Settings::Ini& ini){library.Apply(ini,action);},error);
    last_save=GetTickCount64();
    if(!ok) {save_failed=true;message=error;return false;}
    pending.reset();save_failed=false;Refresh();saved_hash=Protocol::ConfigHash(current_text);
    message=shared->runtime_hot_switch?"已保存 · 等待运行时接收":"已保存 · 重启后生效";
    return true;
}
void Save(Action action) {
    if(save_failed) return;
    pending=std::move(action);SavePending();
}
void SetVisible(bool visible) {
    std::string error;
    if(!Settings::Update(ini_path,[&](Settings::Ini& ini){ini.Set("CustomModel","overlay_visible",visible?"true":"false");},error)) {
        message=error;return;
    }
    Refresh();window.visible=visible;
}
bool Available(const std::vector<std::string>& values,const std::string& id) {
    return std::find(values.begin(),values.end(),id)!=values.end();
}
void Button(Graphics& g,const std::wstring& label,const RectF& rect,std::function<void()> click,
    bool selected=false,bool enabled=true,bool content=false) {
    const bool in_view=!content||(rect.Y>=kContentTop&&rect.GetBottom()<=window.height-48);
    GraphicsPath shape;UI::Rounded(shape,rect,6);
    SolidBrush brush(selected?Color(95,67,201,255):Color(80,55,62,76));g.FillPath(&brush,&shape);
    UI::Label(g,label,{rect.X+8,rect.Y,rect.Width-16,rect.Height},enabled?(selected?accent:text):disabled,14,selected);
    if(in_view) controls.push_back({rect,enabled,std::move(click)});
}
// ---- Section 13 driver panel ----
// Only one driver set is live at a time, so the controls attach to the package
// whose path the module published. A stale path simply hides the section.
constexpr uint32_t kSpeedMin=250,kSpeedMax=4000,kSpeedStep=50;
std::wstring FileName(const wchar_t* path) {
    const wchar_t* slash=wcsrchr(path,L'\\');
    if(!slash) slash=wcsrchr(path,L'/');
    return slash?slash+1:path;
}
// Four-state write. 0 stopped, 1 playing, 2 paused, 3 finished; the module
// owns the transition into 3, the companion only ever sends 0..2.
void SetDriverState(size_t index,LONG state);
std::string NarrowText(const wchar_t* source,size_t capacity);

// Four-state write. 0 stopped, 1 playing, 2 paused, 3 finished; the module
// owns the transition into 3, the companion only ever sends 0..2.
void SetDriverState(size_t index,LONG state) {
    if(index>=Protocol::kDriverCapacity) return;
    InterlockedExchange(&shared->drivers[index].state,state);
    InterlockedIncrement(&shared->driver_control_revision);
}

std::string NarrowText(const wchar_t* source,size_t capacity) {
    if(!source||!*source) return {};
    // The shared block is fixed width; never read past the field even if the
    // writer forgot to terminate it.
    size_t length=0;
    while(length<capacity&&source[length]) ++length;
    if(!length) return {};
    const int size=WideCharToMultiByte(CP_UTF8,0,source,static_cast<int>(length),nullptr,0,nullptr,nullptr);
    if(size<=0) return {};
    std::string out(static_cast<size_t>(size),'\0');
    WideCharToMultiByte(CP_UTF8,0,source,static_cast<int>(length),out.data(),size,nullptr,nullptr);
    return out;
}
// The module publishes the path of the package whose drivers are live. The
// registry may hold the same file under a relative or differently normalised
// path, so the file name is accepted as well: only one driver set is live at a
// time, so it cannot be ambiguous.
bool OwnsDrivers(const Management::Package& package) {
    if(!shared->driver_package[0]) return false;
    const auto owner=UI::Wide(Management::PathUtf8(package.metadata->path));
    return _wcsicmp(shared->driver_package,owner.c_str())==0 ||
       _wcsicmp(FileName(shared->driver_package).c_str(),FileName(owner.c_str()).c_str())==0;
}
int VisibleDrivers(const Management::Package& package) {
    if(!OwnsDrivers(package)) return 0;
    return static_cast<int>(std::clamp<LONG>(
        InterlockedCompareExchange(&shared->driver_count,0,0),0,
        static_cast<LONG>(Protocol::kDriverCapacity)));
}
// Reads `driver_hotkeys` from the section that owns the live driver set.
// Parsing happens only when the text changes: this runs from the UI timer.
void RefreshDriverHotkeys(const Management::Package& package) {
    const std::string& source=package.section;
    const auto raw=current.Get(source,"driver_hotkeys");
    if(source+"\n"+raw==driver_hotkeys_source) return;
    driver_hotkeys_source=source+"\n"+raw;
    driver_hotkeys.clear();
    // Only ids the live package actually publishes can be bound, which is what
    // keeps a stale key from silently targeting a different package later.
    const int count=VisibleDrivers(package);
    std::vector<std::string> known;
    for(int i=0;i<count;++i) {
        const auto id=NarrowText(shared->drivers[i].id,Protocol::kDriverIdCapacity);
        if(!id.empty()) known.push_back(id);
    }
    std::string rem=raw;
    while(!rem.empty()) {
        const auto amp=rem.find('&');
        const auto pair=rem.substr(0,amp);
        const auto colon=pair.find(':');
        if(colon!=std::string::npos) {
            const auto id=pair.substr(0,colon);
            auto keys=pair.substr(colon+1);
            // An empty value is the documented "unbound" form.
            if(!keys.empty()&&keys!="NONE"&&std::find(known.begin(),known.end(),id)!=known.end()) {
                int parsed=-1;
                try {parsed=Input::ParseKey(keys,-1);} catch(...) {parsed=-1;}
                if(parsed>0) driver_hotkeys.push_back(DriverHotkey{id,parsed,false});
            }
        }
        rem=(amp==std::string::npos)?std::string{}:rem.substr(amp+1);
    }
}

// Start/stop toggle only: a hotkey never pauses, which is why the four-state
// value collapses to two here.
// Looks up the package whose drivers are live and refreshes the key table.
// Called from the UI timer, not from painting: a hidden panel must still honour
// its hotkeys.
void RefreshDriverHotkeysFromLivePackage() {
    for(const auto& package:library.packages)
        if(OwnsDrivers(package)) {RefreshDriverHotkeys(package);return;}
    driver_hotkeys.clear();
    driver_hotkeys_source.clear();
}

void RunDriverHotkeys() {
    const int count=static_cast<int>(std::clamp<LONG>(
        InterlockedCompareExchange(&shared->driver_count,0,0),0,
        static_cast<LONG>(Protocol::kDriverCapacity)));
    if(driver_hotkeys.empty()||count<=0) return;
    const bool foreground=window.ForegroundGame();
    for(auto& entry:driver_hotkeys) {
        const bool down=foreground&&Input::IsDown(entry.key);
        if(down&&!entry.held) {
            for(int i=0;i<count;++i) {
                if(NarrowText(shared->drivers[i].id,Protocol::kDriverIdCapacity)!=entry.id) continue;
                const LONG state=InterlockedCompareExchange(&shared->drivers[i].state,0,0);
                // Playing or paused both mean "running", so both stop. Stopped
                // and finished both mean "not running", so both start.
                SetDriverState(static_cast<size_t>(i),state==1||state==2?0:1);
                break;
            }
        }
        entry.held=down;
    }
}
void DriverSpeed(size_t index,uint32_t millis) {
    if(index>=Protocol::kDriverCapacity) return;
    InterlockedExchange(&shared->drivers[index].speed_millis,static_cast<LONG>(millis));
    InterlockedIncrement(&shared->driver_control_revision);
}
void DrawVertexUploadMode(Graphics& g,float& y) {
    const LONG raw=InterlockedCompareExchange(&shared->vertex_upload_mode,0,0);
    const bool channel=raw!=1;
    UI::Label(g,T(L"顶点更新方式",L"Vertex upload"),{32,y,window.width-204,26},Color(255,170,180,196),13);
    Button(g,channel?T(L"通道直传",L"Channel"):T(L"区间写入",L"Byte range"),
        {window.width-160,y,136,28},[channel]{
            InterlockedExchange(&shared->vertex_upload_mode,channel?1:0);
            InterlockedIncrement(&shared->vertex_upload_revision);
        },false,true,true);
    y+=30;
    UI::Label(g,channel?T(L"整条 Position 通道，跨平台",L"Whole Position channel, portable")
                     :T(L"仅位移区间，桌面专用",L"Moved runs only, desktop only"),
        {32,y,window.width-64,24},Color(160,150,158,172),12);
    y+=28;
}
void DrawDrivers(Graphics& g,const Management::Package& package,float& y) {
    const int count=VisibleDrivers(package);
    if(count<=0) return;
    UI::Label(g,T(L"动效",L"Motion"),{32,y,window.width-64,26},Color(255,170,180,196),14);y+=28;
    DrawVertexUploadMode(g,y);
    for(int i=0;i<count;++i) {
        auto& entry=shared->drivers[i];
        const LONG state=std::clamp<LONG>(
            InterlockedCompareExchange(&entry.state,0,0),0,3);
        const bool once=InterlockedCompareExchange(&entry.playback,0,0)!=0;
        const uint32_t speed=std::clamp<uint32_t>(static_cast<uint32_t>(std::max<LONG>(
            InterlockedCompareExchange(&entry.speed_millis,0,0),1000)),kSpeedMin,kSpeedMax);
        const std::wstring name=entry.name[0]?entry.name:entry.id;
        // Leave room for the three buttons on the right of this row.
        UI::Label(g,name,{32,y,window.width-288,30},text);
        // Start resumes a paused driver, restarts a stopped or finished one.
        Button(g,state==3?T(L"重播",L"Replay"):T(L"开始",L"Start"),
            {window.width-248,y,72,28},[i]{SetDriverState(static_cast<size_t>(i),1);},false,
            state!=1);
        Button(g,state==2?T(L"继续",L"Resume"):T(L"暂停",L"Pause"),
            {window.width-168,y,72,28},[i]{SetDriverState(static_cast<size_t>(i),2);},
            state==2,state==1);
        Button(g,T(L"停止",L"Stop"),{window.width-88,y,64,28},
            [i]{SetDriverState(static_cast<size_t>(i),0);},false,state!=0);
        y+=32;
        if(once) {
            // Progress is hidden for loops, where it would be noise.
            UI::Label(g,state==3?T(L"已结束 · 停在末帧",L"Finished · holding last frame")
                                  :T(L"单次播放",L"One-shot"),
                {32,y,window.width-64,22},Color(150,150,158,172),12);
            y+=22;
        }
        const RectF rect(44,y,window.width-172,26);
        Pen track(Color(255,64,73,91),4),fill(accent,4);
        g.DrawLine(&track,rect.X,rect.Y+13,rect.GetRight(),rect.Y+13);
        const float fraction=static_cast<float>(speed-kSpeedMin)/static_cast<float>(kSpeedMax-kSpeedMin);
        g.DrawLine(&fill,rect.X,rect.Y+13,rect.X+rect.Width*fraction,rect.Y+13);
        SolidBrush knob(accent);g.FillEllipse(&knob,rect.X+rect.Width*fraction-6,rect.Y+7,12.0f,12.0f);
        wchar_t label[32]{};swprintf_s(label,L"%.2fx",speed/1000.0);
        UI::Label(g,label,{window.width-120,y-2,96,26},accent,13);
        if(rect.Y>=kContentTop&&rect.GetBottom()<=window.height-48) {
            Control control{rect,true};control.driver=i;control.min=kSpeedMin;control.max=kSpeedMax;
            control.step=kSpeedStep;controls.push_back(std::move(control));
        }
        y+=32;
    }
    y+=4;
}
void DrawSlider(Graphics& g,const Management::Package& package,const Management::Json& parameter,float& y) {
    const auto id=parameter.at("id").get<std::string>();
    const bool active=Available(package.selection.available_parameters,id)&&!save_failed;
    auto remembered=package.selection.parameters_saved;
    if(pending&&pending->section==package.section&&pending->kind==ActionKind::Parameter)
        remembered=Settings::PatchPairs(remembered,pending->id,pending->value);
    const auto value=Settings::PairValue(remembered,id);
    const auto min=parameter.at("min").get<uint32_t>(),max=parameter.at("max").get<uint32_t>(),step=parameter.at("step").get<uint32_t>();
    const uint32_t tick=value.empty()?parameter.at("default").get<uint32_t>():static_cast<uint32_t>(std::stoul(value));
    UI::Label(g,UI::Wide(parameter.at("name").get<std::string>()),{32,y,window.width-154,30},active?text:disabled);
    UI::Label(g,std::to_wstring(tick),{window.width-112,y,80,30},active?accent:disabled);y+=30;
    const RectF rect(44,y,window.width-88,28);
    Pen track(Color(255,64,73,91),4),fill(active?accent:disabled,4);
    g.DrawLine(&track,rect.X,rect.Y+14,rect.GetRight(),rect.Y+14);
    const float position=rect.X+rect.Width*static_cast<float>(tick-min)/static_cast<float>(max-min);
    g.DrawLine(&fill,rect.X,rect.Y+14,position,rect.Y+14);
    SolidBrush knob(active?accent:disabled);g.FillEllipse(&knob,position-6,rect.Y+8,12.0f,12.0f);
    if(rect.Y>=kContentTop&&rect.GetBottom()<=window.height-48) {
        Control control{rect,active};control.slider=Action{ActionKind::Parameter,package.section,id,{}};
        control.min=min;control.max=max;control.step=step;controls.push_back(std::move(control));
    }
    y+=34;
}
void DrawDetails(Graphics& g,const Management::Package& package,float& y) {
    const auto metadata=package.metadata;const auto section=package.section;
    if(!package.error.empty()) {UI::Label(g,UI::Wide(package.error),{32,y,window.width-64,32},Color(255,255,130,130));y+=36;}
    if(!metadata->error.empty()) return;
    const auto& info=metadata->info;
    if(package.NeedsApproval()) {
        UI::Label(g,T(L"全局修改可能影响其他角色或共用资源。",L"Global changes can affect other models and shared assets."),
            {32,y,window.width-64,26},accent,14);y+=30;
        const auto revision=std::to_string(metadata->revision);
        Button(g,T(L"允许编辑",L"Allow edits"),{32,y,144,30},
            [section,revision]{library.Approve(section,revision);},false,!save_failed,true);
        if(!package.enabled) Button(g,T(L"确认并启用",L"Confirm and enable"),{184,y,200,30},[section,revision]{
            if(library.Approve(section,revision))Save({ActionKind::Enable,section,{},{}});
        },false,!save_failed,true);
        y+=36;return;
    }
    if(Management::NeedsLocalPreparation(info)) {
        UI::Label(g,T(L"结构有变化时，请在桌面端刷新模型列表。",L"Refresh the desktop library after structural changes."),
            {32,y,window.width-64,26},text,14);y+=30;
    }
    if(!metadata->groups.empty() || !metadata->parameters.empty() || metadata->manifest.contains("appearances")) {
        Button(g,T(L"作者默认",L"Defaults"),{32,y,110,28},[section]{Save({ActionKind::Defaults,section,{},{}});},false,!save_failed,true);y+=36;
    }
    if(!info.UsesOptions() && metadata->manifest.contains("appearances")) {
        for(const auto& appearance:metadata->manifest.at("appearances")) {
            const auto id=appearance.at("id").get<std::string>();
            Button(g,UI::Wide(appearance.at("name").get<std::string>()),{32,y,window.width-64,30},
                [section,id]{Save({ActionKind::Appearance,section,{},id});},package.selection.options==id,!save_failed,true);y+=36;
        }
    } else for(const auto& group:metadata->groups) {
        const auto id=group.at("id").get<std::string>(),key=section+"/"+id;
        const bool available=Available(package.selection.available_groups,id);
        if(!available) continue;
        const auto selected=Settings::PairValue(package.selection.options,id);
        std::string choice_name=selected;
        for(const auto& choice:group.at("choices")) if(choice.at("id")==selected) choice_name=choice.at("name").get<std::string>();
        Button(g,(expanded_groups.contains(key)?L"− ":L"+ ")+UI::Wide(group.at("name").get<std::string>())+L"  ·  "+UI::Wide(choice_name),
            {32,y,window.width-64,30},[key]{if(!expanded_groups.erase(key)) expanded_groups.insert(key);},false,available,true);y+=36;
        if(!expanded_groups.contains(key)) continue;
        for(const auto& choice:group.at("choices")) {
            const auto choice_id=choice.at("id").get<std::string>();
            const bool valid=Management::CanChoose(package,id,choice_id);
            Button(g,UI::Wide(choice.at("name").get<std::string>()),{48,y,window.width-80,28},
                [section,id,choice_id]{Save({ActionKind::Option,section,id,choice_id});},choice_id==selected,valid&&!save_failed,true);y+=34;
        }
    }
    for(const auto& parameter:metadata->parameters)
        if(Available(package.selection.available_parameters,parameter.at("id").get<std::string>())) DrawSlider(g,package,parameter,y);
    DrawDrivers(g,package,y);
}
void Paint(Graphics& g) {
    controls.clear();SolidBrush bar(accent);g.FillRectangle(&bar,18.0f,14.0f,4.0f,22.0f);
    UI::Label(g,T(L"模型管理",L"Models"),{30,10,160,30},text,18,true);
    UI::Label(g,shared->runtime_hot_switch?T(L"热切换",L"Hot switch"):T(L"重启后生效",L"Restart required"),{190,10,window.width-268,30},accent,14);
    Button(g,L"×",{window.width-48,10,30,30},[]{SetVisible(false);});
    Button(g,filter.empty()?std::wstring(T(L"全部模型 ▾",L"All models ▾")):TargetName(filter)+L" ▾",{18,56,window.width-158,30},[]{filter_open=!filter_open;scroll=0;});
    Button(g,T(L"关闭全部",L"Disable all"),{window.width-130,56,112,30},[]{Save({ActionKind::DisableAll,{},{},{}});},false,!save_failed);
    UI::Label(g,T(L"旧包兼容模式（BEM 1.x）",L"Compatibility mode for BEM 1.x"),{24,94,window.width-164,30},text,14);
    Button(g,library.compatibility_mode?T(L"开",L"On"):T(L"关",L"Off"),{window.width-130,94,112,30},
        []{Save({ActionKind::CompatibilityMode,{},{},library.compatibility_mode?"false":"true"});},library.compatibility_mode,!save_failed);
    const auto state=g.Save();g.SetClip(RectF(16,kContentTop,window.width-32,window.height-kContentTop-48));
    float y=kContentTop-scroll;
    if(filter_open) {
        std::set<std::string> roles;for(const auto& package:library.packages) if(!package.metadata->info.target_id.empty()) roles.insert(Management::TargetKey(package.metadata->info));
        Button(g,T(L"全部模型",L"All models"),{24,y,window.width-48,32},[]{filter={};filter_open=false;scroll=0;},filter.empty(),true,true);y+=38;
        for(const auto& role:roles) {Button(g,TargetName(role),{24,y,window.width-48,32},[role]{filter=role;filter_open=false;scroll=0;},filter==role,true,true);y+=38;}
    } else {
        for(const auto& package:library.packages) {
            if(!filter.empty()&&Management::TargetKey(package.metadata->info)!=filter) continue;
            const auto section=package.section;
            const auto title=package.metadata->info.name.empty()?Management::PathUtf8(package.metadata->path.filename()):package.metadata->info.name;
            const auto role=Management::TargetKey(package.metadata->info);
            Button(g,(expanded.contains(section)?L"− ":L"+ ")+UI::Wide(title),{24,y,window.width-142,34},
                [section]{if(!expanded.erase(section)) expanded.insert(section);},false,true,true);
            const bool review=!package.enabled && package.NeedsApproval();
            Button(g,package.enabled?T(L"已启用",L"Enabled"):review?T(L"查看",L"Review"):T(L"启用",L"Enable"),{window.width-108,y,84,34},[section,enabled=package.enabled,review]{
                if(review){expanded.insert(section);return;}
                Save({enabled?ActionKind::Disable:ActionKind::Enable,section,{},{}});
            },package.enabled,!save_failed&&(package.enabled||package.metadata->error.empty()),true);y+=38;
            std::wstring caption;
            if(package.metadata->info.HasGlobalScope())caption+=T(L"全局修改 · ",L"Global · ");
            UI::Label(g,caption+TargetName(role),{32,y,window.width-64,26},Color(255,170,180,196),14);y+=30;
            if(expanded.contains(section)) DrawDetails(g,package,y);
            y+=8;
        }
        if(library.packages.empty()) UI::Label(g,T(L"暂无模型包",L"No installed models"),{24,y,window.width-48,40});
    }
    content_height=y+scroll-kContentTop;g.Restore(state);
    scroll=std::clamp(scroll,0.0f,std::max(0.0f,content_height-(window.height-kContentTop-48)));
    UI::Label(g,StatusText(),{24,window.height-42,window.width-(save_failed?224:48),32},save_failed?Color(255,255,130,130):text,14);
    if(save_failed) {
        Button(g,T(L"重试",L"Retry"),{window.width-184,window.height-42,76,30},[]{SavePending();});
        Button(g,T(L"撤销",L"Undo"),{window.width-100,window.height-42,76,30},[]{pending.reset();save_failed=false;Refresh();message="未保存的修改已撤销";});
    }
    if(content_height>window.height-kContentTop-48) {
        const float viewport=window.height-kContentTop-48,thumb=std::max(18.0f,viewport*viewport/content_height);
        const float top=kContentTop+scroll/(content_height-viewport)*(viewport-thumb);
        SolidBrush brush(Color(200,100,120,145));g.FillRectangle(&brush,window.width-10,top,3.0f,thumb);
    }
}
uint32_t SliderTick(const Control& control,float x) {
    const double fraction=std::clamp(static_cast<double>((x-control.rect.X)/control.rect.Width),0.0,1.0);
    const auto steps=static_cast<uint32_t>(std::llround(fraction*(control.max-control.min)/control.step));
    return control.min+steps*control.step;
}
void SliderValue(const Control& control,float x) {
    if(control.driver>=0) {DriverSpeed(static_cast<size_t>(control.driver),SliderTick(control,x));return;}
    auto action=*control.slider;action.value=std::to_string(SliderTick(control,x));pending=std::move(action);
}
bool Mouse(UINT msg,float x,float y,WPARAM wp) {
    if(msg==WM_MOUSEWHEEL) {scroll+=GET_WHEEL_DELTA_WPARAM(wp)>0?-54.0f:54.0f;window.Render();return true;}
    if(msg==WM_CAPTURECHANGED) {pressed.reset();drag_slider.reset();return true;}
    if(msg==WM_MOUSEMOVE&&drag_slider) {SliderValue(*drag_slider,x);window.Render();return true;}
    if(msg==WM_LBUTTONDOWN) {
        for(const auto& control:controls) if(control.rect.Contains(x,y)) {
            if(control.enabled) {pressed=control;if(control.slider) {drag_slider=control;SliderValue(control,x);}}
            return true;
        }
    }
    if(msg==WM_LBUTTONUP) {
        const auto control=pressed;pressed.reset();
        if(drag_slider) {
            const bool ini_slider=drag_slider->driver<0;
            SliderValue(*drag_slider,x);drag_slider.reset();
            // Speed lives in the shared block, not in runtime.ini, so there is
            // nothing to queue for a save.
            if(ini_slider) SavePending();
        }
        else if(control&&control->rect.Contains(x,y)&&control->click) control->click();
        window.Render();return control.has_value();
    }
    return false;
}
#ifdef BE_MODEL_WEBVIEW
#include "panel_binding.inl"
void LogPanelFailure(const WebPanel::Failure& error) {
    const auto logs=library.root.parent_path().parent_path()/L"logs";
    std::error_code ec;
    std::filesystem::create_directories(logs,ec);
    std::ofstream out(logs/L"model-overlay.log",std::ios::app);
    if(!out)return;
    SYSTEMTIME now{};GetLocalTime(&now);
    out<<std::setfill('0')<<now.wYear<<'-'<<std::setw(2)<<now.wMonth<<'-'<<std::setw(2)<<now.wDay
       <<' '<<std::setw(2)<<now.wHour<<':'<<std::setw(2)<<now.wMinute<<':'<<std::setw(2)<<now.wSecond
       <<" WebView2 "<<error.step<<" failed, HRESULT=0x"<<std::hex<<std::setw(8)<<static_cast<unsigned long>(error.result);
    if(error.detail>=0)out<<std::dec<<", detail="<<error.detail;
    out<<". Using native model overlay.\n";
}

void UpdatePanel() {
    const bool requested=window.Follow();
    if(!window.web)return;
    if(requested){
        panel.Start(window.handle,library.root/L"overlay-webview");
        if(panel.Layout(window.zoom)){
            window.Show();
            static ULONGLONG lastPublish=0;
            if(GetTickCount64()-lastPublish>=500){
                lastPublish=GetTickCount64();
                try{Publish();}catch(const std::exception& e){message=e.what();}
            }
        }
    }else if(panel.Ready()&&!panel.authorBase.empty()){
        panel.authorBase.clear();
        panel.Send(R"({"type":"suspend"})");
        lastPanel.clear();
    }
    // Close outside the WebView callback. A late event cannot re-open a failed panel.
    if(panel.failure){
        LogPanelFailure(*panel.failure);
        panel.Close();
        window.UseNative();
        window.Follow();
    }
}
#endif
void Tick() {
    if(WaitForSingleObject(game_process,0)!=WAIT_TIMEOUT||shared->shutdown_requested) {PostQuitMessage(0);return;}
    try {
        const auto now=GetTickCount64();
        if((!last_scan||now-last_scan>=1000)&&!drag_slider&&!pending) {last_scan=now;Refresh(false);}
        RefreshDriverHotkeysFromLivePackage();
        RunDriverHotkeys();
        const bool down=Input::IsDown(binding);
        if(down&&!key_down&&window.ForegroundGame()&&current.Flag("CustomModel","overlay_enabled",true)) SetVisible(!current.Flag("CustomModel","overlay_visible"));
        key_down=down;
        if(pending&&!save_failed&&now-last_save>=150) SavePending();
        if(saved_hash&&static_cast<uint64_t>(InterlockedCompareExchange64(&shared->last_config_hash,0,0))==saved_hash) {
            message=shared->last_result==1?"已保存 · 运行时已接收":"已保存 · 运行时拒绝变更";saved_hash=0;
        }
        window.visible=current.Flag("CustomModel","overlay_enabled",true)&&current.Flag("CustomModel","overlay_visible");
    } catch(const std::exception& e) {message=e.what();}
#ifdef BE_MODEL_WEBVIEW
    UpdatePanel();
#else
    window.Follow();
#endif
}
int Run(HINSTANCE instance) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int count=0;LPWSTR* args=CommandLineToArgvW(GetCommandLineW(),&count);std::wstring name;
    if(!args) return 2;
    for(int i=1;i<count;++i) {
        const std::wstring_view argument(args[i]);
        if(argument==L"--game-pid"&&i+1<count) window.game_pid=wcstoul(args[++i],nullptr,10);
        else if(argument==L"--mapping"&&i+1<count) name=args[++i];
    }
    LocalFree(args);if(!window.game_pid||name!=Protocol::MappingName(window.game_pid)) return 2;
    single_instance=CreateMutexW(nullptr,FALSE,(name+L".Companion").c_str());
    if(!single_instance||GetLastError()==ERROR_ALREADY_EXISTS) return 0;
    game_process=OpenProcess(SYNCHRONIZE,FALSE,window.game_pid);if(!game_process) return 3;
    mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name.c_str());if(!mapping) return 3;
    shared=static_cast<Protocol::Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Protocol::Shared)));
    if(!shared||shared->magic!=Protocol::kMagic||shared->version!=Protocol::kVersion||shared->structure_size!=sizeof(Protocol::Shared)||shared->game_pid!=window.game_pid) return 4;
    if(!wmemchr(shared->runtime_ini,L'\0',Protocol::kPathCapacity)||!wmemchr(shared->package_directory,L'\0',Protocol::kPathCapacity)) return 4;
    ini_path=shared->runtime_ini;library.root=ini_path.parent_path();library.installed_directory=shared->package_directory;
    window.tick=Tick;window.paint=Paint;window.mouse=Mouse;
#ifdef BE_MODEL_WEBVIEW
    window.web=true;
#endif
    if(!window.Create(instance)) return 5;
#ifdef BE_MODEL_WEBVIEW
    const HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    panel.dispatch=DispatchPanel;
    if(FAILED(com))panel.Fail("COM initialization",com);
#endif
    Tick();MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0) {TranslateMessage(&msg);DispatchMessageW(&msg);}
#ifdef BE_MODEL_WEBVIEW
    panel.Close();
    if(SUCCEEDED(com))CoUninitialize();
#endif
    KillTimer(window.handle,1);UnmapViewOfFile(shared);shared=nullptr;CloseHandle(mapping);CloseHandle(game_process);CloseHandle(single_instance);
    return 0;
}
} // namespace
} // namespace BetterEndfieldNext::CustomModel::ModelOverlay
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    return BetterEndfieldNext::CustomModel::ModelOverlay::Run(instance);
}
