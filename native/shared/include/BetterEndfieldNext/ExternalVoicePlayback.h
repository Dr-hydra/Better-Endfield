#pragma once

#include "CustomVoiceCatalog.h"
#include <atomic>
#include <unordered_set>
#include <mutex>

namespace BetterEndfieldNext::Voice {

// Both platforms call the same managed Wwise binding. Construct a temporary
// descriptor with that binding rather than mutating AudioAdapter's shared array.
// Preserve the original event, game object, cookie, callback and playing ID.
class ExternalVoicePlayback {
    using Create = void* (*)(const void*, uint32_t, uint32_t, uint32_t, const void*);
    using Destroy = void (*)(void*, const void*);
    using GetCookie = uint32_t (*)(void*, const void*);
    using Post = uint32_t (*)(uint32_t, uint64_t, uint32_t, void*, void*, uint32_t,
        void*, const void*);
    using PostWithId = uint32_t (*)(uint32_t, uint64_t, uint32_t, void*, void*, uint32_t,
        void*, uint32_t, const void*);
    using StringId = uint32_t (*)(void*, const void*);
    using EndCallback = void (*)(void*, uint32_t, void*, const void*);
    using PlayingId = uint32_t (*)(void*, const void*);

    static inline Create create_ = nullptr;
    static inline Destroy destroy_ = nullptr;
    static inline GetCookie cookie_ = nullptr;
    static inline PlayingId playing_id_ = nullptr;
    static inline void* post_ = nullptr;
    static inline void* post_id_ = nullptr;
    static inline void* callback_ = nullptr;
    static inline void* short_callback_ = nullptr;
    static inline void* short_post_ = nullptr;
    static inline void* named_post_ = nullptr;
    static inline StringId string_id_ = nullptr;
    static inline std::atomic<uint32_t> external_cookie_{0};
    static inline std::atomic_bool has_events_{false};
    static inline std::mutex catalog_mutex_;
    static inline std::shared_ptr<const CustomVoiceCatalog> catalog_;
    static inline std::mutex playing_mutex_;
    // If a caller requested no end callback, pin just one mapping per revision
    // rather than adding a permanent entry for every playing ID.
    static inline std::unordered_set<std::shared_ptr<VoiceMapping>> untracked_;
    static inline std::unordered_map<uint32_t, std::shared_ptr<VoiceMapping>> playing_;

public:
    static void Publish(std::shared_ptr<const CustomVoiceCatalog> catalog) {
        std::lock_guard lock(catalog_mutex_);
        catalog_ = std::move(catalog);
        has_events_.store(catalog_ && !catalog_->events.empty(), std::memory_order_release);
    }

    static std::shared_ptr<const CustomVoiceCatalog> Current() {
        std::lock_guard lock(catalog_mutex_);
        return catalog_;
    }

    static bool Ready() { return post_ || post_id_; }

    static bool CanPlayShared() {
        return Ready() && (short_post_ || named_post_) && external_cookie_.load() != 0;
    }

    // Each nested adapter invocation has its own request. A nested unrelated
    // event must never inherit its caller's replacement.
    struct Request {
        static inline thread_local Request* current = nullptr;
        Request* previous = current;
        std::shared_ptr<const CustomVoiceCatalog> catalog;
        const ExternalVoice* voice = nullptr;
        uint64_t object;
        uint32_t cookie;

        Request(std::string_view source, uint64_t object_id, uint32_t external_cookie)
            : object(object_id), cookie(external_cookie) {
            if (Ready()) {
                catalog = Current();
                if (catalog) voice = catalog->FindSource(source);
                if (external_cookie && source.starts_with("voice/") &&
                        source.find("/characters/") != std::string_view::npos) {
                    uint32_t empty = 0;
                    external_cookie_.compare_exchange_strong(empty, external_cookie);
                }
            }
            current = this;
        }
        ~Request() { current = previous; }
        Request(const Request&) = delete;
        Request& operator=(const Request&) = delete;
    };

    static float Duration(const std::string& line) {
        auto catalog = Current();
        if (!catalog) return 0;
        auto found = catalog->durations.find(line);
        if (found == catalog->durations.end()) return 0;
        auto key = catalog->external_keys.find(line);
        if (key == catalog->external_keys.end()) return found->second;
        return Ready() && (CanPlayShared() || !catalog->events.contains(static_cast<uint32_t>(key->second)))
            ? found->second : 0;
    }

