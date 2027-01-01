#include "module.cpp"

#include <array>
#include <iostream>
#include <stdexcept>

using namespace BetterEndfieldNext::Voice;
using Playback = ExternalVoicePlayback;

namespace {
void Check(bool condition) {
    if (!condition) throw std::runtime_error("unexpected custom voice routing");
}

struct Source {
    const void* data;
    uint32_t size, cookie, codec;
};

Source original{};
const void* last_data = nullptr;
uint32_t last_event = 0;
uint32_t expected_cookie = 31;
bool reject_memory = false;
int callbacks = 0;

void* Create(const void* data, uint32_t size, uint32_t cookie, uint32_t codec, const void*) {
    Check(size != 0 && data != nullptr && cookie == expected_cookie && codec == 4);
    return new Source{data, size, cookie, codec};
}

void Destroy(void* source, const void*) { delete static_cast<Source*>(source); }
uint32_t Cookie(void* source, const void*) { return static_cast<Source*>(source)->cookie; }
uint32_t Id(void* info, const void*) { return *static_cast<uint32_t*>(info); }
void End(void*, uint32_t, void*, const void*) { ++callbacks; }

uint32_t Post(uint32_t event, uint64_t object, uint32_t flags, void* callback,
    void* cookie, uint32_t count, void* sources, const void*) {
    Check(object == 17 && flags == 9 && callback == &callbacks && cookie == &original && count == 1);
    last_event = event;
    last_data = static_cast<Source*>(sources)->data;
    if (sources == &original) return 100;
    return reject_memory ? 0 : 101;
}

uint32_t Short(uint32_t event, uint64_t, uint32_t, void*, void*, const void*) {
    last_event = event;
    return 102;
}

void* Resolve(const char*, const char*, const char*, std::string_view name,
              const char*, const char*, int) {
    if (name == "CSharp_new_AkExternalSourceInfo__SWIG_1") return reinterpret_cast<void*>(&Create);
    if (name == "CSharp_delete_AkExternalSourceInfo") return reinterpret_cast<void*>(&Destroy);
    if (name == "CSharp_AkExternalSourceInfo_iExternalSrcCookie_get") return reinterpret_cast<void*>(&Cookie);
    if (name == "get_playingID") return reinterpret_cast<void*>(&Id);
    if (name == "_OnExternalSourceEventCallback" || name == "_OnEventCallback") return reinterpret_cast<void*>(&End);
    if (name == "CSharp_PostEvent__SWIG_1") return reinterpret_cast<void*>(&Post);
    if (name == "CSharp_PostEvent__SWIG_2") return reinterpret_cast<void*>(&Short);
    return nullptr;
}

void TestRouting() {
    VoiceConfiguration config;
    VoiceRule selected;
    std::string error;
    const std::string enabled = "enabled=yes\nvoice_router_enabled=on\nvoice_language_rules=";
    auto parse = [&](const std::string& rules){
        return ParseConfiguration((enabled+rules).c_str(),config,error);
    };
    Check(parse("*=GLOBAL") && !config.enabled && config.rules.empty());
    Check(!parse("*=unknown") && !parse("../bad=CN"));
    Check(parse("chr_0001_one=zh;*=JP;chr_0002_one=DEFAULT"));
    CommitConfiguration(config);
    const auto generation = g_configuration_generation.load();
    Check(parse("*:Japanese,chr_0002_one:FollowGlobal,chr_0001_one:Chinese\nvoice_diagnostics=false"));
    CommitConfiguration(config);
    Check(g_configuration_generation.load()==generation && !ShouldLog(1));
    Check(SelectRule("CHR_0001_ONE",false,selected) && selected.language==0);
    Check(SelectRule("chr_0002_one",false,selected) && selected.language==-1);
    Check(!SelectRule("one",false,selected));
    Check(SelectRule("chr_0003_one",false,selected) && selected.speaker=="*");
    Check(SelectRule("voice/chr_0001_one/test",true,selected) && selected.language==0);

    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / ("be-voice-" + std::to_string(GetCurrentProcessId()) +
        "-" + std::to_string(GetTickCount64()));
    Check(fs::create_directory(root));
    struct Scratch {fs::path root; ~Scratch(){std::error_code ec;fs::remove_all(root,ec);}} scratch{root};
    const auto catalog = [&](const char* name,uint16_t lang,uint32_t target,float seconds){
        std::ofstream f(root/name,std::ios::binary);
        VoiceCatalogHeaderV1 header{};
        std::memcpy(header.magic,"BEVCAT01",8);
        header.version=3;
        header.language=lang;
        header.entry_count=1;
        header.entry_offset=sizeof(header);
        header.data_offset=header.entry_offset+sizeof(VoiceCatalogEntryV1);
        header.reserved=uint32_t(header.data_offset)+1;
        VoiceCatalogEntryV1 entry{7,target,header.data_offset,1,1};
        const uint32_t count=1,length=2;
        const auto put = [&](const auto& value){f.write(reinterpret_cast<const char*>(&value),sizeof(value));};
        put(header); put(entry); f.put(static_cast<char>(target)); put(count); put(length); f.write("id",2); put(seconds);
        Check(f.good());
    };
    catalog("voice.japanese.becat",2,5,1.0f);
    catalog("voice.chinese.chr_0001_one.becat",0,9,2.0f);
    Check(ResolveCatalogPath(root,0,"one").filename()=="voice.chinese.chr_0001_one.becat");
    catalog("voice.chinese.chr_0002_one.becat",0,10,3.0f);
    Check(ResolveCatalogPath(root,0,"one").empty());
    Check(ResolveCatalogPath(root,0,"chr_0002_one").filename()=="voice.chinese.chr_0002_one.becat");
    BE_HostApiV2 api{};
    const auto root_name=root.string();
    api.context=const_cast<std::string*>(&root_name);
    api.copy_catalog_root=[](void* ctx,char* destination,size_t capacity){
        const auto& value=*static_cast<std::string*>(ctx);
        if (value.size()>=capacity) return 0;
        std::memcpy(destination,value.c_str(),value.size()+1);
        return static_cast<int>(value.size());
    };
    g_host=&api;
    g_voice_language.pointer=reinterpret_cast<void*>(+[](void*){return 1;});
    // A failed managed allocation keeps the original event source and must
    // not leave a pending narrative lip route from an earlier successful call.
    api.copy_managed_string=[](void*,const void* text,char* destination,size_t capacity) {
        const auto length=std::strlen(static_cast<const char*>(text));
        if (length>=capacity) return 0;
        std::memcpy(destination,text,length+1);
        return static_cast<int>(length);
    };
    static char routed[]="voice/japanese/v1d0/narrating/story.wem";
    char source[]="voice/chinese/v1d0/narrating/story.wem";
    static bool allocate=true;
    api.string_new=[](void*,const char* text)->void* {
        Check(std::string_view(text)==routed);
        return allocate ? routed : nullptr;
    };
    g_package_routes_enabled.store(true);
    g_language_package_ready[2]=true;
    g_try_load_language_package.pointer=reinterpret_cast<void*>(+[](void*,void*){return false;});
    g_get_language_name.pointer=reinterpret_cast<void*>(+[](int,void*)->void*{return nullptr;});
    g_original_load_file_package=[](void*,uint32_t*,void*){return 0;};
    g_original_unload_file_package=[](uint32_t,void*){return 0;};
    bool armed=false;
    Check(RouteExternalSource(nullptr,1,"test",source,armed)==routed && armed && g_pending_lip_route.armed);
    allocate=false;
    Check(RouteExternalSource(nullptr,1,"test",source,armed)==source && !armed && !g_pending_lip_route.armed);
    g_package_routes_enabled.store(false);
    g_language_package_ready[2]=false;
    g_original_play_voice=[](void*,void*){};
    g_set_media.resolved=g_unset_media.resolved=true;
    static uint32_t fail_set=0, fail_unset=0;
    static std::vector<uint32_t> calls;
    g_original_set_media=[](void* settings,uint32_t count,void*){
        Check(count==1);
        auto id=static_cast<NativeAkSourceSettings*>(settings)->source_id;
        calls.push_back(id);
        return id==fail_set ? 0 : kAkSuccess;
    };
    g_original_unset_media=[](void* settings,uint32_t,void*){
        return static_cast<NativeAkSourceSettings*>(settings)->source_id==fail_unset ? 0 : kAkSuccess;
    };
    Check(LoadConfiguredCatalogs({{"chr_0001_one",0},{"missing",3},{"*",2}},true));
    Check(g_duration_by_identity.at("id")==2.0f && g_catalog_routes.size()==1 &&
        *static_cast<const uint8_t*>(g_catalog_routes[0].media_memory)==9);
    Check(UnapplyCatalog());
    Check(!LoadConfiguredCatalogs({{"chr_0001_one",0},{"chr_0002_one",0}},false));
    Check(UnapplyCatalog());

    // Fail on the second registration, then on its rollback. The first
    // buffer must remain resident without duplicate registration.
    const uint8_t data=1;
    g_catalog_loaded=true;
    g_catalog_routes={{11,0,&data,1,0},{22,0,&data,1,0}};
    fail_set=11;
    Check(!ApplyCatalog() && g_registered_media.empty());
    fail_set=22;
    Check(!ApplyCatalog() && g_registered_media.empty());
    fail_unset=11;
    Check(!ApplyCatalog() && g_registered_media.contains(11));
    calls.clear(); fail_set=0;
    Check(ApplyCatalog() && calls==std::vector<uint32_t>{22});
    Check(!UnapplyCatalog() && !ApplyCatalog() && !g_catalog_routes.empty());
    fail_unset=0;
    Check(UnapplyCatalog() && g_catalog_routes.empty());
    g_host=nullptr;
    ClearOriginals();
}
} // namespace

