#include "runtime.h"
#include "loaded_il2cpp.h"
#include "startup_requirements.h"
#include "log.h"
#include "type_name_contract.h"

#include <dlfcn.h>
#include <link.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace betterendfieldnext {
namespace {

struct Il2CppMethodInfoPrefix {
    void* method_pointer;
};

template <typename Function>
Function ResolveExport(void* library, const char* name) {
    return reinterpret_cast<Function>(dlsym(library, name));
}

bool IsExecutableAddress(const void* pointer) {
    const uintptr_t address = reinterpret_cast<uintptr_t>(pointer);
    FILE* maps = std::fopen("/proc/self/maps", "r");
    if (maps == nullptr) {
        return false;
    }

    char line[512]{};
    bool executable = false;
    bool readable = false;
    while (std::fgets(line, sizeof(line), maps) != nullptr) {
        uintptr_t start = 0;
        uintptr_t end = 0;
        char permissions[5]{};
        if (std::sscanf(line, "%lx-%lx %4s", &start, &end, permissions) == 3 &&
            address >= start && address < end) {
            executable = permissions[2] == 'x';
            readable = permissions[0] == 'r';
            break;
        }
    }
    std::fclose(maps);
    if (executable || !readable) return executable;
    // Native-bridge emulators translate ARM64 code from host-readable mappings
    // without host PROT_EXEC. Still require a loaded ELF executable PT_LOAD;
    // never accept an arbitrary readable pointer as a callable engine method.
    struct Search { uintptr_t address; bool found; } search{address, false};
    dl_iterate_phdr([](dl_phdr_info* info, size_t, void* opaque) {
        auto& query = *static_cast<Search*>(opaque);
        for (size_t i = 0; i < info->dlpi_phnum; ++i) {
            const auto& segment = info->dlpi_phdr[i];
            if (segment.p_type != PT_LOAD || !(segment.p_flags & PF_X) ||
                    segment.p_vaddr > UINTPTR_MAX - info->dlpi_addr) continue;
            uintptr_t start = info->dlpi_addr + segment.p_vaddr;
            if (query.address >= start && query.address - start < segment.p_memsz) {
                query.found = true;
                return 1;
            }
        }
        return 0;
    }, &search);
    return search.found;
}

void AppendUtf8(std::string& output, uint32_t codepoint) {
    if (codepoint <= 0x7f) {
        output.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= 0x7ff) {
        output.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
        output.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else if (codepoint <= 0xffff) {
        output.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
        output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        output.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else {
        output.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
        output.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
        output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        output.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    }
}

std::vector<std::string_view> SplitTypes(const char* value) {
    std::vector<std::string_view> result;
    if (value == nullptr || *value == '\0') {
        return result;
    }
    std::string_view remaining(value);
    while (true) {
        const size_t separator = remaining.find('|');
        result.push_back(remaining.substr(0, separator));
        if (separator == std::string_view::npos) {
            break;
        }
        remaining.remove_prefix(separator + 1);
    }
    return result;
}

}  // namespace

Il2CppRuntime::~Il2CppRuntime() {
    if (library_ != nullptr) {
        dlclose(library_);
    }
}

bool Il2CppRuntime::Connect() {
    if (library_ != nullptr) {
        return true;
    }

    void* library = OpenLoadedIl2Cpp();
    if (library == nullptr) {
        return false;
    }

    const auto domain_get = ResolveExport<decltype(domain_get_)>(library, "il2cpp_domain_get");
    const auto thread_attach = ResolveExport<decltype(thread_attach_)>(library, "il2cpp_thread_attach");
    const auto thread_detach = ResolveExport<decltype(thread_detach_)>(library, "il2cpp_thread_detach");
    const auto domain_assembly_open = ResolveExport<decltype(domain_assembly_open_)>(
        library, "il2cpp_domain_assembly_open");
    const auto assembly_get_image = ResolveExport<decltype(assembly_get_image_)>(
        library, "il2cpp_assembly_get_image");
    const auto class_from_name = ResolveExport<decltype(class_from_name_)>(
        library, "il2cpp_class_from_name");
    const auto class_get_method_from_name = ResolveExport<decltype(class_get_method_from_name_)>(
        library, "il2cpp_class_get_method_from_name");
    const auto class_get_methods = ResolveExport<decltype(class_get_methods_)>(
        library, "il2cpp_class_get_methods");
    const auto method_get_name = ResolveExport<decltype(method_get_name_)>(
        library, "il2cpp_method_get_name");
    const auto method_get_parameter_count = ResolveExport<decltype(method_get_parameter_count_)>(
        library, "il2cpp_method_get_param_count");
    const auto method_get_parameter = ResolveExport<decltype(method_get_parameter_)>(
        library, "il2cpp_method_get_param");
    const auto method_get_return_type = ResolveExport<decltype(method_get_return_type_)>(
        library, "il2cpp_method_get_return_type");
    const auto type_get_name = ResolveExport<decltype(type_get_name_)>(
        library, "il2cpp_type_get_name");
    const auto class_get_type = ResolveExport<decltype(class_get_type_)>(
        library, "il2cpp_class_get_type");
    const auto type_get_object = ResolveExport<decltype(type_get_object_)>(
        library, "il2cpp_type_get_object");
    const auto class_get_field_from_name = ResolveExport<decltype(class_get_field_from_name_)>(
        library, "il2cpp_class_get_field_from_name");
    const auto field_get_offset = ResolveExport<decltype(field_get_offset_)>(
        library, "il2cpp_field_get_offset");
    const auto field_get_value_object = ResolveExport<decltype(field_get_value_object_)>(
        library, "il2cpp_field_get_value_object");
    const auto string_chars = ResolveExport<decltype(string_chars_)>(
        library, "il2cpp_string_chars");
    const auto string_length = ResolveExport<decltype(string_length_)>(
        library, "il2cpp_string_length");
    const auto string_new = ResolveExport<decltype(string_new_)>(
        library, "il2cpp_string_new");
    const auto object_new = ResolveExport<decltype(object_new_)>(
        library, "il2cpp_object_new");
    const auto value_box = ResolveExport<decltype(value_box_)>(
        library, "il2cpp_value_box");
    const auto array_new = ResolveExport<decltype(array_new_)>(
        library, "il2cpp_array_new");
    const auto array_new_specific = ResolveExport<decltype(array_new_specific_)>(
        library, "il2cpp_array_new_specific");
    const auto object_unbox = ResolveExport<decltype(object_unbox_)>(
        library, "il2cpp_object_unbox");
    const auto gchandle_new = ResolveExport<decltype(gchandle_new_)>(
        library, "il2cpp_gchandle_new");
    const auto gchandle_free = ResolveExport<decltype(gchandle_free_)>(
        library, "il2cpp_gchandle_free");
    const auto runtime_invoke = ResolveExport<decltype(runtime_invoke_)>(
        library, "il2cpp_runtime_invoke");

    const auto enumerate = ResolveExport<decltype(domain_get_assemblies_)>(library, "il2cpp_domain_get_assemblies");
    const auto image_name = ResolveExport<decltype(image_get_name_)>(library, "il2cpp_image_get_name");
    if (domain_get == nullptr || thread_attach == nullptr || thread_detach == nullptr ||
        !HasImageLookup(assembly_get_image, domain_assembly_open, enumerate, image_name) ||
        class_from_name == nullptr || class_get_method_from_name == nullptr ||
        class_get_methods == nullptr || method_get_name == nullptr ||
        method_get_parameter_count == nullptr || method_get_parameter == nullptr ||
        method_get_return_type == nullptr || type_get_name == nullptr ||
        class_get_type == nullptr || type_get_object == nullptr ||
        class_get_field_from_name == nullptr || field_get_offset == nullptr ||
        field_get_value_object == nullptr ||
        string_chars == nullptr || string_length == nullptr || string_new == nullptr ||
        object_new == nullptr || object_unbox == nullptr ||
        gchandle_new == nullptr || gchandle_free == nullptr ||
        runtime_invoke == nullptr) {
        missing_required_exports_ = true;
        dlclose(library);
        return false;
    }

    domain_get_assemblies_ = enumerate;
    image_get_name_ = image_name;
    thread_current_ = ResolveExport<decltype(thread_current_)>(library, "il2cpp_thread_current");
    field_get_flags_ = ResolveExport<decltype(field_get_flags_)>(library, "il2cpp_field_get_flags");
    field_get_parent_ = ResolveExport<decltype(field_get_parent_)>(library, "il2cpp_field_get_parent");
    field_get_name_ = ResolveExport<decltype(field_get_name_)>(library, "il2cpp_field_get_name");
    class_is_enum_ = ResolveExport<decltype(class_is_enum_)>(library, "il2cpp_class_is_enum");
    if (!thread_current_ || !field_get_flags_) {
        missing_required_exports_ = true;
        dlclose(library);
        return false;
    }
    if (!domain_get_assemblies_ || !image_get_name_) {
        LogInfo("runtime.il2cpp", "IL2CPP assembly enumeration unavailable; using named domain_assembly_open fallback");
    }
    missing_required_exports_ = false;
    library_ = library;
    domain_get_ = domain_get;
    thread_attach_ = thread_attach;
    thread_detach_ = thread_detach;
    domain_assembly_open_ = domain_assembly_open;
    assembly_get_image_ = assembly_get_image;
    class_from_name_ = class_from_name;
    class_get_array_class_ = ResolveExport<decltype(class_get_array_class_)>(
        library, "il2cpp_class_get_array_class");
    class_get_nested_types_ = ResolveExport<decltype(class_get_nested_types_)>(
        library, "il2cpp_class_get_nested_types");
    class_get_name_ = ResolveExport<decltype(class_get_name_)>(library, "il2cpp_class_get_name");
    class_get_parent_ = ResolveExport<decltype(class_get_parent_)>(library, "il2cpp_class_get_parent");
    object_get_class_ = ResolveExport<decltype(object_get_class_)>(library, "il2cpp_object_get_class");
    class_get_method_from_name_ = class_get_method_from_name;
    class_get_methods_ = class_get_methods;
    method_get_name_ = method_get_name;
    method_get_parameter_count_ = method_get_parameter_count;
    method_get_parameter_ = method_get_parameter;
    method_get_return_type_ = method_get_return_type;
    type_get_name_ = type_get_name;
    free_ = ResolveExport<decltype(free_)>(library, "il2cpp_free");
    class_get_type_ = class_get_type;
    type_get_object_ = type_get_object;
    class_get_field_from_name_ = class_get_field_from_name;
    field_get_offset_ = field_get_offset;
    field_get_value_object_ = field_get_value_object;
    string_chars_ = string_chars;
    string_length_ = string_length;
    string_new_ = string_new;
    object_new_ = object_new;
    value_box_ = value_box;
    array_new_ = array_new;
    array_new_specific_ = array_new_specific;
    object_unbox_ = object_unbox;
    gchandle_new_ = gchandle_new;
    gchandle_free_ = gchandle_free;
    runtime_invoke_ = runtime_invoke;
    return true;
}

std::string Il2CppRuntime::CopyString(void* value) const {
    if (value == nullptr || string_chars_ == nullptr || string_length_ == nullptr) {
        return {};
    }
    const char16_t* chars = string_chars_(value);
    const int32_t length = string_length_(value);
    if (chars == nullptr || length <= 0 || length > 32768) {
        return {};
    }

    std::string output;
    output.reserve(static_cast<size_t>(length));
    for (int32_t index = 0; index < length; ++index) {
        uint32_t codepoint = chars[index];
        if (codepoint >= 0xd800 && codepoint <= 0xdbff && index + 1 < length) {
            const uint32_t low = chars[index + 1];
            if (low >= 0xdc00 && low <= 0xdfff) {
                codepoint = 0x10000 + ((codepoint - 0xd800) << 10) +
                    (low - 0xdc00);
                ++index;
            }
        }
        AppendUtf8(output, codepoint);
    }
    return output;
}

void* Il2CppRuntime::NewString(const char* value) const {
    return value == nullptr || string_new_ == nullptr ? nullptr : string_new_(value);
}

void* Il2CppRuntime::NewObject(const Il2CppClass* klass) const {
    return klass == nullptr || object_new_ == nullptr ? nullptr : object_new_(klass);
}

void* Il2CppRuntime::BoxValue(const Il2CppClass* klass, const void* value) const {
    return klass == nullptr || value == nullptr || value_box_ == nullptr
        ? nullptr : value_box_(const_cast<Il2CppClass*>(klass), const_cast<void*>(value));
}

void* Il2CppRuntime::NewArray(const Il2CppClass* element_class, uintptr_t length) const {
    return element_class == nullptr || array_new_ == nullptr
        ? nullptr : array_new_(const_cast<Il2CppClass*>(element_class), length);
}

void* Il2CppRuntime::NewArraySpecific(const Il2CppClass* element_class, uintptr_t length) const {
    if (element_class == nullptr) return nullptr;
    if (array_new_specific_ != nullptr && class_get_array_class_ != nullptr) {
        Il2CppClass* array_class = class_get_array_class_(
            const_cast<Il2CppClass*>(element_class), 1);
        if (array_class != nullptr) return array_new_specific_(array_class, length);
    }
    // Some stripped players omit class_get_array_class/array_new_specific;
    // il2cpp_array_new is the equivalent element-type path.
    return array_new_ == nullptr ? nullptr : array_new_(
        const_cast<Il2CppClass*>(element_class), length);
}

void* Il2CppRuntime::Unbox(void* value) const {
    return value == nullptr || object_unbox_ == nullptr ? nullptr : object_unbox_(value);
}

uint32_t Il2CppRuntime::NewGcHandle(void* value, bool pinned) const {
    return value == nullptr || gchandle_new_ == nullptr
        ? 0 : gchandle_new_(value, pinned);
}

void Il2CppRuntime::FreeGcHandle(uint32_t handle) const {
    if (handle != 0 && gchandle_free_ != nullptr) {
        gchandle_free_(handle);
    }
}

void* Il2CppRuntime::Invoke(
    const MethodInfo* method,
    void* instance,
    void** parameters,
    void** exception) const {
    if (exception != nullptr) {
        *exception = nullptr;
    }
    return method == nullptr || runtime_invoke_ == nullptr
        ? nullptr
        : runtime_invoke_(method, instance, parameters, exception);
}

const Il2CppImage* Il2CppRuntime::FindLoadedImage(const char* name) const {
    if (!library_ || !name || !*name || !domain_get_ || !assembly_get_image_) return nullptr;
    auto* domain = domain_get_();
    if (!domain) return nullptr;
    if (!domain_get_assemblies_ || !image_get_name_) {
        // Some builds omit enumeration exports. Resolve only the requested
        // assembly by its public name; no ELF scanning, offsets or symbol guesses.
        if (!domain_assembly_open_) return nullptr;
        const auto open = [&](const std::string& candidate) -> const Il2CppImage* {
            const auto* assembly = domain_assembly_open_(domain, candidate.c_str());
            return assembly ? assembly_get_image_(assembly) : nullptr;
        };
        if (const auto* image = open(name)) return image;
        std::string alternate(name);
        if (alternate.ends_with(".dll")) alternate.resize(alternate.size() - 4);
        else alternate += ".dll";
        return open(alternate);
    }
    size_t count = 0;
    const auto** assemblies = domain_get_assemblies_(domain, &count);
    if (!assemblies) return nullptr;
    auto normalized = [](std::string_view value) {
        if (value.ends_with(".dll")) value.remove_suffix(4);
        return value;
    };
    for (size_t i = 0; i < count; ++i) {
        const auto* image = assembly_get_image_(assemblies[i]);
        const char* candidate = image ? image_get_name_(image) : nullptr;
        if (candidate && normalized(candidate) == normalized(name)) return image;
    }
    return nullptr;
}
bool Il2CppRuntime::HasAssembly(const char* name) const { return FindLoadedImage(name) != nullptr; }
void* Il2CppRuntime::CurrentThread() const { return thread_current_ ? thread_current_() : nullptr; }

void* Il2CppRuntime::AttachCurrentThread() const {
    Il2CppDomain* domain = domain_get_ == nullptr ? nullptr : domain_get_();
    return domain == nullptr ? nullptr : thread_attach_(domain);
}

void Il2CppRuntime::DetachCurrentThread(void* thread) const {
    if (thread != nullptr && thread_detach_ != nullptr) {
        thread_detach_(thread);
    }
}

ResolvedMethod Il2CppRuntime::ResolveMethod(
    const char* assembly,
    const char* namespaze,
    const char* klass,
    const char* method,
    int parameter_count) const {
    if (library_ == nullptr) {
        return {};
    }

    const ResolvedClass resolved = ResolveClass(assembly, namespaze, klass);
    Il2CppClass* target_class = resolved.info;
    const MethodInfo* info = target_class == nullptr
        ? nullptr
        : class_get_method_from_name_(target_class, method, parameter_count);
    if (info == nullptr) {
        return {};
    }

    const auto* prefix = reinterpret_cast<const Il2CppMethodInfoPrefix*>(info);
    void* entry = prefix->method_pointer;
    return IsExecutableAddress(entry) ? ResolvedMethod{info, entry} : ResolvedMethod{};
}

ResolvedMethod Il2CppRuntime::ResolveMethodExact(
    const char* assembly,
    const char* namespaze,
    const char* klass,
    const char* method,
    const char* parameter_types,
    const char* return_type,
    int parameter_count) const {
    if (library_ == nullptr || method == nullptr) {
        return {};
    }
    const ResolvedClass target = ResolveClass(assembly, namespaze, klass);
    if (target.info == nullptr) {
        return {};
    }
    const std::vector<std::string_view> expected_parameters = SplitTypes(parameter_types);
    if (!expected_parameters.empty() &&
        expected_parameters.size() != static_cast<size_t>(parameter_count)) {
        return {};
    }
    void* iterator = nullptr;
    while (const MethodInfo* candidate = class_get_methods_(target.info, &iterator)) {
        const char* candidate_name = method_get_name_(candidate);
        if (candidate_name == nullptr || std::strcmp(candidate_name, method) != 0 ||
            method_get_parameter_count_(candidate) != static_cast<uint32_t>(parameter_count)) {
            continue;
        }
        bool matches = true;
        for (uint32_t index = 0; index < expected_parameters.size(); ++index) {
            char* actual = type_get_name_(method_get_parameter_(candidate, index));
            const bool equal = BetterEndfieldNext::Host::SameTypeText(actual, expected_parameters[index]);
            if (actual && free_) free_(actual);
            if (!equal) {
                matches = false;
                break;
            }
        }
        if (matches && return_type != nullptr && *return_type != '\0') {
            char* actual = type_get_name_(method_get_return_type_(candidate));
            matches = BetterEndfieldNext::Host::SameTypeText(actual, return_type);
            if (actual && free_) free_(actual);
        }
        if (!matches) {
            continue;
        }
        void* entry = reinterpret_cast<const Il2CppMethodInfoPrefix*>(candidate)->method_pointer;
        return IsExecutableAddress(entry) ? ResolvedMethod{candidate, entry} : ResolvedMethod{};
    }
    return {};
}

ResolvedMethod Il2CppRuntime::ResolveMethodOnObject(
        void* object, const char* method, const char* parameter_types,
        const char* return_type, int parameter_count) const {
    if (library_ == nullptr || object == nullptr || method == nullptr ||
        object_get_class_ == nullptr) {
        return {};
    }
    Il2CppClass* klass = object_get_class_(object);
    if (klass == nullptr) {
        return {};
    }
    const std::vector<std::string_view> expected_parameters = SplitTypes(parameter_types);
    if (!expected_parameters.empty() &&
        expected_parameters.size() != static_cast<size_t>(parameter_count)) {
        return {};
    }
    // Methods declared on a base type are not returned by class_get_methods
    // on the derived class, so walk the parent chain like the runtime lookup.
    for (Il2CppClass* current = klass; current != nullptr; current = class_get_parent_ ? class_get_parent_(current) : nullptr) {
        void* iterator = nullptr;
        while (const MethodInfo* candidate = class_get_methods_(current, &iterator)) {
            const char* candidate_name = method_get_name_(candidate);
            if (candidate_name == nullptr || std::strcmp(candidate_name, method) != 0 ||
                method_get_parameter_count_(candidate) != static_cast<uint32_t>(parameter_count)) {
                continue;
            }
            bool matches = true;
            for (uint32_t index = 0; index < expected_parameters.size(); ++index) {
                char* actual = type_get_name_(method_get_parameter_(candidate, index));
                const bool equal = BetterEndfieldNext::Host::SameTypeText(actual, expected_parameters[index]);
                if (actual && free_) free_(actual);
                if (!equal) {
                    matches = false;
                    break;
                }
            }
            if (matches && return_type != nullptr && *return_type != '\0') {
                char* actual = type_get_name_(method_get_return_type_(candidate));
                matches = BetterEndfieldNext::Host::SameTypeText(actual, return_type);
                if (actual && free_) free_(actual);
            }
            if (!matches) {
                continue;
            }
            void* entry = reinterpret_cast<const Il2CppMethodInfoPrefix*>(candidate)->method_pointer;
            return IsExecutableAddress(entry) ? ResolvedMethod{candidate, entry} : ResolvedMethod{};
        }
    }
    return {};
}

std::string Il2CppRuntime::ClassNameOfObject(void* object) const {
    if (object == nullptr || object_get_class_ == nullptr || class_get_name_ == nullptr) {
        return {};
    }
    const Il2CppClass* klass = object_get_class_(object);
    const char* name = klass ? class_get_name_(const_cast<Il2CppClass*>(klass)) : nullptr;
    return name ? std::string(name) : std::string();
}

std::string Il2CppRuntime::DescribeMethod(const char* assembly, const char* namespaze,
        const char* klass, const char* method) const {
    std::string result = std::string(assembly) + ":" + namespaze + "." + klass + "." + method;
    auto target = ResolveClass(assembly, namespaze, klass);
    if (!target.info) return result + " class unavailable";
    result += " class found;";
    auto type_name = [&](const Il2CppType* type) {
        char* raw = type ? type_get_name_(type) : nullptr;
        std::string text = raw ? raw : "?";
        if (raw && free_) free_(raw);
        return text;
    };
    void* iterator = nullptr;
    size_t matches = 0;
    while (const MethodInfo* candidate = class_get_methods_(target.info, &iterator)) {
        const char* name = method_get_name_(candidate);
        if (!name || std::strcmp(name, method) != 0) continue;
        result += " (";
        auto count = method_get_parameter_count_(candidate);
        for (uint32_t i = 0; i < count; ++i) {
            if (i) result += "|";
            result += type_name(method_get_parameter_(candidate, i));
        }
        result += ")->" + type_name(method_get_return_type_(candidate));
        void* entry = reinterpret_cast<const Il2CppMethodInfoPrefix*>(candidate)->method_pointer;
        char state[96];
        std::snprintf(state, sizeof(state), " entry=%p engine_code=%s;", entry,
            IsExecutableAddress(entry) ? "yes" : "no");
        result += state;
        if (++matches == 8) break;
    }
    return result + " overloads=" + std::to_string(matches);
}

bool Il2CppRuntime::IsInstanceOf(void* value, const ResolvedClass& type) const {
    if (!library_ || !value || !type.info) return false;
    auto object_class = ResolveExport<Il2CppClass*(*)(void*)>(library_, "il2cpp_object_get_class");
    auto assignable = ResolveExport<bool(*)(Il2CppClass*, Il2CppClass*)>(library_, "il2cpp_class_is_assignable_from");
    return object_class && assignable && assignable(type.info, object_class(value));
}

void* Il2CppRuntime::ResolveIcall(const char* name) const {
    if (!library_ || !name) return nullptr;
    auto resolve = ResolveExport<void*(*)(const char*)>(library_, "il2cpp_resolve_icall");
    void* entry = resolve ? resolve(name) : nullptr;
    return IsExecutableAddress(entry) ? entry : nullptr;
}

ResolvedClass Il2CppRuntime::ResolveClass(
    const char* assembly,
    const char* namespaze,
    const char* klass) const {
    if (library_ == nullptr) {
        return {};
    }
    // Only query already published metadata. Do not initiate assembly loading
    // from a module worker while Unity is installing hot-update images.
    const Il2CppImage* image = FindLoadedImage(assembly);
    Il2CppClass* target_class = image == nullptr
        ? nullptr : class_from_name_(image, namespaze, klass);
    // class_from_name only guarantees top-level lookup. Resource delivery uses
    // BundleLoader.AssetProxy; resolve its nested types through metadata exports.
    if (!target_class && image && klass && class_get_nested_types_ && class_get_name_) {
        std::string path(klass);
        size_t separator = path.find_first_of("./+");
        if (separator != std::string::npos) {
            target_class = class_from_name_(image, namespaze, path.substr(0, separator).c_str());
            while (target_class && separator != std::string::npos) {
                size_t start = separator + 1;
                separator = path.find_first_of("./+", start);
                std::string part = path.substr(start, separator - start);
                void* iterator = nullptr;
                Il2CppClass* match = nullptr;
                while (auto* nested = class_get_nested_types_(target_class, &iterator)) {
                    const char* name = class_get_name_(nested);
                    if (name && part == name) { match = nested; break; }
                }
                target_class = match;
            }
        }
    }
    const Il2CppType* type = target_class == nullptr
        ? nullptr : class_get_type_(target_class);
    void* type_object = type == nullptr ? nullptr : type_get_object_(type);
    return {target_class, type, type_object};
}

ResolvedField Il2CppRuntime::ResolveField(
    const char* assembly,
    const char* namespaze,
    const char* klass,
    const char* field) const {
    if (library_ == nullptr) {
        return {};
    }
    const ResolvedClass resolved = ResolveClass(assembly, namespaze, klass);
    Il2CppClass* target_class = resolved.info;
    const FieldInfo* info = target_class == nullptr
        ? nullptr : class_get_field_from_name_(target_class, field);
    if (info == nullptr) {
        return {};
    }
    const size_t offset = field_get_offset_(info);
    return offset > static_cast<size_t>(INT32_MAX)
        ? ResolvedField{} : ResolvedField{info, static_cast<int32_t>(offset)};
}

void* Il2CppRuntime::ReadFieldObject(const ResolvedField& field, void* instance) const {
    return ReadFieldObject(field.info, instance);
}
void* Il2CppRuntime::ReadFieldObject(const FieldInfo* field, void* instance) const {
    if (!field || !field_get_value_object_ || !field_get_flags_) return nullptr;
    constexpr int kStatic = 0x10, kLiteral = 0x40;
    const int flags = field_get_flags_(field);
    if (!(flags & kStatic) && !instance) return nullptr;
    if (void* boxed = field_get_value_object_(field, instance)) return boxed;
    // Some players cannot box enum literals through FieldInfo. A named enum
    // reflection lookup is a fallback, never a hard-coded numeric value.
    if (!(flags & kStatic) || !(flags & kLiteral) || !field_get_parent_ ||
            !field_get_name_ || !class_is_enum_) return nullptr;
    auto* owner = field_get_parent_(field);
    const char* name = field_get_name_(field);
    if (!owner || !name || !class_is_enum_(owner)) return nullptr;
    auto parse = ResolveMethodExact("mscorlib.dll", "System", "Enum", "Parse",
        "System.Type|System.String", "System.Object", 2);
    if (!parse.info) return nullptr;
    const auto* type = class_get_type_(owner);
    void* type_object = type ? type_get_object_(type) : nullptr;
    void* text = NewString(name);
    if (!type_object || !text) return nullptr;
    void* args[]{type_object, text};
    void* exception = nullptr;
    void* result = Invoke(parse.info, nullptr, args, &exception);
    return exception ? nullptr : result;
}
Il2CppThreadScope::Il2CppThreadScope(const Il2CppRuntime& runtime) : runtime_(runtime) {
    thread_ = runtime.CurrentThread();
    if (!thread_) {
        thread_ = runtime.AttachCurrentThread();
        owns_attachment_ = thread_ != nullptr;
    }
}
Il2CppThreadScope::~Il2CppThreadScope() {
    if (owns_attachment_) runtime_.DetachCurrentThread(thread_);
}
} // namespace betterendfieldnext
