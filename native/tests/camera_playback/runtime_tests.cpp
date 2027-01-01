// Include the production TU to exercise actual request handling and end states.
// No game is loaded; host callbacks and Win32 on non-Windows are test fixtures.
#include "../../modules/camera/module.cpp"
#include "eiem_body_fake.h"
#include "test_support.h"
#include <filesystem>
#include <fstream>
using namespace BetterEndfieldNext;
using namespace BetterEndfieldNext::CameraModule;
namespace {
int track_state=BE_LocalMusic_Loading, closes=0, plays=0;
bool accepts_play=true;
int BE_CALL Play(uint64_t token,double position) {
    CHECK(token==7 && position>=0);++plays;
    return accepts_play;
}
int BE_CALL Pause(uint64_t token) {return token==7;}
int BE_CALL Seek(uint64_t token,double) {return token==7;}
void BE_CALL Close(uint64_t token) {CHECK(token==7);++closes;}
int BE_CALL Status(uint64_t token,BE_LocalMusicStatusV1* status) {
    CHECK(token==7);status->state=track_state;status->duration_seconds=40;return 1;
}
const BE_LocalMusicApiV1 music{1,sizeof(BE_LocalMusicApiV1),nullptr,Play,Pause,Seek,Close,Status,nullptr};
void SetupDirector() {
    Mmd::g={};
    auto& d=Mmd::g;
    d.state=Mmd::State::Loading;
    d.message_code=MmdOverlayProtocol::MessageCode::Loading;
    d.body_ok=d.body_done=true;d.body_duration=12;
    d.want_music=true;d.music=&music;d.music_token=7;d.load_started=NowSeconds();
    d.camera_mode=Mmd::CameraMode::Game;
    g_mmd_music_enabled=true;
}
void CheckOverlay() {
    Mmd::OverlayHost launcher;
    CHECK(launcher.BeginLaunch(0) && !launcher.BeginLaunch(2999));
    CHECK(launcher.BeginLaunch(3000));
    launcher.MissingExecutable(3000);
    CHECK(!launcher.BeginLaunch(3005) && !launcher.BeginLaunch(6000) && !launcher.BeginLaunch(62999));
    CHECK(launcher.BeginLaunch(63000) && !launcher.BeginLaunch(63001));
    namespace P=MmdOverlayProtocol;
    P::StatusWatch watch;
    watch.Observe(6,100,false);
    CHECK(!watch.Current(100)); // mapped snapshot before an actual publish, no process handle
    watch.Observe(8,150,false);
    CHECK(watch.Current(150));
    watch.Observe(9,1500,false); // racing writer
    CHECK(watch.Current(1500));
    watch.Observe(8,2200,false); // readable memory alone does not extend liveness
    CHECK(!watch.Current(2200)&&!watch.Abandoned(2200));
    CHECK(watch.Abandoned(31000));
    watch.Observe(10,32000,false);CHECK(watch.Current(32000)&&!watch.Abandoned(32000));
#if defined(_WIN32)
    P::Shared shared{};
    shared.command_read=shared.command_write=std::numeric_limits<LONG>::max()-1;
    Mmd::g_overlay.view=&shared;
    CHECK(P::SeekSeconds(shared.seek_seconds)==5.0f && P::SeekSeconds(61.0f)==5.0f);
    g_mmd_seek_seconds=2.5f;
    Mmd::Publish(true);
    CHECK(P::SeekSeconds(shared.seek_seconds)==2.5f);
    g_mmd_seek_seconds=5.0f;
    CHECK(!P::TrySend(shared,P::CommandType::SelectWork,0,0,std::string(P::kTextCapacity,'x')));
    for(uint32_t i=0;i<P::kCommandCapacity;++i)
        CHECK(P::TrySend(shared,P::CommandType::SelectWork,0,0,std::to_string(i)));
    CHECK(!P::TrySend(shared,P::CommandType::ToggleLoop,0,0,{}));
    Mmd::DrainOverlayCommands();
    CHECK(Mmd::g.selected_work==std::to_string(P::kCommandCapacity-1));
    CHECK(!Mmd::g.loop && shared.command_read==shared.command_write);
    CHECK(P::TrySend(shared,P::CommandType::ToggleLoop,0,0,{}));
    Mmd::DrainOverlayCommands();Mmd::DrainOverlayCommands();
    CHECK(Mmd::g.loop);
    Mmd::g_overlay.view=nullptr;
#endif
}
void CheckDirector() {
    using Code=MmdOverlayProtocol::MessageCode;
    auto& d=Mmd::g;
    // An old actor request must not resurrect a canceled load between frames.
    SetupDirector();d.want_body=true;RequestCharacterDirectorLoad({{"old.vmd",""}});
    Mmd::Stop("cancel");CHECK(!(CharacterMotion::requests.exchange(0)&8u));
    CHECK(closes==1 && !d.body_ok);

    SetupDirector();d.load_started-=21;d.want_camera=d.camera_submitted=true;
    d.camera_generation=4;Mmd::PollLoading();
    CHECK(d.state==Mmd::State::Playing && d.duration==12 && !d.music_token && closes==2 && plays==0);
    CHECK(d.message_code==Code::MusicFailed);
    track_state=BE_LocalMusic_Ready;
    Mmd::Tick();CHECK(!d.music_started && plays==0);
    Mmd::Stop("next");
    d.state=Mmd::State::Loading;d.want_camera=true;d.camera_done=false;
    CameraFiles::Result stale;stale.generation=kMmdGenerationBit|4;stale.cameras.push_back({});
    MmdCameraLoaded(std::move(stale));CHECK(!d.camera_done && d.camera_keys.empty());
    d.sources.camera_from_motion=true;
    CameraFiles::Result missing;missing.generation=kMmdGenerationBit|d.camera_generation;
    missing.error="no camera track";missing.no_camera_track=true;
    d.message_code=Code::Loading;MmdCameraLoaded(std::move(missing));
    CHECK(d.camera_done && d.message_code==Code::Loading);
    d.camera_done=false;
    CameraFiles::Result broken;broken.generation=kMmdGenerationBit|d.camera_generation;
    broken.error="unsupported projection";MmdCameraLoaded(std::move(broken));
    CHECK(d.camera_done && d.message_code==Code::CameraFailed);

    SetupDirector();accepts_play=false;Mmd::PollLoading();
    CHECK(d.state==Mmd::State::Playing && d.duration==12 && !d.music_started);
    CHECK(!d.music_token && plays==1 && closes==3 && d.message_code==Code::MusicFailed);
    Mmd::Tick();CHECK(plays==1); // no replay against a lost token
    Mmd::Stop("next");

    SetupDirector();accepts_play=true;d.sources.audio_offset=-2;
    Mmd::PollLoading();CHECK(d.duration==42 && !d.music_started);
    Mmd::SeekTo(5);CHECK(d.music_started && plays==2);
    Mmd::PlayPause();CHECK(!d.music_started);
    accepts_play=false;Mmd::PlayPause();
    CHECK(d.message_code==Code::MusicFailed && !d.music_ok && !d.music_started && d.duration==12);
    Mmd::Stop("next");

    SetupDirector();d.body_ok=false;d.sources.audio_offset=3;accepts_play=true;
    Mmd::PollLoading();CHECK(d.duration==37 && d.music_started && plays==4);
    track_state=BE_LocalMusic_Idle;Mmd::Tick();
    CHECK(d.state==Mmd::State::Idle && d.message_code==Code::MusicFailed && !d.music_token);
}
} // namespace