    static float Duration(int32_t key) {
        if (!Ready()) return 0;
        auto catalog = Current();
        if (!catalog) return 0;
        if (!CanPlayShared() && catalog->events.contains(static_cast<uint32_t>(key))) return 0;
        auto found = catalog->external_durations.find(key);
        return found == catalog->external_durations.end() ? 0 : found->second;
    }

    template<class Resolve, class Install>
    static bool Connect(Resolve resolve, Install install, uint32_t external_cookie) {
        constexpr auto ak = "AK.Wwise.Unity.API.dll";
        auto pinvoke = [&](const char* name, const char* parameters, const char* result, int count) {
            return resolve(ak, "", "AkSoundEnginePINVOKE", name, parameters, result, count);
        };
        create_ = reinterpret_cast<Create>(pinvoke("CSharp_new_AkExternalSourceInfo__SWIG_1",
            "System.IntPtr|System.UInt32|System.UInt32|System.UInt32", "System.IntPtr", 4));
        destroy_ = reinterpret_cast<Destroy>(pinvoke("CSharp_delete_AkExternalSourceInfo",
            "System.IntPtr", "System.Void", 1));
        cookie_ = reinterpret_cast<GetCookie>(pinvoke("CSharp_AkExternalSourceInfo_iExternalSrcCookie_get",
            "System.IntPtr", "System.UInt32", 1));
        if (!create_ || !destroy_ || !cookie_) return false;

        playing_id_ = reinterpret_cast<PlayingId>(resolve(ak, "", "AkEventCallbackInfo",
            "get_playingID", nullptr, "System.UInt32", 0));
        if (playing_id_) {
            install(0, resolve("Audio.Beyond.dll", "Beyond.Audio", "AudioAdapter",
                "_OnExternalSourceEventCallback", "System.Object|AkCallbackType|AkCallbackInfo",
                "System.Void", 3), reinterpret_cast<void*>(&OnCallback), &callback_);
            install(5, resolve("Audio.Beyond.dll", "Beyond.Audio", "AudioAdapter",
                "_OnEventCallback", "System.Object|AkCallbackType|AkCallbackInfo",
                "System.Void", 3), reinterpret_cast<void*>(&OnShortCallback), &short_callback_);
        }
        install(1, pinvoke("CSharp_PostEvent__SWIG_1",
            "System.UInt32|System.UInt64|System.UInt32|System.IntPtr|System.IntPtr|System.UInt32|System.IntPtr",
            "System.UInt32", 7), reinterpret_cast<void*>(&PostEvent), &post_);
        install(2, pinvoke("CSharp_PostEvent__SWIG_0",
            "System.UInt32|System.UInt64|System.UInt32|System.IntPtr|System.IntPtr|System.UInt32|System.IntPtr|System.UInt32",
            "System.UInt32", 8), reinterpret_cast<void*>(&PostEventWithId), &post_id_);
        if (Ready()) {
            external_cookie_.store(external_cookie);
            install(3, pinvoke("CSharp_PostEvent__SWIG_2",
                "System.UInt32|System.UInt64|System.UInt32|System.IntPtr|System.IntPtr",
                "System.UInt32", 5), reinterpret_cast<void*>(&ShortPost), &short_post_);
            string_id_ = reinterpret_cast<StringId>(pinvoke("CSharp_GetIDFromString__SWIG_0",
                "System.String", "System.UInt32", 1));
            if (string_id_) {
                install(4, pinvoke("CSharp_PostEvent__SWIG_6",
                    "System.String|System.UInt64|System.UInt32|System.IntPtr|System.IntPtr",
                    "System.UInt32", 5), reinterpret_cast<void*>(&NamedPost), &named_post_);
            }
        }
        return Ready();
    }

    static void Disconnect() {
        Publish(nullptr);
        post_ = post_id_ = callback_ = short_callback_ = short_post_ = named_post_ = nullptr;
        // A game callback can outlive a configuration reload. Unfinished media
        // remains mapped until the matching callback or module teardown.
    }

private:
    static void ReleaseEnded(uint32_t type, void* info) {
        if (type == 1 && info) { // AK_EndOfEvent
            const auto id = playing_id_(info, nullptr);
            std::lock_guard lock(playing_mutex_);
            playing_.erase(id);
        }
    }