int main(int argc, char** argv) {
    TestRouting();
    std::array<void*, 6> hooks{};
    Check(Playback::Connect(Resolve, [&](int slot, void* target, void* detour, void** original_fn) {
        if (target) { hooks[slot] = detour; *original_fn = target; }
    }, expected_cookie));
    auto post = reinterpret_cast<decltype(&Post)>(hooks[1]);
    auto short_post = reinterpret_cast<decltype(&Short)>(hooks[3]);
    auto end = reinterpret_cast<decltype(&End)>(hooks[0]);
    auto catalog = std::make_shared<CustomVoiceCatalog>();
    if (argc == 2) {
        Check(catalog->Load(argv[1]));
        auto blob = catalog->file->Bytes();
        Check(!CustomVoiceCatalog().Parse(blob.first(blob.size() - 1)));
    } else {
        static const uint8_t test[] = {1, 2, 3};
        catalog->profiles["v1d0/characters/chr_test/chr_test_line.wem"] = {test, 1, 4, 1.25f};
        catalog->durations["chr_test_line"] = 1.25f;
        catalog->external_durations[-9] = 1.25f;
        catalog->events[77] = {test + 1, 1, 4, 1, 45};
        catalog->events[78] = {test + 2, 1, 4, 1, 45};
    }
    Playback::Publish(catalog);
    auto play = [&]() { return post(33, 17, 9, &callbacks, &original, 1, &original, nullptr); };
    original.cookie = expected_cookie;
    Check(play() == 100);
    for (const auto& [path, voice] : catalog->profiles) {
        auto stem = std::filesystem::path(path).stem().string();
        Check(Playback::Duration(stem) == voice.seconds);
        for (auto language : {"chinese", "english", "japanese", "korean"}) {
            Playback::Request request(std::string("voice/") + language + "/" + path, 17, 31);
            Check(play() == 101 && last_data == voice.data && last_event == 33);
            {
                Playback::Request story("voice/chinese/v1d0/narrating/other.wem", 17, 31);
                Check(play() == 100);
            }
            original.cookie = 32;
            Check(play() == 100);
            original.cookie = expected_cookie;
            reject_memory = true;
            Check(play() == 100);
            reject_memory = false;
        }
    }
    for (const auto& [key, seconds] : catalog->external_durations)
        Check(Playback::Duration(key) == seconds);
    for (const auto& [key, voice] : catalog->events) {
        Check(short_post(key, 17, 9, &callbacks, &original, nullptr) == 101);
        Check(last_data == voice.data && last_event == voice.external_event);
    }
    Check(short_post(0, 17, 9, nullptr, nullptr, nullptr) == 102);
    std::cout << "Archive lines " << catalog->profiles.size() << ", shared events "
              << catalog->events.size() << ", media routes " << catalog->media.size() << '\n';
    std::weak_ptr<VoiceMapping> mapping = catalog->file;
    Playback::Publish(nullptr);
    catalog.reset();
    Check(!mapping.expired() && play() == 100);
    uint32_t playing = 101;
    end(nullptr, 1, &playing, nullptr);
    Check(mapping.expired() && callbacks == 1);
    Playback::Disconnect();
}