static void Drain() {
    auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(g_camera_files.Busy() && std::chrono::steady_clock::now()<until) {
        PollCameraFileResults();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(!g_camera_files.Busy());
}
int main() {
    g_free_camera_enabled=true;g_free_camera_contract_ready=true;g_free_camera_active=true;
    g_keyframes={{{7,8,9},{0,0,0,1},61}};
    StartKeyframes();CHECK(g_playback==FreePlayback::Keyframes);
    StepKeyframes(g_playback_start);
    CHECK(g_playback==FreePlayback::None && g_free_view.position.x==7 && g_free_view.fov==61);
    g_keyframes.resize(CameraPath::MaxKeys-1);
    AddKeyframe();CHECK(g_keyframes.size()==CameraPath::MaxKeys);
    StartKeyframes();const auto generation=g_file_generation;
    g_vmd_load_pending=true;AddKeyframe();
    CHECK(g_keyframes.size()==CameraPath::MaxKeys && g_playback==FreePlayback::Keyframes);
    CHECK(g_file_generation==generation && g_vmd_load_pending);
    g_vmd_load_pending=false;
    g_keyframes={{{0,0,0},{0,0,0,1},60},{{2,3,4},{0,1,0,0},90}};
    StartKeyframes();CHECK(g_playback==FreePlayback::Keyframes);
    g_keyframe_clear_request=true;PumpFreeCameraRequests();
    CHECK(g_playback==FreePlayback::None && g_keyframes.empty());
    StepKeyframes(g_playback_start+1);CHECK(std::isfinite(g_free_view.fov)); // immutable snapshot remains valid
    g_keyframes={{{0,0,0},{0,0,0,1},60},{{2,3,4},{0,1,0,0},90}};
    StartKeyframes();g_keyframe_segment_seconds=60;g_keyframe_loop=true; // no mid-play warp
    StepKeyframes(g_playback_start+4);CHECK(g_playback==FreePlayback::None && g_free_view.fov==90);
    g_vmd={}; VmdCameraKey a,b;a.frame=0;b.frame=30;b.fov=80;b.distance=-10;
    g_vmd.keys={a,b};g_vmd.duration=1;g_playback=FreePlayback::Vmd;g_playback_start=0;
    StepVmd(3);CHECK(g_playback==FreePlayback::None);CHECK(nearly(g_free_view.fov,85));
    g_vmd.keys={b};g_vmd.keys[0].frame=0;g_vmd.duration=0;g_playback=FreePlayback::Vmd;g_playback_start=0;
    StepVmd(0);CHECK(g_playback==FreePlayback::None && nearly(g_free_view.fov,85));
    // Configuration keys are consumed by the actual native parser.
    auto config=ParseConfiguration("enabled=true\nkeyframe_file=\"C:/camera path/test.becamera\"\nkeyframe_save_hotkey=F10\nkeyframe_load_hotkey=F11\nhotkey_layout=2\n");
    CHECK(config.keyframe_file=="C:/camera path/test.becamera");
    CHECK(config.keyframe_save_key==VK_F1+9 && config.keyframe_load_key==VK_F1+10);
    g_camera_files.Start();
    const auto dir=std::filesystem::temp_directory_path()/
        ("be-camera-runtime-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(std::filesystem::create_directory(dir));
    const auto file=dir/"path.becamera"; const auto u8=file.u8string();
    g_keyframe_file=std::string(u8.begin(),u8.end());
    CameraPath::Path source{2,false,{{{8,0,0},{0,0,0,1},50},{{10,0,0},{0,0,0,1},70}}};
    CHECK(CameraFiles::Process({CameraFiles::Kind::SavePath,g_keyframe_file,0,source}).error.empty());
    QueueCameraFile(CameraFiles::Kind::LoadPath);Drain();CHECK(g_keyframes[0].position.x==8);
    CHECK(g_keyframe_segment_seconds==2 && !g_keyframe_loop);
    g_keyframes[0].position.x=42;
    QueueCameraFile(CameraFiles::Kind::LoadPath);++g_file_generation;Drain();
    CHECK(g_keyframes[0].position.x==42); // cancelled load cannot overwrite editor state
    std::ofstream(file)<<"broken";
    StartKeyframes();QueueCameraFile(CameraFiles::Kind::LoadPath);Drain();
    CHECK(g_keyframes[0].position.x==42 && g_playback==FreePlayback::Keyframes);
    g_vmd_camera_file=g_keyframe_file;StartVmd();Drain();
    CHECK(g_playback==FreePlayback::Keyframes && !g_vmd_load_pending); // invalid VMD doesn't stop playback
    QueueCameraFile(CameraFiles::Kind::SavePath);Drain();
    auto read=CameraFiles::Process({CameraFiles::Kind::LoadPath,g_keyframe_file,0,{}});
    CHECK(read.error.empty() && read.path.keys[0].position.x==42);
    // Disabled camera cannot publish a file result queued while enabled.
    g_keyframes[0].position.x=44;QueueCameraFile(CameraFiles::Kind::LoadPath);g_free_camera_enabled=false;Drain();
    CHECK(g_keyframes[0].position.x==44);
    g_free_camera_enabled=true;
    const std::string configured = "enabled=true\nfree_camera_enabled=true\nkeyframe_file="+g_keyframe_file+"\n";
    ConfigurationChanged(configured.c_str());
    g_keyframes[0].position.x=45;QueueCameraFile(CameraFiles::Kind::LoadPath);
    ConfigurationChanged((configured+"diagnostics=true\nvmd_camera_file=other.vmd\n").c_str());Drain();
    CHECK(g_keyframes[0].position.x==42); // unrelated camera or HUD edits do not drop a path load
    g_keyframes[0].position.x=46;QueueCameraFile(CameraFiles::Kind::LoadPath);
    ConfigurationChanged("enabled=true\nfree_camera_enabled=true\nkeyframe_file=different.becamera\n");
    Drain();CHECK(g_keyframes[0].position.x==46);
    // Overflowing VMD world coordinates must not be published to a transform.
    g_vmd.keys[0].interest.x=std::numeric_limits<float>::max();
    g_vmd_camera_scale=10;g_playback=FreePlayback::Vmd;
    const Vector3 before=g_free_view.position;StepVmd(5);
    CHECK(g_playback==FreePlayback::None && g_free_view.position.x==before.x);
    g_free_camera_active=false;g_free_camera_enabled=false;
    g_keyframe_save_request=true;g_keyframe_load_request=true;
    PumpFreeCameraControl();CHECK(!g_keyframe_save_request && !g_keyframe_load_request);
    g_camera_files.Stop();g_playback=FreePlayback::None;
    // Library works: squad parts motion2..motion4 / face2..face4, plain names only.
    {
        const auto work_dir=dir/"work";std::filesystem::create_directories(work_dir);
        {std::ofstream(work_dir/"set.ini")<<"[set]\nname=Duo\nmotion=a.vmd\nmotion2=b.vmd\nface2=bf.vmd\nmotion4=d.vmd\n";}
        MmdLibrary::Work work;std::string error;
        CHECK(MmdLibrary::LoadWork(work_dir,work,error));
        CHECK(work.extra_motion[0].filename()=="b.vmd"&&work.extra_face[0].filename()=="bf.vmd");
        CHECK(work.extra_motion[1].empty()&&work.extra_motion[2].filename()=="d.vmd");
        {std::ofstream(work_dir/"set.ini")<<"motion=a.vmd\nmotion3=../x.vmd\n";}
        CHECK(!MmdLibrary::LoadWork(work_dir,work,error));
        {std::ofstream(work_dir/"set.ini")<<"motion=a.vmd\nmotion5=e.vmd\n";}
        CHECK(MmdLibrary::LoadWork(work_dir,work,error));
        for(const auto& extra:work.extra_motion)CHECK(extra.empty());
        std::string title;
        for(int i=0;i<119;++i)title+="歌";
        title+="🎥";
        {std::ofstream(work_dir/"set.ini")<<"name="<<title<<"X\nmotion="<<title<<".vmd\n";}
        CHECK(MmdLibrary::LoadWork(work_dir,work,error));
        CHECK(work.name==title && MmdLibrary::ToUtf8(work.motion.filename())==title+".vmd");
        CHECK(MmdLibrary::PlainFileName(std::string(200,'x')));
        CHECK(!MmdLibrary::PlainFileName(std::string(201,'x')));
        CHECK(!MmdLibrary::PlainFolderName("a\\b") && !MmdLibrary::PlainFileName(".."));
        CHECK(!MmdLibrary::PlainFileName(std::string("\xed\xa0\x80",3)));
        char message[5];
        Mmd::CopyText(message,sizeof(message),"A🎥"); CHECK(std::string(message)=="A");
        Mmd::CopyText(message,sizeof(message),"🎥X"); CHECK(std::string(message)=="🎥");
        for(int i=511;i>=0;--i) {
            const auto folder=dir/("work"+std::to_string(i));
            std::filesystem::create_directory(folder);
            std::ofstream(folder/"set.ini")<<"name=Song\ncamera=cam.vmd\n";
        }
        const auto list=MmdLibrary::Scan(dir,MmdOverlayProtocol::kTextCapacity);
        CHECK(list.items.size()==513 && !list.omitted);
        CHECK(list.items.front().folder_name=="work0" && list.items.back().name==title);
        const auto bounded=MmdLibrary::Scan(dir,MmdOverlayProtocol::kTextCapacity,512);
        CHECK(bounded.items.size()==512 && bounded.omitted==1 && bounded.items.back().name=="Song");
        CHECK(MmdLibrary::Scan(dir,5).omitted==512);
    }
    std::filesystem::remove_all(dir);
    CheckOverlay();CheckDirector();
    // Freeze remains a standalone capability after retiring first person.
    g_pause_contract_ready = true;
    ConfigurationChanged("enabled=true\npause_enabled=true\nmmd_enabled=false\n");
    CHECK(g_pause_enabled.load() && g_state.load() == ModuleState::Active);
    CHECK(!g_free_camera_enabled.load() && !g_mmd_enabled.load());
    std::cout<<"PASS production camera callbacks: "<<checks<<" checks\n";
}