    static void OnShortCallback(void* cookie, uint32_t type, void* info, const void* method) {
        ReleaseEnded(type, info);
        reinterpret_cast<EndCallback>(short_callback_)(cookie, type, info, method);
    }

    static void OnCallback(void* cookie, uint32_t type, void* info, const void* method) {
        ReleaseEnded(type, info);
        reinterpret_cast<EndCallback>(callback_)(cookie, type, info, method);
    }

    template<class Submit>
    static uint32_t Play(const CustomVoiceCatalog& catalog, const ExternalVoice& voice,
        uint32_t source_cookie, bool tracked, Submit submit) {
        void* memory = create_(voice.data, voice.size, source_cookie, voice.codec, nullptr);
        if (!memory) return 0;
        const uint32_t id = submit(memory);
        destroy_(memory, nullptr);
        if (id) {
            std::lock_guard lock(playing_mutex_);
            if (tracked) playing_.insert_or_assign(id, catalog.file);
            else untracked_.insert(catalog.file);
        }
        return id;
    }

    template<class Submit>
    static uint32_t Dispatch(uint64_t object, uint32_t count, void* sources,
        bool tracked, Submit submit) {
        Request* request = Request::current;
        if (request && request->voice && request->object == object && count == 1 &&
            sources && cookie_(sources, nullptr) == request->cookie) {
            if (uint32_t id = Play(*request->catalog, *request->voice, request->cookie, tracked, submit)) return id;
        }
        return submit(sources);
    }

    // Shared short voices must not be installed globally through SetMedia.
    // Send the selected voice through the game's default 3D external event;
    // retain the caller's original callback, flags and game object.
    static uint32_t PlayShort(uint32_t event, uint64_t object, uint32_t flags,
        void* callback, void* cookie) {
        const auto external = external_cookie_.load();
        if (!external) return 0;
        auto catalog = Current();
        if (!catalog) return 0;
        auto found = catalog->events.find(event);
        if (found == catalog->events.end()) return 0;
        return Play(*catalog, found->second, external, short_callback_ && callback && (flags & 1), [&](void* source) {
            auto target = found->second.external_event;
            return post_ ? reinterpret_cast<Post>(post_)(target, object, flags, callback, cookie,
                1, source, nullptr) : reinterpret_cast<PostWithId>(post_id_)(
                target, object, flags, callback, cookie, 1, source, 0, nullptr);
        });
    }

    static uint32_t ShortPost(uint32_t event, uint64_t object, uint32_t flags,
        void* callback, void* cookie, const void* method) {
        if (has_events_.load(std::memory_order_acquire)) {
            if (auto id = PlayShort(event, object, flags, callback, cookie)) return id;
        }
        return reinterpret_cast<decltype(&ShortPost)>(short_post_)(
            event, object, flags, callback, cookie, method);
    }

    static uint32_t NamedPost(void* event, uint64_t object, uint32_t flags,
        void* callback, void* cookie, const void* method) {
        if (event && has_events_.load(std::memory_order_acquire)) {
            if (auto id = PlayShort(string_id_(event, nullptr), object, flags, callback, cookie)) return id;
        }
        return reinterpret_cast<decltype(&NamedPost)>(named_post_)(
            event, object, flags, callback, cookie, method);
    }

    static uint32_t PostEvent(uint32_t event, uint64_t object, uint32_t flags, void* callback,
        void* cookie, uint32_t count, void* sources, const void* method) {
        return Dispatch(object, count, sources, callback_ && callback && (flags & 1), [&](void* source) {
            return reinterpret_cast<Post>(post_)(event, object, flags, callback, cookie,
                count, source, method);
        });
    }

    static uint32_t PostEventWithId(uint32_t event, uint64_t object, uint32_t flags, void* callback,
        void* cookie, uint32_t count, void* sources, uint32_t playing, const void* method) {
        return Dispatch(object, count, sources, callback_ && callback && (flags & 1), [&](void* source) {
            return reinterpret_cast<PostWithId>(post_id_)(event, object, flags, callback, cookie,
                count, source, playing, method);
        });
    }
};

} // namespace BetterEndfieldNext::Voice
