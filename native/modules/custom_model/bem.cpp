#include "bem.h"
#include "bem_rewrite.h"
#include "bem_package_reader.h"
#include "../../shared/third_party/nlohmann/json.hpp"
#include "../../shared/third_party/zstd/lib/zstd.h"
#include "../../shared/third_party/miniz/miniz.h" 
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <functional>
#include <exception>
#include <limits>
#include <optional>
#include <charconv>
#include <source_location>
#include <type_traits>

namespace BetterEndfieldNext::CustomModel {
struct BemSelectionMetadata {
    nlohmann::json manifest,parameters;
};
namespace {
using J = nlohmann::json;
constexpr uint64_t MiB=1024*1024, Budget=512*MiB;
#pragma pack(push,1)
struct Header { char magic[8]; uint16_t major,minor; uint32_t size; uint64_t file,manifest; uint32_t count,flags; };
struct Entry { uint32_t codec,reserved; uint64_t offset,stored,decoded; };
#pragma pack(pop)
static_assert(sizeof(Header)==40 && sizeof(Entry)==32);
bool Supported(uint16_t major,uint16_t minor) {
    return (major==1 && minor<=6) || (major==2 && minor==0);
}
void Check(bool ok,std::string_view message) { if(!ok) throw std::runtime_error(std::string(message)); }
// Only failures explicitly attributable to the selected slot can be recovered.
// File, codec, allocation, selection and shared resource errors stay fatal.
struct ComponentDataError final : std::runtime_error { using std::runtime_error::runtime_error; };
struct NoUsableChanges final : std::runtime_error { using std::runtime_error::runtime_error; };
void CheckData(bool ok,std::string_view message) { if(!ok) throw ComponentDataError(std::string(message)); }
// Per header minor. 1.0 has no option rules; its selected-state budget is 512 MiB.
struct Limits { size_t choices,rules,textures; uint64_t budget; uint32_t directory; };
Limits LimitsFor(uint16_t minor) {
    if(minor>=2) return {64,4096,kMaxBemTextures,kMaxBemResidentBytes,16384};
    if(minor==1) return {16,512,32,768*MiB,4096};
    return {0,0,32,Budget,4096};
}
uint32_t U(const J& j) {
    Check(j.is_number_unsigned() || j.is_number_integer(),"Expected unsigned integer");
    auto n=j.get<int64_t>(); Check(n>=0 && n<=UINT32_MAX,"Integer out of range"); return static_cast<uint32_t>(n);
}
uint32_t DataU(const J& j) {
    Check(j.is_number_integer(),"Expected integer data");
    const auto n=j.get<int64_t>();
    CheckData(n>=0 && n<=UINT32_MAX,"Component integer out of range");
    return static_cast<uint32_t>(n);
}

// Unity receives the packed stream itself on both platforms. Normalize once
// on the worker, in the selected component's own storage, never in the file
// or the decoded payload shared by multiple consumers.
template<class Weight,class Index>
void PrepareWeightedSkin(BemComponent& component,uint32_t paletteSize) {
    constexpr bool floating=std::is_same_v<Weight,float>;
    constexpr size_t stride=4*(sizeof(Weight)+sizeof(Index));
    auto& h=component.info;
    uint8_t maximum=0;
    for (size_t v=0;v<h.vertex_count;++v) {
        auto* row=component.streams[2].data()+v*stride;
        Weight weights[4];
        Index indices[4];
        std::memcpy(weights,row,sizeof(weights));
        std::memcpy(indices,row+sizeof(weights),sizeof(indices));
        if (!component.skip_validation) {
            if constexpr (floating) {
                double sum=0;
                for (const auto w:weights) {
                    CheckData(w>=0 && std::isfinite(w),"Invalid skin weight");
                    sum+=w;
                }
                CheckData(sum>0,"No active skin weights");
                if (std::abs(sum-1)>4*std::numeric_limits<float>::epsilon()) {
                    for (auto& w:weights) w=static_cast<float>(w/sum);
                    std::memcpy(row,weights,sizeof(weights));
                }
            } else {
                const uint32_t sum=uint32_t(weights[0])+weights[1]+weights[2]+weights[3];
                CheckData(sum>0,"No active skin weights");
                if (sum!=65535) {
                    const auto largest=std::max_element(std::begin(weights),std::end(weights));
                    int remainder=65535;
                    for (auto& w:weights) {
                        w=static_cast<uint16_t>((uint64_t(w)*65535+sum/2)/sum);
                        remainder-=w;
                    }
                    // Assign the rounding residual to the largest influence.
                    *largest=static_cast<uint16_t>(*largest+remainder);
                    std::memcpy(row,weights,sizeof(weights));
                }
            }
        }
        uint8_t active=0;
        for (size_t k=0;k<4;++k) {
            if (!weights[k]) {
                // Some exporters fill unused lanes with an out-of-range
                // sentinel. Never let that sentinel reach a shader lookup.
                if (indices[k]>=paletteSize) std::memset(row+sizeof(weights)+k*sizeof(Index),0,sizeof(Index));
                continue;
            }
            if (indices[k]>=paletteSize) {
                CheckData(component.skip_validation && paletteSize,"Skin index outside palette");
                indices[k]=0;
                std::memset(row+sizeof(weights)+k*sizeof(Index),0,sizeof(Index));
            }
            h.max_bone=std::max(h.max_bone,uint32_t(indices[k]));
            ++active;
        }
        maximum=std::max(maximum,active);
    }
    if (!component.skip_validation) component.validated_influences=maximum;
}

void PrepareSkin(BemComponent& component,uint32_t paletteSize) {
    auto& h=component.info;
    if (h.stride2==32) return PrepareWeightedSkin<float,uint32_t>(component,paletteSize);
    if (h.stride2==12) return PrepareWeightedSkin<uint16_t,uint8_t>(component,paletteSize);
    // In the 4-byte layout the first lane is the sole, implicit unit weight.
    for (size_t v=0;v<h.vertex_count;++v) {
        auto* row=component.streams[2].data()+v*4;
        if (row[0]>=paletteSize) {
            CheckData(component.skip_validation && paletteSize,"Skin index outside palette");
            row[0]=0;
        }
        h.max_bone=std::max(h.max_bone,uint32_t(row[0]));
        for (size_t k=1;k<4;++k) if (row[k]>=paletteSize) row[k]=0;
    }
    if (!component.skip_validation) component.validated_influences=1;
}

template<class Index>
void PrepareIndices(BemComponent& component) {
    const auto& h=component.info;
    if (h.vertex_count>std::numeric_limits<Index>::max()) return;
    Index last=0;
    for (size_t n=0;n<h.index_count;++n) {
        Index index;
        std::memcpy(&index,component.indices.data()+n*sizeof(Index),sizeof(Index));
        last=std::max(last,index);
    }
    if (last<h.vertex_count) return;
    CheckData(component.skip_validation,"Index outside vertex buffer");
    // A creator preview can still display the valid triangles. Degenerate
    // only the faulty ones without changing submesh offsets or draw counts.
    for (size_t n=0;n<h.index_count;++n) {
        Index index;
        std::memcpy(&index,component.indices.data()+n*sizeof(Index),sizeof(Index));
        if (index<h.vertex_count) continue;
        const size_t start=n-n%3;
        std::memset(component.indices.data()+start*sizeof(Index),0,
            std::min<size_t>(3,h.index_count-start)*sizeof(Index));
    }
}

std::string S(const J& j,size_t limit=256,const std::source_location& location=std::source_location::current()) {
    auto s=j.get<std::string>();
    if(s.empty() || s.size()>limit || s.find('\0')!=s.npos)
        throw std::runtime_error("Invalid string at bem.cpp:"+std::to_string(location.line()));
    return s;
}
void ReadMaterialRenderState(const J& overrides, BemMaterialOverrides* out = nullptr) {
    if (overrides.contains("render_queue")) {
        const auto& value = overrides.at("render_queue");
        Check(value.is_number_integer() &&
              (value.is_number_unsigned() ? value.get<uint64_t>() <= 5000 :
               value.get<int64_t>() >= -1 && value.get<int64_t>() <= 5000),
              "render_queue must be an integer from -1 to 5000");
        if (out) out->render_queue = value.get<int32_t>();
    }
    if (overrides.contains("shader_passes")) {
        const auto& passes = overrides.at("shader_passes");
        Check(passes.is_object() && passes.size() <= kMaxMaterialPassOverrides, "Invalid shader_passes");
        for (auto it = passes.begin(); it != passes.end(); ++it) {
            Check(ValidMaterialPassName(it.key()) && it.value().is_boolean(), "Invalid shader pass name or state");
            if (out) out->shader_passes.emplace_back(it.key(), it.value().get<bool>());
        }
    }
}
std::string Id(const J& j) {
    auto s=S(j,96); Check(std::all_of(s.begin(),s.end(),[](unsigned char c){return
        (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.';}),"Invalid stable ID");
    Check(s[0]!='.' && s[0]!='-' && s[0]!='_',"Invalid stable ID start"); return s;
}
// Section 15 game baseline. Absence is normal for older packages, and malformed
// input is ignored rather than rejected: the field is a label for later repairs
// and must never become a load precondition.
void ReadBaseline(const J& m,BemPackageInfo& info) {
    auto it=m.find("game_baseline");
    if(it==m.end() || !it->is_object() || it->size()!=3) return;
    const auto& b=*it;
    auto text=[&](const char* key) {
        auto entry=b.find(key);
        if(entry==b.end() || !entry->is_string()) return std::string{};
        auto value=entry->get<std::string>();
        if(value.empty() || value.size()>64 || value.find('\0')!=std::string::npos ||
            !std::all_of(value.begin(),value.end(),[](unsigned char c){return c>=0x20 && c<=0x7e;})) return std::string{};
        return value;
    };
    auto windows=text("windows-x64"), android=text("android-arm64");
    int hotfix=-1;
    auto h=b.find("hotfix");
    if(h!=b.end()) {
        if(h->is_number_integer()) {
            auto value=h->get<long long>();
            if(value>=0 && value<=static_cast<long long>(std::numeric_limits<int>::max())) hotfix=static_cast<int>(value);
        } else if(h->is_string()) {
            auto raw=h->get<std::string>();
            if(!raw.empty() && raw.size()<=10 && raw.front()>='0' && raw.front()<='9') {
                int counter=0;
                const auto parsed=std::from_chars(raw.data(),raw.data()+raw.size(),counter);
                if(parsed.ec==std::errc{} && parsed.ptr==raw.data()+raw.size()) hotfix=counter;
            }
        }
    }
    if(windows.empty() || android.empty() || hotfix<0) return;
    info.baseline_windows=windows; info.baseline_android=android; info.baseline_hotfix=hotfix;
}
constexpr auto kPropOffsetCapability = "prop-offsets-v1";

bool ValidPropPath(std::string_view path) {
    if (path.empty() || path.find_first_of("\\\\:")!=path.npos) return false;
    while (true) {
        const auto slash=path.find('/');
        const auto part=path.substr(0,slash);
        if (part.empty() || part=="." || part=="..") return false;
        if (slash==path.npos) return true;
        path.remove_prefix(slash+1);
    }
}

BemPropOffsets ReadPropOffsets(const J& entries) {
    Check(entries.is_array() && !entries.empty() && entries.size()<=64,"Invalid prop offset count");
    BemPropOffsets offsets;
    std::map<std::string,std::set<std::string>> selectors;
    auto readVector=[](const J& values,auto& output) {
        Check(values.is_array() && values.size()==output.size(),"Invalid prop offset vector length");
        for (size_t i=0;i<output.size();++i) {
            Check(values[i].is_number(),"Expected numeric prop offset component");
            output[i]=values[i].get<float>();
            Check(std::isfinite(output[i]),"Non-finite prop offset component");
        }
    };
    for (const auto& entry:entries) {
        Check(entry.is_object() && (entry.contains("translation") || entry.contains("rotation")),
            "Prop offset requires translation or rotation");
        BemPropOffset offset;
        offset.anchor_path=S(entry.at("anchor_path"),4096);
        Check(ValidPropPath(offset.anchor_path),"Invalid prop anchor path");
        if (entry.contains("prop_name")) {
            offset.prop_name=S(entry.at("prop_name"));
            Check(ValidPropPath(offset.prop_name) && offset.prop_name.find('/')==std::string::npos &&
                !offset.prop_name.ends_with("(Clone)"),"Invalid prop name");
        }
        auto& names=selectors[offset.anchor_path];
        Check(!names.contains("") && (!offset.prop_name.empty() || names.empty()) &&
            names.insert(offset.prop_name).second,"Overlapping prop offset selectors");
        if (entry.contains("translation")) readVector(entry.at("translation"),offset.translation);
        if (entry.contains("rotation")) {
            readVector(entry.at("rotation"),offset.rotation);
            float norm=0.f;
            for (float value:offset.rotation) norm+=value*value;
            Check(std::abs(norm-1.f)<=0.001f,"Prop offset rotation must be a unit quaternion");
        }
        offsets.push_back(std::move(offset));
    }
    return offsets;
}

BemRootOffset ReadRootOffset(const J& manifest, bool skip_validation = false) {
    BemRootOffset result;
    const char* key = manifest.contains("root_offset") ? "root_offset" : (manifest.contains("visual_root_offset") ? "visual_root_offset" : nullptr);
    if (!key) return result;
    const auto& p = manifest.at(key);
    if (!p.is_object() || !p.contains("path")) {
        if (!skip_validation) throw std::runtime_error("Invalid root offset format");
        return result;
    }
    result.path = p.at("path").get<std::string>();
    if (!ValidVisualPath(result.path)) {
        if (!skip_validation) throw std::runtime_error("Invalid root offset path");
        return result;
    }
    float squared = 0.0f;
    if (p.contains("translation") && p.at("translation").is_array() && p.at("translation").size() == 3) {
        const auto& arr = p.at("translation");
        for (size_t i = 0; i < 3; ++i) {
            float f = arr[i].get<float>();
            if (!std::isfinite(f)) {
                if (!skip_validation) throw std::runtime_error("Nonfinite root translation");
                f = 0.0f;
            }
            result.translation[i] = f;
            squared += f * f;
        }
    } else if (p.contains("translation_bits") && p.at("translation_bits").is_array() && p.at("translation_bits").size() == 3) {
        const auto& arr = p.at("translation_bits");
        for (size_t i = 0; i < 3; ++i) {
            uint32_t bits = arr[i].get<uint32_t>();
            float f = 0.0f;
            std::memcpy(&f, &bits, sizeof(float));
            if (!std::isfinite(f)) {
                if (!skip_validation) throw std::runtime_error("Nonfinite root translation bits");
                f = 0.0f;
            }
            result.translation[i] = f;
            squared += f * f;
        }
    } else {
        if (!skip_validation) throw std::runtime_error("root_offset missing translation");
    }
    const float max_squared = skip_validation ? 1.0f : 0.040001f;
    if (squared > max_squared) {
        if (!skip_validation) throw std::runtime_error("Root offset translation exceeds maximum limit (0.2m)");
        float len = std::sqrt(squared);
        if (len > 1e-4f) {
            float scale = std::sqrt(max_squared) / len;
            result.translation[0] *= scale;
            result.translation[1] *= scale;
            result.translation[2] *= scale;
        }
    }
    return result;
}

uint32_t Crc(std::string_view s) {
    uint32_t n=0xffffffff;
    for(auto b:s) { n^=static_cast<uint8_t>(b); for(int i=0;i<8;++i) n=(n>>1)^(0xedb88320u & (0u-(n&1))); }
    return n^0xffffffff;
}
#include "bem_targets.inc"
using ChoiceTable=std::map<std::string,std::set<std::string>>;
void Condition(const J& node,const ChoiceTable& groups,const std::set<std::string>* earlier=nullptr,unsigned depth=0) {
    Check(depth<=16,"Condition exceeds depth 16");
    if(node.is_boolean()) return;
    Check(node.is_object() && node.size()==1,"Invalid condition node");
    auto item=node.begin(); const auto kind=item.key(); const auto& value=item.value();
    if(kind=="eq") {
        Check(value.is_array() && value.size()==2,"eq needs group and choice");
        auto group=Id(value[0]),choice=Id(value[1]);auto found=groups.find(group);
        Check(found!=groups.end() && found->second.contains(choice),"Condition references missing choice");
        if(earlier) Check(earlier->contains(group),"available_when must reference an earlier group");
    } else if(kind=="all"||kind=="any") {
        Check(value.is_array() && !value.empty() && value.size()<=32,"Invalid condition operands");
        for(const auto& child:value) Condition(child,groups,earlier,depth+1);
    } else if(kind=="not") Condition(value,groups,earlier,depth+1);
    else Check(false,"Unsupported condition");
}
bool Evaluate(const J& node,const std::map<std::string,std::string>& effective) {
    if(node.is_boolean()) return node.get<bool>();
    auto item=node.begin(); const auto& value=item.value();
    if(item.key()=="eq") {auto found=effective.find(value[0].get<std::string>());
        return found!=effective.end() && found->second==value[1].get<std::string>();}
    if(item.key()=="all") return std::all_of(value.begin(),value.end(),[&](const J& child){return Evaluate(child,effective);});
    if(item.key()=="any") return std::any_of(value.begin(),value.end(),[&](const J& child){return Evaluate(child,effective);});
    return !Evaluate(value,effective);
}
using ParameterTicks=std::map<std::string,uint32_t>;
ParameterTicks ParseParameters(const J& definitions,std::string_view requested,std::string* canonical=nullptr) {
    ParameterTicks saved,result;
    while(!requested.empty()) {
        const auto end=requested.find('&'); const auto token=requested.substr(0,end); const auto colon=token.find(':');
        Check(colon!=token.npos && colon>0 && colon+1<token.size() && token.find(':',colon+1)==token.npos,"Invalid parameter selection");
        auto id=Id(J(std::string(token.substr(0,colon)))); const auto text=token.substr(colon+1);
        uint32_t tick=0; const auto parsed=std::from_chars(text.data(),text.data()+text.size(),tick);
        Check(parsed.ec==std::errc{} && parsed.ptr==text.data()+text.size(),"Parameter value must be an unsigned integer tick");
        Check(saved.emplace(id,tick).second,"Duplicate parameter selection");
        requested=end==requested.npos?std::string_view{}:requested.substr(end+1);
        Check(end==std::string_view::npos || !requested.empty(),"Trailing parameter separator");
    }
    if(canonical) canonical->clear();
    for(const auto& parameter:definitions) {
        const auto id=parameter.at("id").get<std::string>();
        const auto tick=saved.contains(id)?saved.at(id):U(parameter.at("default"));
        const auto min=U(parameter.at("min")),max=U(parameter.at("max")),step=U(parameter.at("step"));
        Check(tick>=min && tick<=max && (tick-min)%step==0,"Parameter tick is outside range or step");
        result.emplace(id,tick);
        if(canonical) { if(!canonical->empty()) *canonical+='&'; *canonical+=id+":"+std::to_string(tick); }
    }
    for(const auto& [id,_]:saved) Check(result.contains(id),"Unknown parameter");
    return result;
}
constexpr auto kMaterialParameterCapability = "material-parameter-bindings-v1";

void ResolveDrawMaterialParameters(const J& bindings, const J& parameters,
                                   const ParameterTicks& ticks, BemMaterialOverrides* output = nullptr) {
    Check(bindings.is_object() && !bindings.empty(), "Invalid material_parameter_bindings");
    std::set<std::string> properties;
    auto endpoint = [](const J& value, float low, float high) {
        Check(value.is_number(), "Material parameter endpoint must be numeric");
        const auto number = value.get<double>();
        Check(std::isfinite(number) && number >= low && number <= high,
              "Material parameter endpoint is out of range");
        return static_cast<float>(number);
    };
    auto write = [](auto& entries, const std::string& key, const auto& value) {
        const auto found = std::find_if(entries.begin(), entries.end(),
            [&](const auto& entry) { return entry.first == key; });
        if (found == entries.end()) entries.emplace_back(key, value);
        else found->second = value;
    };
    for (const auto& [kind, entries] : bindings.items()) {
        const bool color = kind == "colors";
        Check((color || kind == "floats") && entries.is_object() && !entries.empty() &&
              entries.size() <= (color ? 16u : 32u), "Invalid material parameter property group");
        for (const auto& [property, binding] : entries.items()) {
            Check(ValidOverrideProperty(property, false) && properties.insert(property).second,
                  "Invalid or duplicate material parameter property");
            Check(binding.is_object() && binding.size() == 2, "Invalid material parameter binding");
            const auto id = Id(binding.at("parameter"));
            const auto parameter = std::find_if(parameters.begin(), parameters.end(),
                [&](const J& entry) { return entry.at("id") == id; });
            Check(parameter != parameters.end(), "Unknown material parameter: " + id);
            const auto& range = binding.at("range");
            Check(range.is_array() && range.size() == 2, "Material parameter range requires two endpoints");
            const auto min = U(parameter->at("min")), max = U(parameter->at("max"));
            const float weight = static_cast<float>(ticks.at(id) - min) / static_cast<float>(max - min);
            if (color) {
                Check(range[0].is_array() && range[0].size() == 4 &&
                      range[1].is_array() && range[1].size() == 4, "Material parameter color requires RGBA");
                std::array<float,4> result{};
                for (size_t channel = 0; channel < result.size(); ++channel) {
                    const float from = endpoint(range[0][channel], 0.f, 8.f);
                    const float to = endpoint(range[1][channel], 0.f, 8.f);
                    result[channel] = std::lerp(from, to, weight);
                }
                if (output) write(output->colors, property, result);
            } else {
                const float from = endpoint(range[0], -128.f, 128.f);
                const float to = endpoint(range[1], -128.f, 128.f);
                if (output) write(output->floats, property, std::lerp(from, to, weight));
            }
        }
    }
}
static size_t ZipReadFunc(void *pOpaque, mz_uint64 file_ofs, void *pBuf, size_t n) {
    auto* read_fn = static_cast<const std::function<std::vector<uint8_t>(uint64_t, size_t)>*>(pOpaque);
    if (!read_fn || !(*read_fn)) return 0;
    auto bytes = (*read_fn)(file_ofs, n);
    if (bytes.empty()) return 0;
    std::memcpy(pBuf, bytes.data(), bytes.size());
    return bytes.size();
}

template<class Fn> void VisitPayloadReferences(const J& value,const Fn& visit) {
    if(value.is_object()) {
        for(const auto& [key,item]:value.items()) {
            if(key=="payload") visit(item);
            else VisitPayloadReferences(item,visit);
        }
    } else if(value.is_array()) {
        for(const auto& item:value) VisitPayloadReferences(item,visit);
    }
}
J ParseManifest(std::string_view json) {
    std::vector<std::set<std::string>> keys;
    auto callback=[&](int depth,J::parse_event_t event,J& value) {
        Check(depth<=48,"Manifest nesting exceeds 48");
        if(event==J::parse_event_t::object_start) keys.emplace_back();
        if(event==J::parse_event_t::key) Check(keys.back().insert(value.get<std::string>()).second,"Duplicate manifest key");
        if(event==J::parse_event_t::object_end) keys.pop_back();
        return true;
    };
    return J::parse(json.begin(),json.end(),callback);
}

struct Container {
    bool manifestOnly=false;
    bool skip_validation=false;
    bool loading_optimization=false;
    // Texture payloads are described, not read; their decoded bytes are
    // excluded from consumer counts and from the load-plan reservation.
    bool deferTextures=false;
    bool runtime=false;
    void Validate(bool ok,std::string_view message) const { if(!skip_validation) Check(ok,message); }
    void ValidateData(bool ok,std::string_view message) const { if(!skip_validation) CheckData(ok,message); }
    // 2.0 can carry either the fixed 1.0 mesh/index layout or option-driven
    // draws. Neither the selection syntax nor skeleton presence follows from
    // the header minor alone.
    uint16_t major=1,minor=0;
    bool usesOptions=false;
    bool Since(uint16_t version) const { return major==2 || minor>=version; }
    Limits limits=LimitsFor(0);
    void ConfigureLimits() {
        limits=LimitsFor(major==2 ? 6 : minor);
        if(runtime || skip_validation) {
            // Candidate lists live in the bounded manifest. Texture masks
            // still have exactly 64 bits on both backends.
            limits.choices=SIZE_MAX; limits.rules=SIZE_MAX; limits.textures=kMaxBemTextures;
        }
        if(skip_validation) { limits.budget=UINT64_MAX; limits.directory=UINT32_MAX; }
    }
    BemLoadStats* stats=nullptr;
    // BEM 1.2: target component -> bone index -> alias names.
    std::vector<std::map<uint32_t,std::vector<std::string>>> boneAliases;
    std::vector<std::map<uint32_t,std::array<std::vector<std::string>,2>>> boneAliasResources;
    std::set<std::string> slotIds;
    std::map<uint32_t,std::string> invalidMorphMeshes;
    std::set<uint32_t> invalidTextures;
    J manifest;
    std::vector<Entry> directory;
    std::function<std::vector<uint8_t>(uint64_t,size_t)> read;
    BemPackageInfo info;
    J parameters=J::array();
    bool is_zip = false;
    mz_zip_archive zip{};
    std::vector<int> zip_payload_file_indices;
    std::string zip_prefix;
    std::map<std::string, mz_uint> zipAssets;
    ~Container() {
        if (is_zip) {
            mz_zip_reader_end(&zip);
        }
    }
    void Open(uint64_t size) {
        Check(size >= 4, "Invalid BEM file size");
        // Read the whole header, not just the 8-byte signature: the version check below
        // inspects every field, and a short probe would copy uninitialised heap bytes.
        auto probe = read(0, std::min<uint64_t>(size, sizeof(Header)));
        Check(probe.size() >= 4, "Cannot read package signature");

        if (probe.size() >= 8 && std::memcmp(probe.data(), "BEM\0PKG\0", 8) == 0) {
            Check(size>=sizeof(Header),"Invalid BEM file size");
            Validate(size<=2ull*1024*MiB,"Invalid BEM file size");
            Header h{}; std::memcpy(&h,probe.data(),sizeof(h));
            Check(Supported(h.major,h.minor) && h.size==sizeof(h) && !h.flags,
                "Only BEM 1.0 through 1.6 and 2.0 packages are supported");
            major=h.major; minor=h.minor; ConfigureLimits();
            Check(h.file==size && h.manifest>0 && h.manifest<=size-sizeof(h) &&
                uint64_t(h.count)<=(size-sizeof(h)-h.manifest)/sizeof(Entry),"Invalid BEM directory sizes");
            Validate(h.manifest<=4*MiB && h.count<=limits.directory,"Invalid BEM directory sizes");
            if(manifestOnly) Check(h.count<=65536 && h.manifest<=16*MiB,"Management metadata exceeds limit");
            auto json=read(sizeof(h),static_cast<size_t>(h.manifest));
            manifest=ParseManifest({reinterpret_cast<const char*>(json.data()),json.size()});
            if(manifestOnly) {
                directory.resize(h.count);
                if(Since(6)) {
                    auto table=read(sizeof(h)+h.manifest,h.count*sizeof(Entry));
                    Check(table.size()==h.count*sizeof(Entry),"Truncated payload directory");
                    if(!table.empty()) std::memcpy(directory.data(),table.data(),table.size());
                }
                Metadata(); return;
            }
            auto table=read(sizeof(h)+h.manifest,h.count*sizeof(Entry)); directory.resize(h.count);
            if(!table.empty()) std::memcpy(directory.data(),table.data(),table.size());
            uint64_t end=sizeof(h)+h.manifest+table.size();
            for(const auto& e:directory) {
                Check(e.codec<=1 && !e.reserved && e.offset==end && e.stored>0 &&
                    e.decoded>0 && e.stored<=size-end,"Invalid payload extent/codec/budget");
                Validate(e.decoded<=limits.budget,"Payload exceeds decoded budget");
                Check(e.codec || e.stored==e.decoded,"Raw payload size differs"); end+=e.stored;
            }
            Check(end==size,"Trailing or missing BEM bytes");
            Metadata();
            return;
        }

        if (probe[0] == 'P' && probe[1] == 'K' && probe[2] == 3 && probe[3] == 4) {
            is_zip = true;
            std::memset(&zip, 0, sizeof(zip));
            zip.m_pRead = ZipReadFunc;
            zip.m_pIO_opaque = &this->read;
            Check(mz_zip_reader_init(&zip, size, 0) != 0, "Corrupt or invalid ZIP package");

            mz_uint num_files = mz_zip_reader_get_num_files(&zip);
            int manifest_file_index = -1;
            bool has_bem_files = false;
            for (mz_uint i = 0; i < num_files; ++i) {
                mz_zip_archive_file_stat stat;
                if (!mz_zip_reader_file_stat(&zip, i, &stat)) continue;
                std::string name(stat.m_filename);
                for (char& c : name) if (c == '\\') c = '/';
                if (name.size() >= 4 && (name.ends_with(".bem") || name.ends_with(".BEM"))) {
                    has_bem_files = true;
                }
                if (name == "manifest.json") {
                    manifest_file_index = static_cast<int>(i);
                    zip_prefix.clear();
                } else if (name.ends_with("/manifest.json") && manifest_file_index < 0) {
                    auto first_slash = name.find('/');
                    if (first_slash != std::string::npos && first_slash == name.rfind('/')) {
                        manifest_file_index = static_cast<int>(i);
                        zip_prefix = name.substr(0, first_slash + 1);
                    }
                }
            }
            Check(manifest_file_index >= 0, has_bem_files ? 
                "ZIP contains BEM bundle members, not a single BEM model manifest" : 
                "ZIP package is missing manifest.json");

            mz_zip_archive_file_stat manifestStat{};
            Check(mz_zip_reader_file_stat(&zip,manifest_file_index,&manifestStat) && manifestStat.m_uncomp_size &&
                manifestStat.m_uncomp_size<=SIZE_MAX && manifestStat.m_uncomp_size<=size_t(16*MiB), "Invalid ZIP manifest size");
            std::string manifest_str(static_cast<size_t>(manifestStat.m_uncomp_size),'\0');
            Check(mz_zip_reader_extract_to_mem(&zip,manifest_file_index,manifest_str.data(),manifest_str.size(),0),
                "Failed to extract manifest.json from ZIP");
            manifest=ParseManifest(manifest_str);

            // A ZIP container carries no binary header, so the minor version must come from
            // the manifest: an explicit format_version wins, otherwise the presence of
            // version-specific fields decides, and declared capabilities can only raise it.
            // The default used to be 1, which rejected every BEM 1.0 package because 1.x
            // manifests are then required to carry option_groups.
            minor = 0;
            if (manifest.contains("format_version")) {
                const auto fv=manifest.at("format_version").get<std::string>();
                if(fv=="2.0") major=2;
                else {
                    Check(fv.size()==3 && fv.starts_with("1.") && fv[2]>='0' && fv[2]<='6',
                        "Unsupported BEM ZIP format version");
                    minor=static_cast<uint16_t>(fv[2]-'0');
                }
            } else if(manifest.value("schema",0)==2) {
                major=2;
            } else {
                if (manifest.contains("option_groups")) minor = std::max<uint16_t>(minor, 1);
                if (manifest.contains("texture_slots")) minor = std::max<uint16_t>(minor, 2);
                if (manifest.contains("parameters") || manifest.contains("mesh_deformations"))
                    minor = std::max<uint16_t>(minor, 3);
                if (manifest.contains("resources") || (manifest.contains("target") && manifest.at("target").contains("resources")))
                    minor = std::max<uint16_t>(minor, 4);
                if (manifest.contains("root_offset") || manifest.contains("drivers"))
                    minor = std::max<uint16_t>(minor, 5);
                if (manifest.contains("target") && (manifest["target"].contains("skeletons") ||
                    manifest["target"].contains("prop_offsets")))
                    minor = std::max<uint16_t>(minor, 6);
            }
            if (major==1 && manifest.contains("required_capabilities") && manifest["required_capabilities"].is_array()) {
                for (const auto& cap : manifest["required_capabilities"]) {
                    // Both the documented capability names and the early prototype spellings
                    // are honoured here; Metadata() keeps validating against the documented set.
                    if (cap == "material-overrides-v1" || cap == kMaterialRenderStateCapability || cap == "root-offset-v1" || cap == "dynamic-drivers-v1" || cap == kMaterialParameterCapability)
                        minor = std::max<uint16_t>(minor, 5);
                    else if (cap == "skeleton-v1" || cap == "skeleton-animation-retarget-v1" ||
                             cap == kPropOffsetCapability)
                        minor = std::max<uint16_t>(minor, 6);
                    else if (cap == "multi-resource-targets" || cap == "static-meshes" ||
                             cap == "multi-resource-v1" || cap == "static-mesh-v1")
                        minor = std::max<uint16_t>(minor, 4);
                    else if (cap == "body-parameters" || cap == "mesh-position-deltas" || cap == "option-morphs-v1")
                        minor = std::max<uint16_t>(minor, 3);
                    else if (cap == "texture-slots" || cap == "resource-bone-aliases")
                        minor = std::max<uint16_t>(minor, 2);
                    else if (cap == "composable-options" || cap == "keep-material-textures")
                        minor = std::max<uint16_t>(minor, 1);
                }
            }
            ConfigureLimits();

            // Numbered payloads are the ZIP directory. Do not infer its end
            // from geometry: precompiled prefabs, extension data and audio
            // are independently addressable, including plan-only packages.
            std::map<uint32_t,mz_uint> payloads;
            for (mz_uint i=0;i<num_files;++i) {
                mz_zip_archive_file_stat stat;
                if(!mz_zip_reader_file_stat(&zip,i,&stat) || stat.m_is_directory) continue;
                std::string name(stat.m_filename);
                std::replace(name.begin(),name.end(),'\\','/');
                if(!name.starts_with(zip_prefix)) continue;
                name.erase(0,zip_prefix.size());
                if(name=="preview.png" || name.starts_with("ui/")) {
                    Check(zipAssets.emplace(name,i).second,"Duplicate package asset");
                    continue;
                }
                if(!name.ends_with(".bin")) continue;
                auto digits=std::string_view(name);
                if(digits.starts_with("payloads/")) digits.remove_prefix(9);
                digits.remove_suffix(4);
                uint32_t id=0;
                const auto end=digits.data()+digits.size();
                const auto result=std::from_chars(digits.data(),end,id);
                if(result.ec!=std::errc{} || result.ptr!=end) continue;
                Check(id<limits.directory && id<std::max(65536u,num_files),"ZIP payload index exceeds directory");
                Check(payloads.emplace(id,i).second,"Duplicate ZIP payload number");
            }
            if(zipAssets.size()>zipAssets.count("preview.png"))
                Check(zipAssets.contains("ui/index.html"),"Missing ui/index.html");
            const size_t count=payloads.empty()?0:size_t(payloads.rbegin()->first)+1;
            if(!runtime && major==2) Check(count==payloads.size(),"Missing numbered ZIP payload");
            directory.resize(count);
            zip_payload_file_indices.resize(count,-1);
            for(const auto& [id,idx]:payloads) {
                mz_zip_archive_file_stat stat{};
                Check(mz_zip_reader_file_stat(&zip,idx,&stat) && stat.m_uncomp_size>0 &&
                    stat.m_uncomp_size<=limits.budget && stat.m_uncomp_size<=SIZE_MAX,"Invalid ZIP payload size");
                directory[id]={0,0,idx,stat.m_comp_size,stat.m_uncomp_size};
                zip_payload_file_indices[id]=static_cast<int>(idx);
            }
            Metadata();
            return;
        }

        Check(false, "Unrecognized package signature; expected BEM binary or ZIP package");
    }
    // Fixed texture index, or {"slot":id} (BEM 1.2) resolved per selection.
    void TextureRefs(const J& refs,const std::string& message) const {
        std::set<uint32_t> fixed; std::set<std::string> named;
        for(const auto& ref:refs) {
            if(ref.is_object()) {Check(Since(2) && ref.size()==1,message);
                auto slot=Id(ref.at("slot"));Check(slotIds.contains(slot) && named.insert(slot).second,message);}
            else {
                const auto id=U(ref);
                // Recheck the chosen texture list with its owning component.
                if(!runtime) Check(id<manifest.at("textures").size() && fixed.insert(id).second,message);
            }
        }
    }
    uint32_t RuntimeVertexCount(const J& mesh) const {
        // Extra whole vertices are usable when *all* streams agree. Never
        // truncate a longer stream or invent missing bytes for a short one.
        const auto declared=DataU(mesh.at("vertex_count"));
        CheckData(declared>0,"Missing vertex count");
        uint32_t available=0;
        for(const auto& stream:mesh.at("streams")) {
            const auto id=U(stream.at("payload")),stride=DataU(stream.at("stride"));
            CheckData(id<directory.size() && stride>0,"Invalid stream payload or stride");
            const auto bytes=directory[id].decoded;
            CheckData(bytes<=INT32_MAX && bytes%stride==0,"Invalid vertex stream byte length");
            const auto count=static_cast<uint32_t>(bytes/stride);
            CheckData(count>=declared && (!available || count==available),"Vertex stream counts disagree");
            available=count;
        }
        return available;
    }
    void ReadPrefabPlan() {
        auto& m=manifest;
        if(const auto plan=m.find("prefab_plan");plan!=m.end()) {
            const bool recognizable=plan->is_object() && plan->contains("version") && plan->at("version")==1 &&
                plan->contains("entries") && plan->at("entries").is_array();
            if(!runtime) Check(recognizable,"Invalid prefab_plan version or entries");
            if(recognizable) {
                // Operations stay opaque to the container. Runtime consumers
                // validate individual members on access so a missing optional
                // asset cannot disable an otherwise independent renderer.
                if(!runtime) VisitPayloadReferences(*plan,[&](const J& reference) {
                    const auto id=U(reference);
                    Check(id<directory.size() && directory[id].decoded,"Missing prefab plan payload");
                });
                if(!plan->at("entries").empty()) info.prefab_plan_json=plan->dump();
                const auto global=[](const J& entry) {
                    return entry.is_object() && entry.contains("scope") && entry.at("scope")=="global";
                };
                info.global_scope=global(*plan);
                bool local=false,events=false;
                for (const auto& entry:plan->at("entries")) if (entry.is_object()) {
                    info.global_scope|=global(entry);
                    info.prefab_bundle|=entry.contains("bundle") && entry.at("bundle").is_object();
                    if (!PrefabOnDevice(entry)) continue;
                    events|=entry.contains("events") && entry.at("events").is_object();
                    for (auto key:{"nodes","operations","cloth"}) {
                        if (auto changes=entry.find(key);changes!=entry.end() && changes->is_array())
                            local|=std::any_of(changes->begin(),changes->end(),PrefabOnDevice);
                    }
                }
                info.prefab_extension=(local || events) && !info.prefab_bundle;
                for (auto key:{"meshes","appearances","component_rules"})
                    if (m.contains(key) && !m.at(key).empty()) info.prefab_extension=false;
                info.events_only=info.prefab_extension && events && !local;
            }
        }
        auto& target=m.at("target");
        Check(target.is_object(),"Invalid prefab target");
        if(!target.contains("resources") && target.contains("character_id")) {
            const auto id=Id(target.at("character_id"));
            if(!target.contains("world_resource")) target["world_resource"]=id+"_postmodel";
            if(!target.contains("ui_resource")) target["ui_resource"]=id+"_uimodel";
        }
        // An attachment-only work has no dummy source mesh, draw or payload.
        if(!target.contains("components")) target["components"]=J::array();
        for(const char* field:{"required_capabilities","meshes","textures"})
            if(!m.contains(field)) m[field]=J::array();
        if(!m.contains("appearances")) {
            if(!m.contains("option_groups")) m["option_groups"]=J::array();
            if(!m.contains("component_rules") && target.at("components").empty())
                m["component_rules"]=J::array();
        }
    }
    void Metadata() {
        const auto& m=manifest;
        info.manifest_json=m.dump();
        const auto drivers=m.find("drivers");
        info.has_drivers=drivers!=m.end() && drivers->is_array() && !drivers->empty();
        Check(U(m.at("schema"))==major,"Unknown manifest schema");
        info.major=major;
        if(major==2) ReadPrefabPlan();
        usesOptions=major==2 ? !m.contains("appearances") : minor!=0;
        info.package_id=Id(m.at("package_id")); info.name=S(m.at("name")); info.author=S(m.at("author"));
        info.version=S(m.at("version")); info.minor=minor;
        ReadBaseline(m,info);
        for(const auto* field:{"preview","ui"}) if(m.contains(field)){
            Check(!is_zip,"ZIP assets must use preview.png and ui/ entries");
            const auto id=U(m.at(field));
            Check(id<directory.size(),"Invalid package asset payload");
            const auto limit=std::string_view(field)=="preview"?8u:512u;
            Check(directory[id].decoded<=limit*1024*1024,"Package asset exceeds size limit");
        }
        Check(m.contains("option_groups")==usesOptions,"BEM version/manifest mismatch");
        if(usesOptions) Check(!m.contains("appearances") && !m.contains("default_appearance_id"),
            "BEM 1.1 must not enumerate fixed appearances");
        if(!usesOptions) info.default_appearance=Id(m.at("default_appearance_id"));
        std::set<std::string> caps{"native-materials","palette-u8","indices-u32","fixed-appearances","texture-astc","composable-options","keep-material-textures"};
        if(Since(2)) caps.insert({"texture-slots","resource-bone-aliases"});
        if(Since(3)) caps.insert({"body-parameters","mesh-position-deltas","option-morphs-v1"});
        if(Since(4)) caps.insert({"multi-resource-targets","static-meshes"});
        if(Since(5)) caps.insert({"material-overrides-v1", kMaterialRenderStateCapability, "root-offset-v1", "dynamic-drivers-v1", kMaterialParameterCapability});
        if(Since(6)) caps.insert({"skeleton-v1", "skeleton-animation-retarget-v1", kPropOffsetCapability});
        if(major==2) caps.insert("prefab-assembly-v1");
        bool composable=false,fixed=false,keepTextureCapability=false,slotCapability=false,aliasCapability=false;
        std::set<std::string> declared;
        for(const auto& c:m.at("required_capabilities")) {auto cap=S(c);Validate(caps.contains(cap),"Unsupported required capability");
            Validate(declared.insert(cap).second,"Duplicate required capability");
            composable|=cap=="composable-options";fixed|=cap=="fixed-appearances";
            keepTextureCapability|=cap=="keep-material-textures";
            slotCapability|=cap=="texture-slots";aliasCapability|=cap=="resource-bone-aliases";}
        Validate(usesOptions?(composable || major==2)&&!fixed:!composable,"BEM capability/version mismatch");
        const auto& t=m.at("target");
        if(major==1) {
            Validate(S(t.at("platform"))=="windows-x64","Unsupported target platform");
            Id(t.at("profile_id")); info.revision=Id(t.at("revision"));
        } else if(auto revision=t.find("revision");revision!=t.end() && revision->is_string()) {
            info.revision=revision->get<std::string>();
        }
        // The target structure, not the header minor version, picks the parsing
        // route: 1.5 extends 1.3, and the 1.4 explicit resource targets remain an
        // optional branch that only applies when the target actually carries them.
        const bool explicit_targets=t.contains("resources");
        if(explicit_targets) {
            Check(major==2 || declared.contains("multi-resource-targets"),"Multi-resource capability is required");
            ReadResourceTargets(t,info,runtime);
            if (major==2 && !info.global_scope) info.global_scope=SharedEffectEdits(m,info);
            const bool hasStatic=std::any_of(info.component_static.begin(),info.component_static.end(),[](bool value){return value;});
            Check(!hasStatic || declared.contains("static-meshes"),"Static mesh capability is required");
        } else {
            Check(!t.contains("kind") && !t.contains("id"),"Mixed target structure");
            Check(!declared.contains("multi-resource-targets") && !declared.contains("static-meshes"),"Resource capability without explicit resource targets");
            info.character_id=Id(t.at("character_id")); info.target_id=info.character_id;
            info.world_resource=Id(t.at("world_resource")); info.ui_resource=Id(t.at("ui_resource"));
            Validate(info.world_resource!=info.ui_resource,"Duplicate resource roots");
            for(const char* platform:{"windows-x64","android-arm64"}) for(const auto* root:{&info.world_resource,&info.ui_resource})
                info.resource_keys.push_back(std::string(platform)+":"+*root);
        }
        const auto& cs=t.at("components");
        Check(cs.is_array() && (!cs.empty() || info.HasPrefabPlan()) && cs.size()<=INT32_MAX,"Invalid target components");
        Validate(runtime || cs.size()<=kMaxBemComponents,"Invalid target components");
        std::set<std::string> names; bool hasAliases=false; boneAliases.assign(cs.size(),{}); boneAliasResources.assign(cs.size(),{});
        for(size_t i=0;i<cs.size();++i) {
            const auto& c=cs[i]; auto name=S(c.at("mesh_name"));
            const auto count=major==2 && !c.contains("original_index_count") ? 0u : U(c.at("original_index_count"));
            Check(U(c.at("id"))==i && (count || major==2),"Invalid target identity");
            Validate(names.insert(explicit_targets?info.component_resources[i]+":"+name:name).second &&
                (runtime || major==2 || count%3==0),"Invalid target identity");
            if(!explicit_targets) Check(!c.contains("renderer_kind") && !c.contains("resource") && !c.contains("renderer_path"),"Resource components require explicit resource targets");
            Check(c.at("bone_names").is_array() && c.at("materials").is_array(),"Invalid target donor tables");
            Check(c.at("bone_names").size()<=INT32_MAX && c.at("materials").size()<=INT32_MAX,"Invalid target donor tables");
            Validate(runtime || (c.at("bone_names").size()<=65536 && c.at("materials").size()<=256),"Invalid target donor tables");
            if(c.contains("bone_name_aliases")) {
                const auto& aliases=c.at("bone_name_aliases"); Check(aliases.is_array(),"Invalid bone name aliases");
                std::set<std::pair<uint32_t,std::string>> seen;
                for(const auto& alias:aliases) {
                    Check(alias.is_object() && alias.size()==3,"Invalid bone name alias");
                    auto index=U(alias.at("index")); auto resource=S(alias.at("resource")); auto aliasName=S(alias.at("name"));
                    Check(index<c.at("bone_names").size() && (resource=="world"||resource=="ui") &&
                        seen.emplace(index,resource).second && c.at("bone_names").at(index)!=aliasName,"Invalid bone name alias");
                    boneAliases[i][index].push_back(aliasName);
                    boneAliasResources[i][index][resource=="world"?0:1].push_back(aliasName); hasAliases=true;
                }
            }
            info.component_names.push_back(name); info.original_counts.push_back(count);
            if(!explicit_targets) info.component_static.push_back(false);
        }
        // Supported requirements may be a superset of the features actually used.
        Validate(!hasAliases || aliasCapability,"Bone name alias capability mismatch");
        if (t.contains("prop_offsets")) {
            Check(Since(6) && declared.contains(kPropOffsetCapability),"Prop offsets require prop-offsets-v1");
            const auto& resources=t.at("prop_offsets");
            Check(resources.is_object() && !resources.empty(),"Invalid prop offset resources");
            for (const auto& [id,entries]:resources.items()) {
                const bool known=explicit_targets?
                    std::any_of(info.resources.begin(),info.resources.end(),[&](const auto& r){return r.id==id;}):
                    id==info.world_resource || id==info.ui_resource;
                Check(known,"Unknown prop offset resource: "+id);
                ReadPropOffsets(entries);
            }
        }
        if (Since(6) && !t.contains("skeletons") && (major==2 || t.contains("prop_offsets")))
            for (const auto& component:cs)
                Check(!component.contains("bone_paths") && !component.contains("bind_space"),
                    "Skeleton palettes require target.skeletons");
        if(Since(6) && (t.contains("skeletons") || (major==1 && (!t.contains("prop_offsets") ||
            declared.contains("skeleton-v1") || declared.contains("skeleton-animation-retarget-v1"))))) {
            Check(declared.contains("skeleton-v1"),"BEM 1.6 skeleton data requires skeleton-v1");
            const auto& skeletons=t.at("skeletons"); Check(skeletons.is_object(),"Invalid target skeletons");
            std::vector<std::string> resourceIds;
            if(explicit_targets) for(const auto& resource:info.resources) resourceIds.push_back(resource.id);
            else {
                resourceIds={info.world_resource,info.ui_resource};
                // A 2.0 character can supply a rig for just one hierarchy.
                // The absent role must never inherit the other role's palette.
                if(major==2)
                    std::erase_if(resourceIds,[&](const auto& id){return !skeletons.contains(id);});
            }
            std::set<std::string> requiredSkeletons;
            for(size_t i=0;i<cs.size();++i) if(!cs[i].at("bone_names").empty()) {
                if(explicit_targets) requiredSkeletons.insert(info.component_resources[i]);
                else requiredSkeletons.insert(resourceIds.begin(),resourceIds.end());
            }
            Check(skeletons.size()==requiredSkeletons.size(),"BEM 1.6 skeleton resource count differs");
            std::map<std::string,std::set<std::string>> skeletonPaths;
            bool needsAnimation=false;
            for(const auto& resourceId:requiredSkeletons) {
                Check(skeletons.contains(resourceId),"BEM 1.6 skeleton resource is missing");
                const auto& skeleton=skeletons.at(resourceId);
                Check(skeleton.is_object() && S(skeleton.at("coordinate_system"))=="unity-y-up-left-handed",
                    "Invalid skeleton coordinate system");
                const auto root=S(skeleton.at("root_path"),4096);
                const auto& nodes=skeleton.at("nodes"); Check(nodes.is_array() && !nodes.empty() && nodes.size()<=65536,
                    "Invalid skeleton node count");
                size_t roots=0,sourceCount=0;
                std::set<std::string> sourcePaths;
                for(const auto& node:nodes) {
                    const auto path=S(node.at("path"),4096);
                    Check(skeletonPaths[resourceId].insert(path).second,"Duplicate skeleton node path");
                    if(node.at("parent").is_null()) { ++roots; Check(path==root,"Skeleton root path differs"); }
                    else {
                        const auto parent=S(node.at("parent"),4096);
                        Check(skeletonPaths[resourceId].contains(parent) && path.starts_with(parent+"/"),
                            "Skeleton parent must precede child");
                    }
                    const auto& source=node.at("source_path");
                    if(!source.is_null()) {
                        const auto sourcePath=S(source,4096); ++sourceCount;
                        Check(sourcePaths.insert(sourcePath).second,"Duplicate source skeleton path");
                    }
                    const auto mode=Id(node.at("driver").at("mode"));
                    Check(mode=="identity" || mode=="retarget_source" || mode=="follow_source","Unknown skeleton driver mode");
                    needsAnimation|=mode!="identity";
                }
                Check(roots==1,"Skeleton must have one root");
                const auto& poses=skeleton.at("rest_poses");
                Check(S(poses.at("encoding"))=="trs-f32-le-v1" &&
                    U(poses.at("source_count"))==sourceCount && U(poses.at("target_count"))==nodes.size(),
                    "Invalid skeleton rest pose counts");
                const auto sourcePayload=U(poses.at("source_payload")),targetPayload=U(poses.at("target_payload"));
                Check(sourcePayload<directory.size() && targetPayload<directory.size() &&
                    directory[sourcePayload].decoded==sourceCount*40 && directory[targetPayload].decoded==nodes.size()*40,
                    "Skeleton rest pose payload length differs");
            }
            Check(!needsAnimation || declared.contains("skeleton-animation-retarget-v1"),
                "Animated skeleton requires skeleton-animation-retarget-v1");
            for(size_t i=0;i<cs.size();++i) {
                const auto& component=cs[i];
                if(component.at("bone_names").empty()) {
                    Check(!component.contains("bone_paths") && !component.contains("bind_space"),
                        "Static component cannot declare a skeleton palette");
                    continue;
                }
                std::vector<std::string> applicable=explicit_targets?
                    std::vector<std::string>{info.component_resources[i]}:resourceIds;
                const auto& paths=component.at("bone_paths"); const auto& spaces=component.at("bind_space");
                Check(paths.is_object() && spaces.is_object() && paths.size()==applicable.size() &&
                    spaces.size()==applicable.size(),"Component skeleton palette resources differ");
                for(const auto& resourceId:applicable) {
                    Check(paths.contains(resourceId) && spaces.contains(resourceId),"Component skeleton palette is missing");
                    const auto& palette=paths.at(resourceId); const auto& binding=spaces.at(resourceId);
                    Check(palette.is_array() && !palette.empty() && palette.size()<=INT32_MAX && (runtime || skip_validation || palette.size()<=256) &&
                        binding.at("mode")=="package" && binding.at("encoding")=="matrix4x4-f32-colmajor" &&
                        U(binding.at("count"))==palette.size(),"Invalid component skeleton palette");
                    std::set<std::string> unique;
                    for(const auto& path:palette) {
                        const auto value=S(path,4096);
                        Check(skeletonPaths.at(resourceId).contains(value) && unique.insert(value).second,
                            "Component palette path is missing or duplicated");
                    }
                    const auto payload=U(binding.at("poses"));
                    Check(payload<directory.size() && directory[payload].decoded==palette.size()*64,
                        "Package bindpose payload length differs");
                }
            }
        }
        ChoiceTable optionChoices;size_t candidateCount=0;bool hasKeepTextures=false;
        if(!usesOptions) {
            const auto& apps=m.at("appearances"); Check(apps.is_array() && !apps.empty(),"Invalid appearances"); Validate(runtime || apps.size()<=64,"Invalid appearances");
            std::set<std::string> ids;
            for(const auto& a:apps) {
                auto id=Id(a.at("id")); S(a.at("name")); Check(ids.insert(id).second,"Duplicate appearance ID");
                info.appearances.push_back(id);
                const auto& ops=a.at("components"); Check(ops.is_array() && ops.size()==cs.size(),"Incomplete appearance");
                for(size_t i=0;i<ops.size();++i) {
                    const auto& op=ops[i]; auto action=S(op.at("operation"));
                    Check(U(op.at("target"))==i && (action=="keep"||action=="hide"||action=="replace"),"Invalid component operation");
                    Check(!op.contains("material_overrides"),"Keep material overrides require BEM 1.1");
                    if(action=="replace") Check(U(op.at("mesh"))<m.at("meshes").size(),"Missing mesh reference");
                }
                Check(!a.contains("preview"),"Unsupported appearance preview; use package preview");
            }
            Check(ids.contains(info.default_appearance),"Default appearance missing");
        } else {
            const auto& groups=m.at("option_groups");Check(groups.is_array() && (!groups.empty() || Since(3)),"Invalid option groups"); Validate(runtime || groups.size()<=64,"Invalid option groups");
            std::set<std::string> earlier;
            for(const auto& group:groups) {
                auto id=Id(group.at("id"));S(group.at("name"));
                Check(!optionChoices.contains(id),"Duplicate option group");
                const auto& items=group.at("choices");Check(items.is_array() && !items.empty() && items.size()<=limits.choices,"Invalid group choices");
                std::set<std::string> values;
                for(const auto& item:items) {auto choice=Id(item.at("id"));S(item.at("name"));
                    Check(!item.contains("preview"),"Unsupported choice preview; use package preview");
                    Check(values.insert(choice).second,"Duplicate choice ID");}
                Check(values.contains(Id(group.at("default"))),"Group default missing");optionChoices[id]=values;
                if(group.contains("available_when")) Condition(group.at("available_when"),optionChoices,&earlier);
                earlier.insert(id);
                if(!info.default_options.empty()) info.default_options+='&';
                info.default_options+=id+":"+group.at("default").get<std::string>();
            }
            info.option_groups_json=groups.dump();
            if(m.contains("selection_constraints")) {Check(m.at("selection_constraints").is_array(),"Invalid constraints");
                for(const auto& condition:m.at("selection_constraints")) Condition(condition,optionChoices);}
            info.selection_constraints_json=m.value("selection_constraints",J::array()).dump();
            if(m.contains("texture_slots")) {
                const auto& slots=m.at("texture_slots");Check(slots.is_array(),"Invalid texture slots"); Validate(runtime || slots.size()<=1024,"Invalid texture slots");
                for(const auto& slot:slots) {
                    Check(slot.is_object() && slot.size()==2,"Invalid texture slot");
                    Check(slotIds.insert(Id(slot.at("id"))).second,"Duplicate texture slot");
                    const auto& candidates=slot.at("candidates");
                    Check(candidates.is_array() && !candidates.empty() && candidates.size()<=limits.rules,"Invalid texture slot candidates");
                    std::set<std::string> originals;
                    for(const auto& candidate:candidates) {
                        ++candidateCount; Check(candidate.is_object() && candidate.contains("texture") &&
                            candidate.size()==(candidate.contains("when")?2u:1u),"Invalid texture slot candidate");
                        const auto& texture=candidate.at("texture");
                        if(!texture.is_null()) {Check(U(texture)<m.at("textures").size(),"Missing texture reference");
                            originals.insert(S(m.at("textures").at(U(texture)).at("original_name")));}
                        if(candidate.contains("when")) Condition(candidate.at("when"),optionChoices);
                    }
                    Check(originals.size()==1,"Texture slot candidates must replace one original texture");
                }
            }
            Validate(slotIds.empty() || slotCapability,"Texture slot capability mismatch");
            const auto& rules=m.at("component_rules");Check(rules.is_array() && rules.size()==cs.size(),"Incomplete component rules");
            for(size_t i=0;i<rules.size();++i) {
                const auto& rule=rules[i];Check(U(rule.at("target"))==i,"Invalid component rule target");
                const auto& candidates=rule.at("candidates");Check(candidates.is_array() && !candidates.empty() && candidates.size()<=limits.rules,"Invalid candidates");
                for(const auto& candidate:candidates) {
                    ++candidateCount;auto action=S(candidate.at("operation"));
                    Check(action=="keep"||action=="hide"||action=="replace","Invalid component operation");
                    Check(action=="keep"||!candidate.contains("material_overrides"),"Only keep may override original materials");
                    if(action=="replace") Check(U(candidate.at("mesh"))<m.at("meshes").size(),"Missing mesh reference");
                    if(candidate.contains("material_overrides")) {
                        hasKeepTextures=true;
                        const auto& overrides=candidate.at("material_overrides");
                        Check(overrides.is_array()&&!overrides.empty()&&overrides.size()<=INT32_MAX,"Invalid keep material overrides");
                        std::set<uint32_t> slots;
                        for(const auto& override:overrides) {
                            auto slot=U(override.at("material_slot"));
                            const auto& materials=cs.at(i).at("materials");
                            Check(slot<materials.size(),"Keep material reference outside donor table");
                            Validate(slots.insert(slot).second&&materials.at(slot)==override.at("material_name"),"Keep material identity differs from target");
                            const auto& refs=override.at("textures");
                            Check(refs.is_array()&&!refs.empty()&&refs.size()<=limits.textures,"Invalid keep material textures");
                            TextureRefs(refs,"Invalid keep material texture reference");
                        }
                    }
                    if(candidate.contains("when")) Condition(candidate.at("when"),optionChoices);
                }
            }
        }
        Validate(!hasKeepTextures || keepTextureCapability,"Keep material override capability mismatch");
        Check(m.at("meshes").is_array() && m.at("textures").is_array(),"Invalid resource tables");
        Validate(runtime || (m.at("meshes").size()<=4096 && m.at("textures").size()<=4096),"Invalid resource tables");
        if(explicit_targets) ValidateResourceMeshes(m,info,runtime);
        // Retain legacy fields when copying an archive. Position changes
        // belong to the 1.6+ skeleton path and never block loading a 1.5 skin.
        if(Since(6) && (m.contains("root_offset")||m.contains("visual_root_offset"))) ReadRootOffset(m,skip_validation);
        for(const auto& mesh:m.at("meshes")) {
            const bool isStatic=explicit_targets && RendererStatic(mesh);
            Check(explicit_targets || !mesh.contains("renderer_kind"),"Renderer kind requires explicit resource targets");
            Check(!isStatic || declared.contains("static-meshes"),"Static mesh capability is required");
            Check(mesh.at("streams").is_array() && (isStatic ? !mesh.at("streams").empty() && mesh.at("streams").size()<=3 : mesh.at("streams").size()==3),"Invalid stream count for renderer kind");
            for(const auto& s:mesh.at("streams")) Check(U(s.at("payload"))<directory.size() || runtime,"Missing stream payload");
            if(!usesOptions) Check(U(mesh.at("indices"))<directory.size() || runtime,"Missing index payload");
            const auto& draws=mesh.at("draws");
            Check(draws.is_array() && !draws.empty() && (!usesOptions || draws.size()<=limits.rules),"Invalid draw candidates");
            for(const auto& d:draws) {
                if(usesOptions) {Check(U(d.at("indices"))<directory.size() || runtime,"Missing draw index payload");
                    Check(U(d.at("count"))>0 || runtime,"Invalid draw index count"); Validate(runtime || U(d.at("count"))%3==0,"Invalid draw index count");}
                if(usesOptions) {++candidateCount;if(d.contains("when")) Condition(d.at("when"),optionChoices);}
                if (d.contains("material_overrides")) {
                    const auto& overrides = d.at("material_overrides");
                    if (overrides.contains("render_queue") || overrides.contains("shader_passes")) {
                        Check(Since(5) && declared.contains("material-overrides-v1") &&
                              declared.contains(kMaterialRenderStateCapability),
                              "Draw render state requires material-overrides-v1 and material-render-state-v1");
                        ReadMaterialRenderState(overrides);
                    }
                }
                Check(d.at("textures").is_array(),"Invalid draw textures");
                TextureRefs(d.at("textures"),"Missing texture reference");
            }
        }
        if(usesOptions) Check(candidateCount<=limits.rules,"More than "+std::to_string(limits.rules)+" candidate rules/draws");
        for(const auto& texture:m.at("textures")) Check(U(texture.at("payload"))<directory.size() || runtime,"Missing texture payload");
        if(m.contains("parameters")) {
            Check(Since(3) && m.at("parameters").is_array(),"Parameters require BEM 1.3");
            Validate(runtime || m.at("parameters").size()<=64,"More than 64 body parameters");
            std::set<std::string> ids;
            for(auto parameter:m.at("parameters")) {
                const auto id=Id(parameter.at("id")); S(parameter.at("name"));
                Check(ids.insert(id).second,"Duplicate body parameter");
                if(!parameter.contains("min")) parameter["min"]=0;
                if(!parameter.contains("max")) parameter["max"]=1000;
                if(!parameter.contains("neutral")) parameter["neutral"]=0;
                if(!parameter.contains("default")) parameter["default"]=parameter.at("neutral");
                if(!parameter.contains("step")) parameter["step"]=1;
                const auto min=U(parameter.at("min")),max=U(parameter.at("max")),neutral=U(parameter.at("neutral")),def=U(parameter.at("default")),step=U(parameter.at("step"));
                Check(min<max && max<=1000 && step>0 && (max-min)%step==0 && neutral>=min && neutral<=max && def>=min && def<=max &&
                    (neutral-min)%step==0 && (def-min)%step==0,"Invalid body parameter range/default/neutral/step");
                if(parameter.contains("available_when")) Condition(parameter.at("available_when"),optionChoices);
                parameters.push_back(std::move(parameter));
            }
        }
        Validate(parameters.empty() || declared.contains("body-parameters"),"Body parameter capability mismatch");
        info.parameter_groups_json=parameters.dump();
        info.parameter_frame_values.resize(parameters.size());
        const auto defaultTicks = ParseParameters(parameters,{},&info.default_parameters);
        if (!Since(5)) Check(!declared.contains(kMaterialParameterCapability), "Material parameters require BEM 1.5");
        for (const auto& mesh : m.at("meshes")) for (const auto& draw : mesh.at("draws")) {
            const auto bindings = draw.find("material_parameter_bindings");
            if (bindings == draw.end()) continue;
            Check(Since(5) && declared.contains(kMaterialParameterCapability) &&
                  declared.contains("body-parameters"), "Material parameter bindings require their capabilities");
            const auto staticOverrides = draw.find("material_overrides");
            ResolveDrawMaterialParameters(*bindings, parameters, defaultTicks);
            if (staticOverrides != draw.end()) for (const auto& [kind, entries] : bindings->items()) {
                for (const auto& [property, binding] : entries.items()) {
                    (void)binding;
                    for (const auto* other : {"floats", "colors", "vectors"})
                        Check(kind == other || !staticOverrides->contains(other) ||
                              !staticOverrides->at(other).contains(property),
                              "Conflicting material parameter property type");
                }
            }
        }
        if(m.contains("mesh_deformations")) {
            Check(Since(3) && m.at("mesh_deformations").is_array(),"Mesh deformations require BEM 1.3");
            Validate(runtime || m.at("mesh_deformations").size()<=4096,"More than 4096 mesh deformation channels");
            std::set<std::pair<uint32_t,std::string>> channels;
            for(const auto& channel:m.at("mesh_deformations")) {
                const auto mesh=U(channel.at("mesh"));
                Check(mesh<m.at("meshes").size(),"Missing deformation mesh");
                uint32_t min=0,max=1000,neutral=0,step=1;
                size_t parameterIndex=0;
                const bool automatic=channel.contains("when");
                if(automatic) {
                    Validate(declared.contains("option-morphs-v1"),"Option morph capability mismatch");
                    Check(!channel.contains("parameter"),"Option morph cannot also reference a parameter");
                    Condition(channel.at("when"),optionChoices);
                    if(channel.contains("value")) Check(U(channel.at("value"))<=1000,"Invalid option morph value");
                } else {
                    const auto id=Id(channel.at("parameter"));
                    Check(channels.emplace(mesh,id).second,"Duplicate deformation channel");
                    for(;parameterIndex<parameters.size();++parameterIndex)
                        if(parameters.at(parameterIndex).at("id")==id) break;
                    Check(parameterIndex<parameters.size(),"Unknown deformation parameter");
                    const auto& parameter=parameters.at(parameterIndex);
                    min=U(parameter.at("min"));max=U(parameter.at("max"));
                    neutral=U(parameter.at("neutral"));step=U(parameter.at("step"));
                }
                try {
                    const auto& frames=channel.at("frames");
                    Check(frames.is_array(),"Invalid deformation frames");
                    CheckData(frames.size()>=2 && (runtime || frames.size()<=64),"Invalid deformation frame count");
                    bool hasNeutral=false; uint32_t previous=0;
                    for(size_t i=0;i<frames.size();++i) {
                        const auto& frame=frames.at(i); const auto value=U(frame.at("value"));
                        CheckData(value>=min && value<=max && (value-min)%step==0 && (!i || value>previous),"Deformation frame values must be ordered and in parameter range");
                        previous=value;
                        if(frame.value("neutral",false)) {
                            CheckData(value==neutral && !hasNeutral && !frame.contains("payload") && !frame.contains("count") && !frame.contains("encoding"),"Invalid neutral deformation frame");
                            hasNeutral=true;
                        } else {
                            const auto& target=m.at("meshes").at(mesh);
                            const auto count=U(frame.at("count"));
                            CheckData(value!=neutral && U(frame.at("payload"))<directory.size() &&
                                (manifestOnly || count<=U(target.at("vertex_count")) || count<=RuntimeVertexCount(target)) &&
                                S(frame.at("encoding"))=="sparse-position-f32","Invalid deformation payload reference/count/encoding");
                            const auto id=U(frame.at("payload"));
                            if(!manifestOnly) {
                                const uint64_t records=4ull+16ull*count;
                                CheckData(directory[id].decoded>records && directory[id].decoded<=records+MiB,
                                    "Position delta payload extent differs");
                            }
                        }
                    }
                    CheckData(hasNeutral && U(frames.front().at("value"))==min && U(frames.back().at("value"))==max,"Deformation frames must include neutral and range endpoints");
                    const auto& meshDefinition=m.at("meshes").at(mesh); bool validPosition=false;
                    for(const auto& a:meshDefinition.at("attributes")) if(a.is_array() && a.size()==5 && U(a.at(0))==0)
                        validPosition=U(a.at(1))==0 && U(a.at(2))==3;
                    CheckData(validPosition,"Position deformations require Float32 XYZ position attribute");
                    if(automatic) continue; // No UI slider or saved tick for an option channel.
                    auto& samples=info.parameter_frame_values.at(parameterIndex);
                    for(const auto& frame:frames) {
                        const auto value=U(frame.at("value"));
                        if(std::find(samples.begin(),samples.end(),value)==samples.end()) samples.push_back(value);
                    }
                } catch(const ComponentDataError& issue) {
                    if(!runtime) throw;
                    invalidMorphMeshes.try_emplace(mesh,issue.what());
                }
            }
            Validate(m.at("mesh_deformations").empty() || declared.contains("mesh-position-deltas"),"Position delta capability mismatch");
        }
        // Section 13 sound attachments. The payload holds encoded audio, so only
        // its presence and size can be checked here; the platform decoder is the
        // authority on whether the bytes are playable.
        if(m.contains("drivers")) {
            Check(Since(5) && m.at("drivers").is_array(),"Driver sound attachments require BEM 1.5");
            for(const auto& driver:m.at("drivers")) {
                if(!driver.is_object() || !driver.contains("sound")) continue;
                const auto& sound=driver.at("sound");
                Check(sound.is_object(),"Invalid driver sound object");
                Check(U(sound.at("payload"))<directory.size(),"Missing driver sound payload");
                const auto id=U(sound.at("payload"));
                if(!manifestOnly) Check(directory[id].decoded>=16 && directory[id].decoded<=32ull*MiB,
                    "Driver sound payload extent is outside 16 B..32 MiB");
                if(sound.contains("gain")) {const auto gain=sound.at("gain").get<float>();
                    Check(std::isfinite(gain) && gain>=0.0f && gain<=2.0f,"Driver sound gain must be inside [0,2]");}
                if(sound.contains("offset_seconds")) {const auto offset=sound.at("offset_seconds").get<double>();
                    Check(std::isfinite(offset) && offset>=0.0 && offset<=60.0,"Driver sound offset must be inside [0,60] s");}
            }
        }
        auto selection=std::make_shared<BemSelectionMetadata>();
        selection->manifest=J::object();
        for(const auto* key:{"appearances","option_groups","component_rules","selection_constraints","texture_slots"})
            if(m.contains(key)) selection->manifest[key]=m.at(key);
        selection->parameters=parameters;info.selection_metadata=std::move(selection);
    }
    uint64_t decoded=0;
    std::map<uint32_t,std::vector<uint8_t>> cache;
    using PayloadUses=std::map<uint32_t,size_t>;
    PayloadUses payloadUses;
    PayloadUses* currentUses=nullptr;
    uint64_t cacheBytes=0;
    // Stored bytes of one payload, container-agnostic. In a ZIP container the directory
    // offset field holds the entry index, so a raw file read would return the wrong bytes;
    // rewriting a package therefore has to go through here, not through read().
    std::vector<uint8_t> Stored(uint32_t id) {
        Check(id<directory.size(),"Missing payload");
        const auto& e=directory[id];
        if(!is_zip) return read(e.offset,static_cast<size_t>(e.stored));
        int zip_idx=(id<zip_payload_file_indices.size())?zip_payload_file_indices[id]:-1;
        Check(zip_idx>=0,"ZIP payload entry missing");
        // The ZIP directory records compressed and decoded extents; a rewritten package
        // stores payloads raw, so the buffer must be sized by the decoded extent.
        std::vector<uint8_t> bytes(static_cast<size_t>(e.decoded));
        Check(mz_zip_reader_extract_to_mem(&zip,zip_idx,bytes.data(),bytes.size(),0)!=0,
            "Failed to decompress ZIP payload entry");
        return bytes;
    }
    // Container-agnostic payload decode without any bookkeeping.
    std::vector<uint8_t> DecodePayloadBytes(uint32_t id) {
        const auto& e=directory[id];
        std::vector<uint8_t> bytes;
        if (is_zip) {
            bytes.resize(static_cast<size_t>(e.decoded));
            int zip_idx = (id < zip_payload_file_indices.size()) ? zip_payload_file_indices[id] : -1;
            Check(zip_idx >= 0, "ZIP payload entry missing");
            mz_bool ok = mz_zip_reader_extract_to_mem(&zip, zip_idx, bytes.data(), bytes.size(), 0);
            Check(ok != 0, "Failed to decompress ZIP payload entry");
        } else {
            bytes = read(e.offset,static_cast<size_t>(e.stored));
            if(e.codec) {
                Check(ZSTD_findFrameCompressedSize(bytes.data(),bytes.size())==bytes.size() &&
                    ZSTD_getFrameContentSize(bytes.data(),bytes.size())==e.decoded,"Zstd frame extent/content size differs");
                std::vector<uint8_t> result(static_cast<size_t>(e.decoded));
                auto n=ZSTD_decompress(result.data(),result.size(),bytes.data(),bytes.size());
                Check(!ZSTD_isError(n) && n==result.size(),"Invalid Zstd payload"); bytes=std::move(result);
            }
        }
        return bytes;
    }
    const std::vector<uint8_t>& Payload(const J& reference,uint64_t expected) {
        auto id=U(reference); Check(id<directory.size(),"Missing payload"); const auto& e=directory[id];
        Check(e.decoded==expected,"Payload decoded size differs from resource description");
        auto it=cache.find(id); if(it!=cache.end()) return it->second;
        const uint64_t decodedBudget=limits.budget;
        Check(e.decoded<=decodedBudget-decoded,"Selected appearance exceeds decoded payload budget"); decoded+=e.decoded;
        if(stats) stats->payload_ids.push_back(id);
        std::vector<uint8_t> bytes=DecodePayloadBytes(id);
        cacheBytes+=bytes.size();
        if(stats) {
            stats->decoded_cache_peak_bytes=std::max(stats->decoded_cache_peak_bytes,cacheBytes);
            stats->decoded_cache_remaining_bytes=cacheBytes;
        }
        return cache.emplace(id,std::move(bytes)).first->second;
    }
    void RetireUses(uint32_t id,size_t count,bool consumed) {
        auto use=payloadUses.find(id);
        Check(use!=payloadUses.end() && count && use->second>=count,"Selected payload consumer count differs");
        if((use->second-=count)==0) {
            auto entry=cache.find(id);
            Check(entry!=cache.end() || !consumed,"Selected payload missing from cache");
            if(entry!=cache.end()) {
                cacheBytes-=directory[id].decoded;
                cache.erase(entry);
            }
            payloadUses.erase(use);
            if(stats) stats->decoded_cache_remaining_bytes=cacheBytes;
        }
    }
    void ReleasePayload(uint32_t id) {
        if(!loading_optimization) return;
        if(currentUses) {
            auto& remaining=currentUses->at(id);
            Check(remaining>0,"Component payload consumer count differs");
            --remaining;
        }
        RetireUses(id,1,true);
    }
    std::vector<uint8_t> TakePayload(const J& reference,uint64_t expected) {
        const auto id=U(reference); const auto& bytes=Payload(reference,expected);
        if(loading_optimization) {
            auto use=payloadUses.find(id);
            Check(use!=payloadUses.end() && use->second,"Selected payload consumer count differs");
            if(use->second==1) {
                if(stats) stats->payload_move_bytes+=bytes.size();
                auto result=std::move(cache.at(id)); ReleasePayload(id); return result;
            }
        }
        if(stats) stats->payload_copy_bytes+=bytes.size();
        auto result=bytes; ReleasePayload(id); return result;
    }
    void AppendPayload(const J& reference,uint64_t expected,std::vector<uint8_t>& output) {
        const auto& bytes=Payload(reference,expected);
        output.insert(output.end(),bytes.begin(),bytes.end());
        if(stats) stats->payload_copy_bytes+=bytes.size();
        ReleasePayload(U(reference));
    }
    struct Selection { J operations;std::map<std::string,std::string> effective; };
    Selection Select(std::string_view requested,const J* management_manifest=nullptr) const {
        const auto& m=management_manifest?*management_manifest:manifest;
        Selection result;
        if(!usesOptions) {
            const auto choice=requested.empty()?info.default_appearance:std::string(requested);
            for(const auto& appearance:m.at("appearances")) if(appearance.at("id")==choice) {
                result.operations=appearance.at("components");return result;
            }
            Check(false,"Selected appearance missing; select an available appearance in Mod manager");
        }
        std::map<std::string,std::string> saved;
        while(!requested.empty()) {
            auto end=requested.find('&');auto token=requested.substr(0,end);auto colon=token.find(':');
            Check(colon!=token.npos && colon>0 && colon+1<token.size() && token.find(':',colon+1)==token.npos,
                "Invalid option selection");
            auto group=Id(J(std::string(token.substr(0,colon))));auto choice=Id(J(std::string(token.substr(colon+1))));
            Check(saved.emplace(group,choice).second,"Duplicate option group selection");
            requested=end==requested.npos?std::string_view{}:requested.substr(end+1);
            Check(end==requested.npos || !requested.empty(),"Trailing option separator");
        }
        std::set<std::string> known;
        for(const auto& group:m.at("option_groups")) {
            auto id=group.at("id").get<std::string>();known.insert(id);
            auto choice=saved.contains(id)?saved.at(id):group.at("default").get<std::string>();
            bool valid=false;for(const auto& item:group.at("choices")) valid|=item.at("id")==choice;
            Check(valid,"Unknown option choice");
            if(!group.contains("available_when") || Evaluate(group.at("available_when"),result.effective))
                result.effective.emplace(id,choice);
        }
        for(const auto& [group,_]:saved) Check(known.contains(group),"Unknown option group");
        if(m.contains("selection_constraints")) for(const auto& rule:m.at("selection_constraints"))
            Check(Evaluate(rule,result.effective),"Unreachable option combination");
        result.operations=J::array();
        for(const auto& rule:m.at("component_rules")) {
            const J* selected=nullptr;
            for(const auto& candidate:rule.at("candidates"))
                if(!candidate.contains("when") || Evaluate(candidate.at("when"),result.effective)) {
                    Check(!selected,"Target has multiple selected operations");selected=&candidate;
                }
            Check(selected,"Target has no selected operation");
            auto operation=*selected;operation["target"]=rule.at("target");
            result.operations.push_back(std::move(operation));
        }
        return result;
    }
    struct WeightedFrame { const J* frame; double weight; };
    static bool ActiveMorph(const J& channel,uint32_t mesh,const Selection& selection) {
        return U(channel.at("mesh"))==mesh && (!channel.contains("when") ||
            (channel.value("value",1000u)!=0 && Evaluate(channel.at("when"),selection.effective)));
    }
    std::vector<WeightedFrame> MorphFrames(uint32_t mesh,const ParameterTicks& ticks,const Selection& selection,bool includeNeutral=false) const {
        std::vector<WeightedFrame> result;
        if(!manifest.contains("mesh_deformations")) return result;
        for(const auto& channel:manifest.at("mesh_deformations")) {
            if(!ActiveMorph(channel,mesh,selection)) continue;
            const auto tick=channel.contains("when") ? channel.value("value",1000u) : ticks.at(channel.at("parameter").get<std::string>());
            const auto& frames=channel.at("frames");
            auto right=std::lower_bound(frames.begin(),frames.end(),tick,[](const J& frame,uint32_t value){return U(frame.at("value"))<value;});
            Check(right!=frames.end(),"Deformation interpolation outside parameter range");
            auto add=[&](const J& frame,double weight) {
                if(weight>0 && (includeNeutral || !frame.value("neutral",false))) result.push_back({&frame,weight});
            };
            if(U(right->at("value"))==tick) {add(*right,1);continue;}
            Check(right!=frames.begin(),"Deformation interpolation outside parameter range");
            const auto& left=*(right-1);
            const double blend=double(tick-U(left.at("value")))/double(U(right->at("value"))-U(left.at("value")));
            add(left,1-blend);add(*right,blend);
        }
        return result;
    }
    // Stream index and in-stride byte offset of the mesh's Float32 XYZ position.
    // Section 10 requires exactly one, so a second one is a package error.
    std::pair<uint32_t,uint32_t> MorphAttribute(uint32_t mesh) const {
        uint32_t stream=0,offset=0;bool found=false;
        for(const auto& attribute:manifest.at("meshes").at(mesh).at("attributes")) if(U(attribute.at(0))==0) {
            CheckData(!found && U(attribute.at(1))==0 && U(attribute.at(2))==3,"Position deformations require one Float32 XYZ position attribute");
            stream=U(attribute.at(3));offset=U(attribute.at(4));found=true;
        }
        CheckData(found && stream<3,"Missing morph position stream");
        return {stream,offset};
    }
    // Playback retains all frame deltas even when the initial choice is
    // neutral. Account for them in scheduling without turning inactive frames
    // into selected payloads or imposing another package acceptance limit.
    void ReserveMorph(uint32_t mesh,uint32_t vertices,BemLoadPlan& plan,const Selection& selection) const {
        if(!manifest.contains("mesh_deformations")) return;
        uint64_t records=0,temporary=0;
        bool present=false;
        for(const auto& channel:manifest.at("mesh_deformations")) {
            if(!ActiveMorph(channel,mesh,selection)) continue;
            present=true;
            for(const auto& frame:channel.at("frames")) if(frame.contains("payload")) {
                records+=U(frame.at("count"));
                temporary=std::max(temporary,directory.at(U(frame.at("payload"))).decoded);
            }
        }
        if(!present) return;
        const auto& stream=manifest.at("meshes").at(mesh).at("streams").at(MorphAttribute(mesh).first);
        const uint64_t base=directory.at(U(stream.at("payload"))).decoded;
        const uint64_t scratch=((uint64_t(vertices)+63)/64)*(2*sizeof(uint64_t)+sizeof(uint32_t));
        const uint64_t bound=base+temporary+scratch+records*sizeof(BemMorphDelta)+
            std::min<uint64_t>(vertices,records)*sizeof(uint32_t);
        Check(plan.reservation_bytes<=UINT64_MAX-bound,"Decoded reservation overflow");
        plan.reservation_bytes+=bound;
    }
    // Lower sparse frame records once on the worker. Selected frames also
    // apply their full-precision load-time weights to the owned position stream.
    std::shared_ptr<BemMorphSet> CaptureMorph(uint32_t mesh,BemComponent& component,const ParameterTicks& ticks,const Selection& selection) {
        const auto selected=MorphFrames(mesh,ticks,selection,true);
        if(selected.empty()) return nullptr;
        const auto [stream,offset]=MorphAttribute(mesh);
        const uint32_t strides[]{component.info.stride0,component.info.stride1,component.info.stride2};
        const auto stride=strides[stream];
        auto& positions=component.streams[stream];
        CheckData(offset<=stride && 12<=stride-offset,"Morph position attribute exceeds stream stride");
        CheckData(positions.size()>=size_t(component.info.vertex_count)*stride,"Position stream is shorter than the vertex count");
        auto morph=std::make_shared<BemMorphSet>();
        morph->stream=stream;morph->offset=offset;morph->stride=stride;
        morph->base=positions;
        const auto words=(size_t(component.info.vertex_count)+63)/64;
        std::vector<uint64_t> touched(words),seen(words);
        size_t next=0;
        std::map<std::string,std::array<uint32_t,4>> domains;
        if(manifest.contains("parameters")) for(const auto& parameter:manifest.at("parameters"))
            domains.emplace(parameter.at("id").get<std::string>(),std::array<uint32_t,4>{
                U(parameter.at("min")),U(parameter.at("max")),U(parameter.at("step")),U(parameter.at("neutral"))});
        for(const auto& channel:manifest.at("mesh_deformations")) {
            if(!ActiveMorph(channel,mesh,selection)) continue;
            // An empty parameter keeps automatic channels out of the driver's ID space.
            BemMorphChannel lowered;lowered.parameter=channel.value("parameter",std::string{});
            const auto domain=channel.contains("when") ? std::array<uint32_t,4>{0,1000,1,0} : domains.at(lowered.parameter);
            lowered.min_tick=domain[0];lowered.max_tick=domain[1];
            lowered.step=domain[2];lowered.neutral_tick=domain[3];
            lowered.frames.reserve(channel.at("frames").size());
            for(const auto& frame:channel.at("frames")) {
                const double weight=next<selected.size() && selected[next].frame==&frame?selected[next++].weight:0.0;
                if(weight>0) lowered.settled.emplace_back(uint32_t(lowered.frames.size()),float(weight));
                auto& sample=lowered.frames.emplace_back();
                sample.tick=U(frame.at("value"));sample.neutral=frame.value("neutral",false);
                if(sample.neutral) continue;
                const auto id=U(frame.at("payload"));
                // Active frames consume the planned cache entry. Inactive ones
                // are decoded transiently for the driver's future samples.
                std::vector<uint8_t> transient;
                if(!weight) transient=DecodePayloadBytes(id);
                const auto& bytes=weight?Payload(frame.at("payload"),directory.at(id).decoded):transient;
                uint32_t jsonLength=0;CheckData(bytes.size()>=4,"Truncated position delta header");
                std::memcpy(&jsonLength,bytes.data(),4);
                const auto count=U(frame.at("count"));
                CheckData(jsonLength>0 && jsonLength<=MiB && uint64_t(jsonLength)+4+uint64_t(count)*16==bytes.size(),"Position delta payload extent differs");
                const auto header=J::parse(bytes.begin()+4,bytes.begin()+4+jsonLength,nullptr,false);
                CheckData(header.is_object() && header.size()==2 && header.contains("count") && header.at("count").is_number_integer() &&
                    header.at("count")==count && header.contains("encoding") &&
                    header.at("encoding")=="sparse-position-f32","Position delta header differs from frame");
                static_assert(sizeof(BemMorphDelta)==16);
                sample.deltas.resize(count);
                if(count) std::memcpy(sample.deltas.data(),bytes.data()+4+jsonLength,size_t(count)*16);
                for(const auto& delta:sample.deltas) {
                    const auto vertex=delta.index,word=vertex/64;
                    const auto bit=uint64_t{1}<<(vertex%64);
                    CheckData(vertex<component.info.vertex_count && !(seen[word]&bit),"Position delta vertex is outside mesh or duplicated");
                    seen[word]|=bit;touched[word]|=bit;
                    CheckData(std::isfinite(delta.dx) && std::isfinite(delta.dy) && std::isfinite(delta.dz),"Non-finite morph delta");
                    if(!weight) continue;
                    auto* target=positions.data()+size_t(vertex)*stride+offset;
                    float position[3];std::memcpy(position,target,12);
                    const float displacement[]{delta.dx,delta.dy,delta.dz};
                    for(size_t axis=0;axis<3;++axis) {
                        const double value=double(position[axis])+weight*double(displacement[axis]);
                        CheckData(std::abs(value)<=std::numeric_limits<float>::max(),"Morphed position overflow");
                        position[axis]=static_cast<float>(value);
                    }
                    std::memcpy(target,position,12);
                }
                for(const auto& delta:sample.deltas) seen[delta.index/64]=0;
                if(weight) ReleasePayload(id);
            }
            morph->channels.push_back(std::move(lowered));
        }
        Check(next==selected.size(),"Deformation selection differs from frame ladder");

        // The prefix counts map a mesh vertex to its ordinal among the set
        // bits. Only the sorted vertex list and packed frame records survive.
        std::vector<uint32_t> prefix(words);
        uint32_t count=0;
        for(size_t i=0;i<words;++i) {
            prefix[i]=count;count+=std::popcount(touched[i]);
        }
        morph->vertices.reserve(count);
        for(size_t i=0;i<words;++i)
            for(auto word=touched[i];word;word&=word-1)
                morph->vertices.push_back(uint32_t(i*64+std::countr_zero(word)));
        for(auto& channel:morph->channels) for(auto& frame:channel.frames)
            for(auto& delta:frame.deltas) {
                const auto word=delta.index/64;
                const auto below=(uint64_t{1}<<(delta.index%64))-1;
                delta.index=prefix[word]+std::popcount(touched[word]&below);
            }
        return morph;
    }

    void Decode(std::string_view requested,BemPocData& out,std::string_view parameterSelection={},BemLoadPlan* plan=nullptr,std::string_view resourceSelection={}) {
        out.skip_validation=skip_validation;
        out.loading_optimization=loading_optimization;
        const auto& m=manifest;auto selection=Select(requested);
        std::map<uint32_t,uint32_t> componentMap;
        if(!resourceSelection.empty()) {
            const auto resource=std::find_if(info.resources.begin(),info.resources.end(),[&](const auto& r){return r.id==resourceSelection;});
            Check(!info.resources.empty() && resource!=info.resources.end(),"Unknown resource selection");
            for(const auto id:resource->component_ids) componentMap.emplace(id,static_cast<uint32_t>(componentMap.size()));
            J selected=J::array();
            for(const auto& op:selection.operations) if(componentMap.contains(U(op.at("target")))) selected.push_back(op);
            selection.operations=std::move(selected);
        } else for(uint32_t id=0;id<info.component_names.size();++id) componentMap.emplace(id,id);
        auto localComponent=[&](uint32_t id) {
            const auto found=componentMap.find(id); Check(found!=componentMap.end(),"Cross-resource selected donor");return found->second;
        };
        std::vector<std::string> skeletonResources;
        if(Since(6) && m.at("target").contains("skeletons")) {
            if(!resourceSelection.empty()) skeletonResources.emplace_back(resourceSelection);
            else if(m.at("target").contains("resources"))
                for(const auto& resource:m.at("target").at("resources"))
                    skeletonResources.push_back(S(resource.at("id")));
            else skeletonResources={info.world_resource,info.ui_resource};
            std::erase_if(skeletonResources,[&](const auto& id){return !m.at("target").at("skeletons").contains(id);});
        }
        auto ticks=ParseParameters(parameters,parameterSelection);
        for(const auto& parameter:parameters) if(parameter.contains("available_when") && !Evaluate(parameter.at("available_when"),selection.effective))
            ticks.at(parameter.at("id").get<std::string>())=U(parameter.at("neutral"));
        out.major=major;
        out.minor=minor;
        out.prefab_plan_json=info.prefab_plan_json;
        out.header.version=major;
        out.header.component_count=static_cast<uint32_t>(componentMap.size());
        std::map<uint32_t,uint32_t> textures;
        std::map<std::string,std::optional<uint32_t>> slots;
        if(m.contains("texture_slots")) for(const auto& slot:m.at("texture_slots")) {
            const J* selected=nullptr;
            for(const auto& candidate:slot.at("candidates"))
                if(!candidate.contains("when") || Evaluate(candidate.at("when"),selection.effective)) {
                    Check(!selected,"Texture slot has multiple selected candidates");selected=&candidate;
                }
            Check(selected,"Texture slot has no selected candidate");
            const auto& texture=selected->at("texture");
            slots[slot.at("id").get<std::string>()]=texture.is_null()?std::nullopt:std::optional<uint32_t>(U(texture));
        }
        // Keep a ledger per runtime slot. A rejected component can release
        // only its unread consumers, including repeated references to bytes
        // also needed by a later component. Strict tools use just the global
        // consumer map and pay no per-component bookkeeping cost.
        struct SlotPlan { PayloadUses uses; std::string issue; };
        std::vector<SlotPlan> schedule(runtime?componentMap.size():0);
        if(loading_optimization || plan || runtime) {
            std::set<uint32_t> selectedTextures;
            auto add=[&](PayloadUses& uses,const J& reference,std::optional<uint64_t> expected=std::nullopt) {
                const auto id=U(reference);
                CheckData(id<directory.size(),"Missing payload");
                if(expected) CheckData(directory[id].decoded==*expected,"Payload decoded size differs from resource description");
                ++uses[id];
            };
            auto addTextures=[&](const J& refs) {
                if(deferTextures) return;
                for(const auto& ref:refs) {
                    const auto id=ref.is_object()?slots.at(ref.at("slot").get<std::string>()):std::optional<uint32_t>(U(ref));
                    if(id) selectedTextures.insert(*id);
                }
            };
            for(const auto& op:selection.operations) {
                const auto action=op.at("operation").get<std::string>();
                if(action=="keep" && op.contains("material_overrides"))
                    for(const auto& material:op.at("material_overrides")) addTextures(material.at("textures"));
                if(action!="replace") continue;
                const auto cid=U(op.at("target")),meshId=U(op.at("mesh"));
                const auto& mesh=m.at("meshes").at(meshId);
                auto* slot=runtime?&schedule.at(localComponent(cid)):nullptr;
                auto& uses=slot?slot->uses:payloadUses;
                try {
                    if(auto error=invalidMorphMeshes.find(meshId);error!=invalidMorphMeshes.end())
                        throw ComponentDataError(error->second);
                    const auto vertices=RuntimeVertexCount(mesh);
                    const auto element=DataU(mesh.at("index_size"));
                    CheckData(element==2 || element==4,"Invalid geometry counts/index type");
                    for(const auto& stream:mesh.at("streams")) add(uses,stream.at("payload"));
                    for(const auto& frame:MorphFrames(meshId,ticks,selection)) add(uses,frame.frame->at("payload"));
                    if(!usesOptions) add(uses,mesh.at("indices"),uint64_t(U(mesh.at("index_count")))*element);
                    for(const auto& draw:mesh.at("draws")) {
                        if(usesOptions && draw.contains("when") && !Evaluate(draw.at("when"),selection.effective)) continue;
                        if(usesOptions) add(uses,draw.at("indices"),uint64_t(U(draw.at("count")))*element);
                        addTextures(draw.at("textures"));
                    }
                    if(!skeletonResources.empty() && !info.component_static.at(cid)) {
                        const auto& spaces=m.at("target").at("components").at(cid).at("bind_space");
                        for(const auto& resourceId:skeletonResources) if(spaces.contains(resourceId)) {
                            const auto& binding=spaces.at(resourceId);
                            add(uses,binding.at("poses"),uint64_t(U(binding.at("count")))*64);
                        }
                    }
                    if(plan) ReserveMorph(meshId,vertices,*plan,selection);
                    if(slot) for(const auto& [id,count]:uses) payloadUses[id]+=count;
                } catch(const ComponentDataError& issue) {
                    if(!slot) throw;
                    slot->issue=issue.what();
                    slot->uses.clear();
                }
            }
            for(auto id:selectedTextures) add(payloadUses,m.at("textures").at(id).at("payload"));
            for(const auto& resourceId:skeletonResources) {
                const auto& poses=m.at("target").at("skeletons").at(resourceId).at("rest_poses");
                add(payloadUses,poses.at("source_payload"),uint64_t(U(poses.at("source_count")))*40);
                add(payloadUses,poses.at("target_payload"),uint64_t(U(poses.at("target_count")))*40);
            }
        }
        if(plan) {
            if(runtime) {
                const auto bad=std::find_if(schedule.begin(),schedule.end(),[](const auto& slot){return !slot.issue.empty();});
                if(!info.HasPrefabPlan() && bad!=schedule.end() && std::none_of(selection.operations.begin(),selection.operations.end(),[&](const auto& op) {
                    return schedule.at(localComponent(U(op.at("target")))).issue.empty() &&
                        (op.at("operation")!="keep" || op.contains("material_overrides"));
                })) throw NoUsableChanges(bad->issue);
            }
            plan->package=info;
            for(const auto& [id,uses]:payloadUses) {
                Check(id<directory.size(),"Missing payload");
                const auto bytes=directory[id].decoded;
                Check(bytes<=limits.budget && plan->decoded_payload_bytes<=limits.budget-bytes,
                    "Selected appearance exceeds decoded payload budget");
                plan->decoded_payload_bytes+=bytes;
                // One cached allocation plus every selected consumer.
                Check(uses<UINT64_MAX && bytes<=UINT64_MAX/(uses+1),"Decoded reservation overflow");
                const auto bound=bytes*(uses+1);
                Check(plan->reservation_bytes<=UINT64_MAX-bound,"Decoded reservation overflow");
                plan->reservation_bytes+=bound;
                plan->payload_ids.push_back(id);
            }
            return; // Metadata and directory only; no payload reads/decompression.
        }
        if(Since(6)) for(const auto& resourceId:skeletonResources) {
            const auto& source=m.at("target").at("skeletons").at(resourceId);
            const auto& nodes=source.at("nodes");
            const auto& poseInfo=source.at("rest_poses");
            const auto sourceBytes=TakePayload(poseInfo.at("source_payload"),uint64_t(U(poseInfo.at("source_count")))*40);
            const auto poseBytes=TakePayload(poseInfo.at("target_payload"),uint64_t(nodes.size())*40);
            size_t nextSourcePose=0;
            BemSkeletonResource skeleton;skeleton.resource_id=resourceId;
            skeleton.root_path=S(source.at("root_path"),4096);skeleton.nodes.reserve(nodes.size());
            for(size_t i=0;i<nodes.size();++i) {
                const auto& sourceNode=nodes[i];BemSkeletonNode node;
                node.path=S(sourceNode.at("path"),4096);
                if(!sourceNode.at("parent").is_null()) node.parent=S(sourceNode.at("parent"),4096);
                if(!sourceNode.at("source_path").is_null()) node.source_path=S(sourceNode.at("source_path"),4096);
                const auto& driver=sourceNode.at("driver");
                node.driver=S(driver.at("mode"));
                if (node.driver=="follow_source") node.driver_source_path=S(driver.at("source_path"),4096);
                if (!node.source_path.empty()) {
                    std::memcpy(node.source_rest.data(),sourceBytes.data()+nextSourcePose*40,40);
                    ++nextSourcePose;
                }
                std::memcpy(node.target_rest.data(),poseBytes.data()+i*40,40);
                skeleton.nodes.push_back(std::move(node));
            }
            out.skeletons.push_back(std::move(skeleton));
        }
        uint64_t resident=0;
        const uint64_t selectedBudget=limits.budget;
        auto reserve=[&](uint64_t bytes) { Check(bytes<=selectedBudget-resident,"Appearance exceeds runtime memory budget"); resident+=bytes; };
        auto readTexture=[&](uint32_t id) {
            CheckData(id<m.at("textures").size(),"Missing texture reference");
            const auto& t=m.at("textures").at(id);
            BemTexture tex;
            auto& ti=tex.info;
            ti.width=DataU(t.at("width")); ti.height=DataU(t.at("height")); ti.mip_count=DataU(t.at("mips"));
            ti.create_format=int32_t(DataU(t.at("format"))); ti.create_srgb=t.at("srgb").get<bool>()?1:0;
            uint32_t block=0,pixel=0,blockWidth=4;
            switch(ti.create_format) {
                case 4:pixel=4;break;
                case 63:pixel=1;ValidateData(!ti.create_srgb,"R8 texture must be linear");break;
                case 10:case 26:block=8;break;
                case 12:case 25:case 27:case 48:block=16;break;
                case 49:block=16;blockWidth=5;break;
                case 50:block=16;blockWidth=6;break;
                default:throw ComponentDataError("Unsupported texture format");
            }
            CheckData(ti.width && ti.height && ti.mip_count && ti.mip_count<=32,"Invalid texture dimensions");
            ValidateData(ti.width<=32768 && ti.height<=32768 && ti.mip_count<=16 &&
                (pixel || ti.create_format>=48 || (ti.width%4==0 && ti.height%4==0)),"Invalid texture dimensions");
            uint64_t size=0;
            for(uint32_t level=0;level<ti.mip_count;++level) {
                const uint64_t mipWidth=std::max(ti.width>>level,1u),mipHeight=std::max(ti.height>>level,1u);
                const uint64_t units=pixel?mipWidth*mipHeight:((mipWidth+blockWidth-1)/blockWidth)*((mipHeight+blockWidth-1)/blockWidth);
                const uint64_t unitBytes=pixel?pixel:block;
                CheckData(units<=(INT32_MAX-size)/unitBytes,"Texture exceeds upload size representation");
                size+=units*unitBytes;
            }
            const auto pid=U(t.at("payload"));
            CheckData(pid<directory.size(),"Missing payload");
            const auto& e=directory[pid];
            CheckData(e.decoded==size,"Payload decoded size differs from resource description");
            tex.original_name=t.at("original_name").get<std::string>();
            CheckData(!tex.original_name.empty() && tex.original_name.find('\0')==std::string::npos &&
                (runtime || tex.original_name.size()<=256),"Invalid texture name");
            reserve(size);
            if(deferTextures) {
                tex.payload_id=pid;tex.payload_codec=e.codec;tex.payload_offset=e.offset;tex.payload_stored=e.stored;
            } else tex.data=TakePayload(t.at("payload"),size);
            ti.data_size=static_cast<uint32_t>(size);ti.reserved=2;tex.name=tex.original_name;
            ti.explicit_slot=static_cast<int32_t>(Crc(tex.original_name));
            return tex;
        };
        auto selectTexture=[&](uint32_t id)->uint32_t {
            if(auto found=textures.find(id);found!=textures.end()) return found->second;
            if(textures.size()>=limits.textures)
                throw ComponentDataError("Appearance exceeds "+std::to_string(limits.textures)+" texture bindings");
            BemTexture tex;
            try {
                tex=readTexture(id);
            } catch(const ComponentDataError&) {
                if(runtime) invalidTextures.insert(id);
                throw;
            }
            const auto tid=static_cast<uint32_t>(out.textures.size());
            textures.emplace(id,tid);
            out.textures.push_back(std::move(tex));
            return tid;
        };
        // Selected texture ids of a draw/keep list; a null slot keeps the native texture.
        auto selectTextures=[&](const J& refs,const char* duplicate)->uint64_t {
            uint64_t mask=0;
            for(const auto& ref:refs) {
                std::optional<uint32_t> id;
                if(ref.is_object()) id=slots.at(ref.at("slot").get<std::string>()); else id=U(ref);
                if(!id) continue;
                const auto tid=selectTexture(*id);
                CheckData(tid<std::numeric_limits<uint64_t>::digits,"Texture binding exceeds mask width");
                const auto bit=uint64_t{1}<<tid;
                CheckData(!(mask&bit),duplicate);mask|=bit;
            }
            return mask;
        };
        auto decodeComponent=[&](const J& op,uint32_t cid,BemComponent& c) {
            if(!skeletonResources.empty() && op.at("operation")=="replace" && !c.static_mesh) {
                const auto& targetComponent=m.at("target").at("components").at(cid);
                for(const auto& resourceId:skeletonResources) {
                    if(!targetComponent.at("bone_paths").contains(resourceId)) continue;
                    const auto& paths=targetComponent.at("bone_paths").at(resourceId);
                    const auto& binding=targetComponent.at("bind_space").at(resourceId);
                    const auto count=U(binding.at("count"));
                    const auto bytes=TakePayload(binding.at("poses"),uint64_t(count)*64);
                    BemComponentPalette palette;palette.resource_id=resourceId;
                    palette.bone_paths.reserve(paths.size());palette.bindposes.resize(count);
                    for(const auto& path:paths) palette.bone_paths.push_back(S(path,4096));
                    for(size_t i=0;i<count;++i)
                        std::memcpy(palette.bindposes[i].data(),bytes.data()+i*64,64);
                    c.skeleton_palettes.push_back(std::move(palette));
                }
                Check(!c.skeleton_palettes.empty(),"Selected component has no 1.6 resource palette");
            }
            const auto action=S(op.at("operation"));
            if(action!="replace") {
                c.info.flags=kComponentFlagNoGeometry|(action=="hide"?kComponentFlagHidden:0);
                if(action=="keep" && op.contains("material_overrides"))
                    for(const auto& override:op.at("material_overrides")) {
                        const auto mask=selectTextures(override.at("textures"),"Duplicate keep texture");
                        auto name=S(override.at("material_name"));
                        c.keep_material_overrides.push_back({U(override.at("material_slot")),Crc(name),mask});
                        c.keep_material_names.push_back(name);
                    }
                return;
            }
            const auto& mesh=m.at("meshes").at(U(op.at("mesh")));
            auto& h=c.info; h.vertex_count=RuntimeVertexCount(mesh);
            h.index_element_size=U(mesh.at("index_size")); h.stream_count=static_cast<uint32_t>(mesh.at("streams").size());
            std::vector<std::reference_wrapper<const J>> chosenDraws;
            if(usesOptions) {
                uint64_t count=0;
                for(const auto& draw:mesh.at("draws"))
                    if(!draw.contains("when") || Evaluate(draw.at("when"),selection.effective)) {
                        count+=U(draw.at("count"));CheckData(count<=UINT32_MAX,"Index count exceeds upload representation");
                        chosenDraws.emplace_back(draw);
                    }
                CheckData(!chosenDraws.empty(),"No selected draws");
                h.index_count=static_cast<uint32_t>(count);
            } else {
                h.index_count=U(mesh.at("index_count"));
                for(const auto& draw:mesh.at("draws")) chosenDraws.emplace_back(draw);
            }
            CheckData(h.vertex_count && h.index_count &&
                (h.index_element_size==2||h.index_element_size==4),"Invalid geometry counts/index type");
            // Vertex/index buffer counts and byte lengths are signed Int32 in
            // the native upload API. The selected payload budget still applies.
            CheckData(h.index_count<=INT32_MAX/h.index_element_size,
                "Geometry exceeds native upload representation");
            ValidateData(h.index_count%3==0,"Invalid triangle index count");
            std::array<uint32_t,3> strides{};
            for(size_t s=0;s<h.stream_count;++s) {
                const auto& stream=mesh.at("streams")[s]; strides[s]=U(stream.at("stride"));
                CheckData(strides[s],"Invalid stream stride"); ValidateData(runtime || strides[s]<=64,"Invalid stream stride");
                const auto size=uint64_t(h.vertex_count)*strides[s];
                reserve(size); c.streams[s]=TakePayload(stream.at("payload"),size);
            }
            h.stride0=strides[0]; h.stride1=strides[1]; h.stride2=strides[2];
            CheckData(c.static_mesh || h.stride2==4||h.stride2==12||((Since(2)||skip_validation)&&h.stride2==32),"Unsupported skin layout");
            const auto& attrs=mesh.at("attributes"); Check(attrs.is_array() && !attrs.empty() && attrs.size()<=16,"Invalid attributes");
            std::array<uint32_t,3> offsets{}; std::set<uint32_t> semantics;
            constexpr uint32_t sizes[]{4,2,1,1,2,2,1,1,2,2,4,4};
            for(const auto& a:attrs) {
                Check(a.is_array() && a.size()==5,"Attribute needs semantic/format/dimension/stream/offset");
                auto sem=U(a[0]),fmt=U(a[1]),dim=U(a[2]),stream=U(a[3]),off=U(a[4]);
                CheckData(sem<=13 && fmt<12 && dim>=1 && dim<=4 && stream<h.stream_count,"Invalid vertex attribute");
                CheckData(!c.static_mesh || (sem!=12 && sem!=13),"Static mesh has skin attributes"); ValidateData(semantics.insert(sem).second,"Invalid vertex attribute");
                ValidateData(off==offsets[stream],"Invalid vertex attribute offset"); offsets[stream]+=sizes[fmt]*dim;
                c.attributes.push_back({int32_t(sem),int32_t(fmt),int32_t(dim),int32_t(stream)});
            }
            // Stride 32 (float weights, UInt32 indices) is BEM 1.2's uncompressed native skin layout.
            const bool skin32=h.stride2==32;
            ValidateData(offsets==strides && (c.static_mesh || c.attributes.back()==std::array<int32_t,4>{13,skin32?10:6,4,2}),"Declaration/stride or skin indices differ");
            std::vector<std::array<int32_t,4>> skinAttributes;
            for(const auto& a:c.attributes) if(a[3]==2) skinAttributes.push_back(a);
            const std::vector<std::array<int32_t,4>> expectedSkin=h.stride2==4?
                std::vector<std::array<int32_t,4>>{{13,6,4,2}}:skin32?
                std::vector<std::array<int32_t,4>>{{12,0,4,2},{13,10,4,2}}:
                std::vector<std::array<int32_t,4>>{{12,4,4,2},{13,6,4,2}};
            ValidateData(c.static_mesh || skinAttributes==expectedSkin,"Unsupported skin declaration");
            c.layout_crc=Crc(std::string_view(reinterpret_cast<const char*>(c.attributes.data()),c.attributes.size()*16));
            c.morph=CaptureMorph(U(op.at("mesh")),c,ticks,selection);
            auto indexBytes=uint64_t(h.index_count)*h.index_element_size; reserve(indexBytes);
            if(usesOptions) {
                if(loading_optimization && chosenDraws.size()==1)
                    c.indices=TakePayload(chosenDraws.front().get().at("indices"),indexBytes);
                else {
                    c.indices.reserve(static_cast<size_t>(indexBytes));
                    for(const J& draw:chosenDraws)
                        AppendPayload(draw.at("indices"),uint64_t(U(draw.at("count")))*h.index_element_size,c.indices);
                }
                CheckData(c.indices.size()==indexBytes,"Selected index buffer differs");
            } else c.indices=TakePayload(mesh.at("indices"),indexBytes);
            if (h.index_element_size==2) PrepareIndices<uint16_t>(c);
            else PrepareIndices<uint32_t>(c);
            const auto& bones=mesh.at("bones"); Check(bones.is_array() && (c.static_mesh?bones.empty():!bones.empty()),"Invalid palette");
            CheckData(bones.size()<=INT32_MAX,"Invalid palette");
            ValidateData(runtime || bones.size()<=256,"Invalid palette");
            for(const auto& b:bones) {
                auto donor=U(b.at("component")), index=U(b.at("index")); auto name=S(b.at("name"));
                CheckData(donor<info.component_names.size() && index<m.at("target").at("components").at(donor).at("bone_names").size(),"Bone reference outside donor table");
                ValidateData(m.at("target").at("components").at(donor).at("bone_names").at(index)==name,"Bone identity differs");
                c.bones.push_back({localComponent(donor),index,Crc(name)}); c.bone_names.push_back(name);
                const auto& aliases=boneAliases.at(donor); auto alias=aliases.find(index);
                c.bone_aliases.push_back(alias==aliases.end()?std::vector<std::string>{}:alias->second);
                std::array<std::vector<std::string>,2> resourceAliases{};
                const auto& resourceTable=boneAliasResources.at(donor); auto resourceAlias=resourceTable.find(index);
                if(resourceAlias!=resourceTable.end()) resourceAliases=resourceAlias->second;
                c.bone_aliases_by_resource.push_back(std::move(resourceAliases));
            }
            uint32_t skinPaletteCount=static_cast<uint32_t>(c.bones.size());
            if(Since(6) && !c.static_mesh) {
                const auto& targetComponent=m.at("target").at("components").at(cid);
                for(const auto& resourceId:skeletonResources) if(targetComponent.at("bone_paths").contains(resourceId))
                    skinPaletteCount=std::max(skinPaletteCount,static_cast<uint32_t>(targetComponent.at("bone_paths").at(resourceId).size()));
            }
            if(!c.static_mesh) PrepareSkin(c,skinPaletteCount);
            CheckData(!chosenDraws.empty() && chosenDraws.size()<=INT32_MAX,"Invalid draws");
            ValidateData(runtime || chosenDraws.size()<=256,"Selected draw limit exceeded");
            c.draws.reserve(chosenDraws.size()); c.material_names.reserve(chosenDraws.size());
            c.draw_material_overrides.reserve(chosenDraws.size());
            uint64_t end=0;
            for(const J& d:chosenDraws) {
                auto start=usesOptions?static_cast<uint32_t>(end):U(d.at("start"));
                auto count=U(d.at("count")),donor=U(d.at("material_component")),slot=U(d.at("material_slot")); auto name=S(d.at("material_name"));
                CheckData(start<=h.index_count && count<=h.index_count-start,"Draw exceeds index buffer");
                CheckData(count && donor<info.component_names.size() && slot<m.at("target").at("components").at(donor).at("materials").size(),"Material reference outside donor table");
                ValidateData(start==end && count%3==0 && m.at("target").at("components").at(donor).at("materials").at(slot)==name,"Invalid material draw"); end+=count;
                const auto mask=selectTextures(d.at("textures"),"Duplicate draw texture");
                BemMaterialOverrides overrides;
                if(d.contains("material_overrides")) {
                    const auto& ov=d.at("material_overrides");
                    Check(ov.is_object(),"material_overrides must be an object");
                    ReadMaterialRenderState(ov, &overrides);
                    if(ov.contains("floats")) {
                        const auto& fl=ov.at("floats"); Check(fl.is_object(),"floats must be an object");
                        Validate(runtime || fl.size()<=32u,"Too many float overrides");
                        for(auto it=fl.begin();it!=fl.end();++it) {
                            Validate(ValidOverrideProperty(it.key(),skip_validation),"Invalid float property name");
                            float val=it.value().get<float>();
                            Validate(ValidOverrideFloat(val,skip_validation),"Invalid float value");
                            if(skip_validation) val=std::clamp(val,-128.0f,128.0f);
                            overrides.floats.emplace_back(it.key(),val);
                        }
                    }
                    if(ov.contains("colors")) {
                        const auto& cl=ov.at("colors"); Check(cl.is_object(),"colors must be an object");
                        Validate(runtime || cl.size()<=16u,"Too many color overrides");
                        for(auto it=cl.begin();it!=cl.end();++it) {
                            Validate(ValidOverrideProperty(it.key(),skip_validation),"Invalid color property name");
                            const auto& arr=it.value(); Check(arr.is_array()&&arr.size()==4,"Color must have 4 channels");
                            std::array<float,4> cval{arr[0].get<float>(),arr[1].get<float>(),arr[2].get<float>(),arr[3].get<float>()};
                            for(float& ch:cval) {
                                Validate(std::isfinite(ch)&&(skip_validation||(ch>=0.0f&&ch<=8.0f)),"Invalid color channel value");
                                if(skip_validation) ch=std::clamp(ch,0.0f,8.0f);
                            }
                            overrides.colors.emplace_back(it.key(),cval);
                        }
                    }
                    if(ov.contains("vectors")) {
                        const auto& vl=ov.at("vectors"); Check(vl.is_object(),"vectors must be an object");
                        Validate(runtime || vl.size()<=8u,"Too many vector overrides");
                        for(auto it=vl.begin();it!=vl.end();++it) {
                            Validate(ValidOverrideProperty(it.key(),skip_validation),"Invalid vector property name");
                            const auto& arr=it.value(); Check(arr.is_array()&&arr.size()==4,"Vector must have 4 components");
                            std::array<float,4> vval{arr[0].get<float>(),arr[1].get<float>(),arr[2].get<float>(),arr[3].get<float>()};
                            for(float& vh:vval) {
                                Validate(std::isfinite(vh)&&(skip_validation||(vh>=-65536.0f&&vh<=65536.0f)),"Invalid vector component value");
                                if(skip_validation) vh=std::clamp(vh,-65536.0f,65536.0f);
                            }
                            overrides.vectors.emplace_back(it.key(),vval);
                        }
                    }
                    if(ov.contains("disable_keywords")) {
                        const auto& dk=ov.at("disable_keywords"); Check(dk.is_array(),"disable_keywords must be an array");
                        Validate(runtime || dk.size()<=16u,"Too many disable_keywords");
                        for(const auto& kw:dk) {
                            std::string kws=kw.get<std::string>();
                            Validate(ValidOverrideKeyword(kws,skip_validation),"Invalid keyword in disable_keywords");
                            overrides.disable_keywords.push_back(std::move(kws));
                        }
                    }
                    if(ov.contains("enable_keywords")) {
                        const auto& ek=ov.at("enable_keywords"); Check(ek.is_array(),"enable_keywords must be an array");
                        Validate(runtime || ek.size()<=16u,"Too many enable_keywords");
                        for(const auto& kw:ek) {
                            std::string kws=kw.get<std::string>();
                            Validate(ValidOverrideKeyword(kws,skip_validation),"Invalid keyword in enable_keywords");
                            overrides.enable_keywords.push_back(std::move(kws));
                        }
                    }
                }
                if (const auto bindings = d.find("material_parameter_bindings"); bindings != d.end())
                    ResolveDrawMaterialParameters(*bindings, parameters, ticks, &overrides);
                c.draws.push_back({start,count,localComponent(donor),slot,Crc(name),0,mask});
                c.draw_material_overrides.push_back(std::move(overrides));
                c.material_names.push_back(name);
            }
            ValidateData(end==h.index_count,"Draws must partition IB"); h.reserved0=static_cast<uint32_t>(c.bones.size()); h.reserved1=static_cast<uint32_t>(c.draws.size());
        };
        out.components.reserve(componentMap.size());
        for(const auto& op:selection.operations) {
            const auto cid=U(op.at("target")),local=localComponent(cid);
            auto* slot=runtime?&schedule.at(local):nullptr;
            const auto init=[&] {
                BemComponent c;
                c.skip_validation=skip_validation;
                c.info.component_id=local;
                c.manifest_component_id=cid;
                c.info.original_index_count=info.original_counts.at(cid);
                c.static_mesh=info.component_static.at(cid);
                return c;
            };
            auto c=init();
            const auto previousResident=resident;
            const auto previousTextures=out.textures.size();
            if(!slot || slot->issue.empty()) {
                currentUses=slot && loading_optimization?&slot->uses:nullptr;
                try {
                    decodeComponent(op,cid,c);
                } catch(const ComponentDataError& issue) {
                    if(!slot) throw;
                    // Undo only new texture reservations and retire all reads
                    // still owned by this slot. Earlier texture IDs and shared
                    // cache entries remain valid for independent components.
                    if(currentUses) for(const auto& [id,count]:*currentUses)
                        if(count) RetireUses(id,count,false);
                    resident=previousResident;
                    out.textures.resize(previousTextures);
                    std::erase_if(textures,[&](const auto& item){return item.second>=previousTextures;});
                    slot->issue=issue.what();
                }
                currentUses=nullptr;
            }
            if(slot && !slot->issue.empty()) {
                c=init();
                c.info.flags=kComponentFlagNoGeometry;
                c.runtime_omitted=true;
                c.omission_reason=std::move(slot->issue);
            }
            out.components.push_back(std::move(c));
        }
        out.header.texture_count=static_cast<uint32_t>(out.textures.size());
        if(Since(6)) out.root_offset=ReadRootOffset(m,skip_validation);
        if (const auto propOffsets=m.at("target").find("prop_offsets"); propOffsets!=m.at("target").end())
            for (const auto& [id,entries]:propOffsets->items())
                if (resourceSelection.empty() || id==resourceSelection)
                    out.prop_offsets.emplace_back(id,ReadPropOffsets(entries));
        Check(!loading_optimization || (payloadUses.empty() && cache.empty() && cacheBytes==0),
            "Selected payload consumers were not exhausted");
        if(runtime) {
            const auto failed=std::find_if(out.components.begin(),out.components.end(),
                [](const auto& c){return c.runtime_omitted;});
            if(!info.HasPrefabPlan() && failed!=out.components.end() && std::none_of(out.components.begin(),out.components.end(),[](const auto& c) {
                return !c.runtime_omitted && (!(c.info.flags&kComponentFlagNoGeometry) ||
                    (c.info.flags&kComponentFlagHidden) || !c.keep_material_overrides.empty());
            })) throw NoUsableChanges(failed->omission_reason);
        }
    }
};
template<class F> bool File(const std::filesystem::path& path,std::string& error,F action,bool skip_validation=false,bool loading_optimization=false,bool defer_textures=false,bool manifest_only=false,BemLoadMode mode=BemLoadMode::Strict) {
    error.clear(); try {
        std::ifstream in(path,std::ios::binary|std::ios::ate); Check(bool(in),"BEM package cannot be opened");
        auto size=in.tellg(); Check(size>=0,"BEM size unavailable"); Container c; c.skip_validation=skip_validation; c.loading_optimization=loading_optimization;
        c.deferTextures=defer_textures;
        c.runtime=mode==BemLoadMode::Runtime;
        c.manifestOnly=manifest_only;
        c.read=[&](uint64_t off,size_t count) {
            Check(off<=static_cast<uint64_t>(size) && count<=static_cast<uint64_t>(size)-off,"Truncated BEM");
            std::vector<uint8_t> bytes(count); in.seekg(static_cast<std::streamoff>(off));
            Check(bool(in.read(reinterpret_cast<char*>(bytes.data()),static_cast<std::streamsize>(count))),"BEM read failed"); return bytes; };
        c.Open(static_cast<uint64_t>(size)); action(c); return true;
    } catch(const std::exception& e) { error=e.what(); return false; }
}
}
struct BemPackageReader::Impl {
    std::ifstream file;
    Container container;
    struct Slice { uint32_t payload; uint64_t offset, size; };
    std::vector<Slice> slices;
};
BemPackageReader::BemPackageReader() = default;
BemPackageReader::~BemPackageReader() = default;
bool BemPackageReader::Open(const std::filesystem::path& path,std::string& error) {
    return Open(path,error,BemLoadMode::Strict);
}
bool BemPackageReader::Open(const std::filesystem::path& path,std::string& error,BemLoadMode mode,bool skip_validation) {
    error.clear(); impl_.reset();
    try {
        auto state=std::make_unique<Impl>();
        state->container.runtime=mode==BemLoadMode::Runtime;
        state->container.skip_validation=skip_validation;
        state->file.open(path,std::ios::binary|std::ios::ate);
        Check(bool(state->file),"BEM package cannot be opened");
        const auto size=state->file.tellg(); Check(size>=0,"BEM size unavailable");
        state->container.read=[p=state.get(),size=uint64_t(size)](uint64_t offset,size_t count) {
            Check(offset<=size && count<=size-offset,"Truncated BEM");
            std::vector<uint8_t> bytes(count); p->file.clear(); p->file.seekg(offset);
            Check(bool(p->file.read(reinterpret_cast<char*>(bytes.data()),count)),"BEM read failed");
            return bytes;
        };
        state->container.Open(uint64_t(size)); impl_=std::move(state); return true;
    } catch(const std::exception& e) { error=e.what(); return false; }
}
const BemPackageInfo& BemPackageReader::Info() const { return impl_->container.info; }
bool BemPackageReader::Snapshot(std::string_view requested,J& out,std::string& error) {
    error.clear();
    try {
        Check(bool(impl_),"Package reader is not open");
        auto& c=impl_->container; auto selected=c.Select(requested);
        impl_->slices.clear(); out=c.manifest;
        std::map<std::string,std::optional<uint32_t>> slots;
        if(out.contains("texture_slots")) for(const auto& slot:out.at("texture_slots")) {
            const J* chosen=nullptr;
            for(const auto& candidate:slot.at("candidates"))
                if(!candidate.contains("when") || Evaluate(candidate.at("when"),selected.effective)) {
                    Check(!chosen,"Texture slot has multiple selected candidates"); chosen=&candidate;
                }
            Check(chosen,"Texture slot has no selected candidate");
            slots.emplace(slot.at("id").get<std::string>(),chosen->at("texture").is_null()?
                std::nullopt:std::optional<uint32_t>(U(chosen->at("texture"))));
        }
        auto textures=[&](J& refs) {
            std::set<uint32_t> seen; J fixed=J::array();
            for(const auto& ref:refs) {
                auto id=ref.is_object()?slots.at(ref.at("slot").get<std::string>()):std::optional<uint32_t>(U(ref));
                if(id && seen.insert(*id).second) fixed.push_back(*id);
            }
            refs=std::move(fixed);
        };
        out["operations"]=selected.operations; std::set<uint32_t> meshes;
        std::sort(out["operations"].begin(),out["operations"].end(),[](const J& a,const J& b){return U(a.at("target"))<U(b.at("target"));});
        for(auto& op:out["operations"]) {
            op.erase("when");
            if(op.at("operation")=="replace") meshes.insert(U(op.at("mesh")));
            if(op.contains("material_overrides")) {
                J materials=J::array();
                for(auto material:op.at("material_overrides")) {
                    textures(material["textures"]);
                    if(!material.at("textures").empty()) materials.push_back(std::move(material));
                }
                if(materials.empty()) op.erase("material_overrides"); else op["material_overrides"]=std::move(materials);
            }
        }
        for(const auto id:meshes) {
            auto& mesh=out["meshes"].at(id); J draws=J::array();
            for(auto draw:mesh.at("draws")) {
                if(c.usesOptions && draw.contains("when") && !Evaluate(draw.at("when"),selected.effective)) continue;
                draw.erase("when"); textures(draw["textures"]);
                if(!c.usesOptions) {
                    const auto width=U(mesh.at("index_size"));
                    draw["indices"]=c.directory.size()+impl_->slices.size();
                    impl_->slices.push_back({U(mesh.at("indices")),uint64_t(U(draw.at("start")))*width,uint64_t(U(draw.at("count")))*width});
                    draw.erase("start");
                }
                draws.push_back(std::move(draw));
            }
            Check(!draws.empty(),"Selected replacement has no draws"); mesh["draws"]=std::move(draws);
            mesh.erase("indices"); mesh.erase("index_count");
        }
        return true;
    } catch(const std::exception& e) { error=e.what(); out=J(); return false; }
}
bool BemPackageReader::Composition(std::string_view requested,J& out,std::string& error) {
    error.clear();
    try {
        Check(bool(impl_),"Package reader is not open");
        auto& c=impl_->container; c.Select(requested);
        impl_->slices.clear(); out=c.manifest;
        if(c.usesOptions) {
            std::map<std::string,std::string> saved;
            while(!requested.empty()) {
                const auto end=requested.find('&'), colon=requested.find(':');
                const auto token=requested.substr(0,end);
                saved.emplace(std::string(token.substr(0,colon)),std::string(token.substr(colon+1)));
                requested=end==requested.npos?std::string_view{}:requested.substr(end+1);
            }
            for(auto& group:out["option_groups"]) {
                const auto id=group.at("id").get<std::string>();
                if(saved.contains(id)) group["default"]=saved.at(id);
            }
        } else {
            J choices=J::array();
            for(const auto& appearance:out.at("appearances"))
                choices.push_back({{"id",appearance.at("id")},{"name",appearance.at("name")}});
            out["option_groups"]=J::array({{{"id","appearance"},{"name","Appearance"},
                {"default",requested.empty()?out.at("default_appearance_id"):J(std::string(requested))},{"choices",choices}}});
            out["component_rules"]=J::array();
            for(const auto& component:out.at("target").at("components")) {
                J candidates=J::array();
                for(const auto& appearance:out.at("appearances")) for(auto op:appearance.at("components"))
                    if(op.at("target")==component.at("id")) {
                        op.erase("target"); op["when"]={{"eq",J::array({"appearance",appearance.at("id")})}};
                        candidates.push_back(std::move(op));
                    }
                out["component_rules"].push_back({{"target",component.at("id")},{"candidates",candidates}});
            }
            for(auto& mesh:out["meshes"]) {
                const auto width=U(mesh.at("index_size"));
                for(auto& draw:mesh["draws"]) {
                    const auto id=c.directory.size()+impl_->slices.size();
                    impl_->slices.push_back({U(mesh.at("indices")),uint64_t(U(draw.at("start")))*width,uint64_t(U(draw.at("count")))*width});
                    draw["indices"]=id; draw.erase("start");
                }
                mesh.erase("indices"); mesh.erase("index_count");
            }
            out.erase("appearances"); out.erase("default_appearance_id");
        }
        return true;
    } catch(const std::exception& e) {error=e.what();out=J();return false;}
}
bool BemPackageReader::ReadPayload(uint32_t id,uint64_t expected,std::vector<uint8_t>& out,std::string& error) {
    error.clear();out.clear();
    try {
        Check(bool(impl_) && expected>0 && expected<=64ull*1024*1024,"Invalid geometry payload size");
        auto& c=impl_->container;c.cache.clear();c.decoded=0;
        if(id<c.directory.size()) {
            Check(c.directory.at(id).decoded==expected,"Geometry payload length differs");
            out=c.Payload(id,expected);
        } else {
            const auto& slice=impl_->slices.at(id-c.directory.size());
            Check(slice.size==expected,"Legacy draw length differs");
            auto bytes=c.Payload(slice.payload,c.directory.at(slice.payload).decoded);
            Check(slice.offset<=bytes.size() && slice.size<=bytes.size()-slice.offset,"Legacy draw exceeds index payload");
            out.assign(bytes.begin()+slice.offset,bytes.begin()+slice.offset+slice.size);
        }
        c.cache.clear();c.decoded=0;return true;
    } catch(const std::exception& e) {error=e.what();return false;}
}
bool BemPackageReader::ReadAsset(uint32_t id,std::vector<uint8_t>& out,std::string& error) {
    error.clear(); out.clear();
    try {
        Check(bool(impl_),"Package reader is not open");
        auto& c=impl_->container;
        Check(id<c.directory.size(),"Missing prefab asset payload");
        const auto n=c.directory[id].decoded;
        Check(n && n<=c.limits.budget && n<=INT32_MAX,"Invalid prefab asset payload extent");
        out=c.DecodePayloadBytes(id);
        Check(out.size()==n,"Prefab asset payload size changed");
        return true;
    } catch(const std::exception& e) { out.clear(); error=e.what(); return false; }
}
bool BemPackageReader::CopyPayload(uint32_t id,std::ostream& out,uint32_t& codec,
        uint64_t& stored,uint64_t& decoded,const std::function<void()>& checkpoint,std::string& error) {
    error.clear();
    try {
        Check(bool(impl_),"Package reader is not open"); auto& c=impl_->container; checkpoint();
        if(id<c.directory.size() && !c.is_zip) {
            const auto& entry=c.directory.at(id); codec=entry.codec; stored=entry.stored; decoded=entry.decoded;
            for(uint64_t pos=0;pos<stored;) {
                checkpoint(); auto bytes=c.read(entry.offset+pos,size_t(std::min<uint64_t>(65536,stored-pos)));
                out.write(reinterpret_cast<const char*>(bytes.data()),bytes.size()); pos+=bytes.size();
                Check(bool(out),"Payload write failed");
            }
        } else {
            std::vector<uint8_t> bytes;
            if(id<c.directory.size()) bytes=c.Stored(id);
            else {
                const auto& slice=impl_->slices.at(id-c.directory.size());
                c.cache.clear(); c.decoded=0; bytes=c.Payload(slice.payload,c.directory.at(slice.payload).decoded);
                c.cache.clear(); c.decoded=0;
                Check(slice.offset<=bytes.size() && slice.size<=bytes.size()-slice.offset,"Legacy draw exceeds index payload");
                std::vector<uint8_t> sliced(bytes.begin()+slice.offset,bytes.begin()+slice.offset+slice.size); bytes.swap(sliced);
            }
            decoded=bytes.size(); Check(decoded>0,"Empty payload"); codec=0;
            std::vector<uint8_t> packed(ZSTD_compressBound(bytes.size()));
            auto size=ZSTD_compress(packed.data(),packed.size(),bytes.data(),bytes.size(),3); checkpoint();
            if(!ZSTD_isError(size) && size<bytes.size()) { packed.resize(size); bytes.swap(packed); codec=1; }
            stored=bytes.size(); out.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
            Check(bool(out),"Payload write failed");
        }
        return true;
    } catch(const std::exception& e) { error=e.what(); return false; }
}
bool ReadBemPackageInfo(const std::filesystem::path& path,BemPackageInfo& out,std::string& error,bool skip_validation,BemLoadMode mode) {
    out={}; return File(path,error,[&](Container& c){out=c.info;},skip_validation,false,false,false,mode);
}
bool ReadBemManagementInfo(const std::filesystem::path& path,BemPackageInfo& out,std::string& error,bool skip_validation,BemLoadMode mode) {
    out={}; return File(path,error,[&](Container& c){out=c.info;},skip_validation,false,false,true,mode);
}
bool ResolveBemSelection(const BemPackageInfo& info,std::string_view requested,
    std::string_view remembered,BemSelection& out,std::string& error) {
    out={}; error.clear();
    try {
        Check(bool(info.selection_metadata),"Selection metadata unavailable");
        const auto& manifest=info.selection_metadata->manifest;
        Container c; c.info.default_appearance=info.default_appearance; c.usesOptions=info.UsesOptions();
        const auto selected=c.Select(requested,&manifest); // same availability/constraints/operations as Decode
        BemSelection result;
        if(!info.UsesOptions()) result.options=requested.empty()?info.default_appearance:std::string(requested);
        else {
            std::map<std::string,std::string> saved;
            auto remaining=requested;
            while(!remaining.empty()) {
                const auto end=remaining.find('&'); const auto pair=remaining.substr(0,end); const auto colon=pair.find(':');
                saved.emplace(std::string(pair.substr(0,colon)),std::string(pair.substr(colon+1)));
                remaining=end==remaining.npos?std::string_view{}:remaining.substr(end+1);
            }
            for(const auto& group:manifest.at("option_groups")) {
                const auto id=group.at("id").get<std::string>();
                if(!result.options.empty()) result.options+='&';
                result.options+=id+":"+(saved.contains(id)?saved.at(id):group.at("default").get<std::string>());
                if(selected.effective.contains(id)) result.available_groups.push_back(id);
            }
            // Decode also requires exactly one selected texture-slot candidate.
            if(manifest.contains("texture_slots")) for(const auto& slot:manifest.at("texture_slots")) {
                size_t count=0;
                for(const auto& item:slot.at("candidates")) count+=!item.contains("when") || Evaluate(item.at("when"),selected.effective);
                Check(count==1,"Texture slot must have exactly one selected candidate");
            }
        }
        const auto& definitions=info.selection_metadata->parameters;
        auto ticks=ParseParameters(definitions,remembered,&result.parameters_saved);
        for(const auto& parameter:definitions) {
            const auto id=parameter.at("id").get<std::string>();
            const bool available=!parameter.contains("available_when") || Evaluate(parameter.at("available_when"),selected.effective);
            if(available) result.available_parameters.push_back(id);
            else ticks.at(id)=U(parameter.at("neutral"));
            if(!result.parameters.empty()) result.parameters+='&';
            result.parameters+=id+":"+std::to_string(ticks.at(id));
        }
        out=std::move(result); return true;
    } catch(const std::exception& e) {error=e.what(); return false;}
}
void SampleMorphChannel(const BemMorphChannel& channel,const BemMorphSet& set,
                        float range_low,float range_high,float weight,
                        std::vector<float>& accumulated) {
    if(accumulated.size()!=set.vertices.size()*3 || channel.frames.empty()) return;
    std::pair<uint32_t,float> resolved[2];size_t count=0;
    if(weight<0.0f) {
        // Restore path: the frame weights the load-time tick selected.
        for(const auto& entry:channel.settled) if(count<2) resolved[count++]=entry;
    } else {
        // Weight maps onto the parameter tick domain first (section 13 `range`),
        // then onto the authored frame ladder. Both ends are clamped: an odd
        // authoring decision must not become a crash inside the render tick.
        const double span=double(channel.max_tick-channel.min_tick);
        const float position=range_low+(range_high-range_low)*(weight<0.0f?0.0f:weight);
        long long tick=static_cast<long long>(channel.min_tick)+std::llround(span*double(position));
        tick=std::clamp<long long>(tick,channel.frames.front().tick,channel.frames.back().tick);
        auto right=std::lower_bound(channel.frames.begin(),channel.frames.end(),static_cast<uint32_t>(tick),
            [](const BemMorphFrame& frame,uint32_t probe){return frame.tick<probe;});
        if(right==channel.frames.end()) right=std::prev(channel.frames.end());
        if(right->tick==static_cast<uint32_t>(tick)) resolved[count++]={uint32_t(right-channel.frames.begin()),1.0f};
        else if(right!=channel.frames.begin()) {
            const auto& left=*(right-1);
            const double blend=double(tick-left.tick)/double(right->tick-left.tick);
            if(blend<1.0) resolved[count++]={uint32_t((right-1)-channel.frames.begin()),float(1.0-blend)};
            if(blend>0.0) resolved[count++]={uint32_t(right-channel.frames.begin()),float(blend)};
        }
    }
    for(size_t i=0;i<count;++i) {
        if(resolved[i].second==0.0f || resolved[i].first>=channel.frames.size()) continue;
        const auto& frame=channel.frames[resolved[i].first];
        if(frame.neutral) continue;
        for(const auto& delta:frame.deltas) {
            if(delta.index>=set.vertices.size()) continue;
            const size_t base=size_t(delta.index)*3;
            accumulated[base]+=resolved[i].second*delta.dx;
            accumulated[base+1]+=resolved[i].second*delta.dy;
            accumulated[base+2]+=resolved[i].second*delta.dz;
        }
    }
}
bool ResolveBemParameters(const BemPackageInfo& info,std::string_view requested,std::string& canonical,std::string& error) {
    canonical.clear();error.clear();
    try { ParseParameters(info.parameter_groups_json.empty()?J::array():J::parse(info.parameter_groups_json),requested,&canonical);return true; }
    catch(const std::exception& e) {error=e.what();canonical.clear();return false;}
}
bool ReadBemLoadPlan(const std::filesystem::path& path,BemLoadPlan& out,std::string& error,std::string_view appearance,bool skip_validation,std::string_view parameters,bool defer_texture_payloads,std::string_view resource_id,BemLoadMode mode) {
    out={};BemLoadPlan plan;
    if(!File(path,error,[&](Container& c){BemPocData unused;c.Decode(appearance,unused,parameters,&plan,resource_id);},skip_validation,false,defer_texture_payloads,false,defer_texture_payloads?mode:BemLoadMode::Strict)) return false;
    out=std::move(plan);return true;
}
bool LoadBem(const std::filesystem::path& path,BemPocData& out,std::string& error,std::string_view appearance,BemLoadStats* stats,bool skip_validation,bool loading_optimization,std::string_view parameters,uint64_t max_decoded_reservation,bool defer_texture_payloads,std::string_view resource_id,BemLoadMode mode,bool* all_components_omitted) {
    out={}; if(stats) *stats={};BemPocData parsed;
    if(all_components_omitted) *all_components_omitted=false;
    bool empty=false;
    std::shared_ptr<BemPayloadSource> source;
    if(defer_texture_payloads) {
        std::error_code size_error,time_error; source=std::make_shared<BemPayloadSource>(); source->path=path;
        source->file_size=std::filesystem::file_size(path,size_error);
        source->write_time=static_cast<int64_t>(std::filesystem::last_write_time(path,time_error).time_since_epoch().count());
        if(size_error || time_error) { error="BEM package generation unavailable"; return false; }
    }
    if(!File(path,error,[&](Container& c){
        if(source) source->zip=c.is_zip;
        try {
            if(max_decoded_reservation!=UINT64_MAX) {
                BemLoadPlan plan;BemPocData unused;c.Decode(appearance,unused,parameters,&plan,resource_id);
                Check(plan.reservation_bytes<=max_decoded_reservation,"Decoded reservation changed before load");
                c.payloadUses.clear();
            }
            c.stats=stats;c.Decode(appearance,parsed,parameters,nullptr,resource_id);
        } catch(const NoUsableChanges& issue) {
            if(!all_components_omitted) throw;
            empty=true;
            error=issue.what();
        }
    },skip_validation,loading_optimization,defer_texture_payloads,false,defer_texture_payloads?mode:BemLoadMode::Strict)) return false;
    if(source) {
        // The parsed directory belongs to the generation recorded above.
        std::error_code size_error,time_error;
        const auto size=std::filesystem::file_size(path,size_error);
        const auto time=std::filesystem::last_write_time(path,time_error);
        if(size_error || time_error || size!=source->file_size ||
            static_cast<int64_t>(time.time_since_epoch().count())!=source->write_time) {
            error="BEM package changed while loading"; return false;
        }
    }
    if(empty) {
        *all_components_omitted=true;
        return false;
    }
    parsed.payload_source=std::move(source);
    out=std::move(parsed); return true;
}
bool ExtractBemPayload(const std::filesystem::path& package,uint32_t payload_id,
    const std::filesystem::path& output,std::string& error) {
    return File(package,error,[&](Container& c){
        Check(payload_id<c.directory.size(),"Missing payload");
        const auto bytes=c.DecodePayloadBytes(payload_id);
        Check(!bytes.empty(),"Payload is empty");
        std::error_code fs_error;
        if(auto parent=output.parent_path(); !parent.empty())
            std::filesystem::create_directories(parent,fs_error);
        std::ofstream out(output,std::ios::binary|std::ios::trunc);
        Check(bool(out),"Cannot write the audio cache file");
        out.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        Check(bool(out),"Cannot write the audio cache file");
    },false,false,false,false);
}
bool VisitBemTexturePayload(const BemPayloadSource& source,const BemTexture& texture,
    const std::function<void(std::span<const uint8_t>)>& consume,std::string& error,int max_window_log) {
    error.clear();
    try {
        const uint64_t expected=texture.info.data_size;
        Check(texture.payload_id!=UINT32_MAX && texture.payload_codec<=1 && expected && texture.payload_stored &&
            expected<=INT32_MAX && (source.zip || texture.payload_codec || texture.payload_stored==expected),
            "Invalid deferred texture payload extent");
        std::error_code ec;
        const auto size=std::filesystem::file_size(source.path,ec);
        Check(!ec && size==source.file_size,"BEM package changed since the selection was loaded");
        const auto time=std::filesystem::last_write_time(source.path,ec);
        Check(!ec && static_cast<int64_t>(time.time_since_epoch().count())==source.write_time,"BEM package changed since the selection was loaded");
        std::ifstream in(source.path,std::ios::binary);Check(bool(in),"BEM package cannot be opened");
        if(source.zip) {
            // Each worker owns its reader. Do not reopen or reparse any JSON.
            struct Reader {
                mz_zip_archive zip{};
                ~Reader() { mz_zip_reader_end(&zip); }
            } reader;
            reader.zip.m_pIO_opaque=&in;
            reader.zip.m_pRead=[](void* opaque,mz_uint64 offset,void* buffer,size_t count)->size_t {
                auto& file=*static_cast<std::ifstream*>(opaque);
                file.seekg(static_cast<std::streamoff>(offset));
                return file.read(static_cast<char*>(buffer),static_cast<std::streamsize>(count))?count:0;
            };
            mz_zip_archive_file_stat member{};
            const auto index=static_cast<mz_uint>(texture.payload_offset);
            Check(index==texture.payload_offset && mz_zip_reader_init(&reader.zip,size,0) &&
                mz_zip_reader_file_stat(&reader.zip,index,&member) && member.m_comp_size==texture.payload_stored &&
                member.m_uncomp_size==expected,"Invalid deferred ZIP texture entry");
            struct Sink {
                const std::function<void(std::span<const uint8_t>)>& consume;
                uint64_t extent,received=0;
                std::exception_ptr failure{};
            } sink{consume,expected};
            auto write=[](void* opaque,mz_uint64 offset,const void* data,size_t count)->size_t {
                auto& output=*static_cast<Sink*>(opaque);
                if(offset!=output.received || count>output.extent-offset) return 0;
                try {output.consume({static_cast<const uint8_t*>(data),count});}
                catch(...){output.failure=std::current_exception();return 0;}
                output.received+=count;
                return count;
            };
            const auto ok=mz_zip_reader_extract_to_callback(&reader.zip,index,write,&sink,0);
            if(sink.failure) std::rethrow_exception(sink.failure);
            Check(ok && sink.received==expected,"Incomplete deferred ZIP texture entry");
            return true;
        }
        Check(texture.payload_offset<=size && texture.payload_stored<=size-texture.payload_offset,"Truncated BEM");
        in.seekg(static_cast<std::streamoff>(texture.payload_offset));
        std::vector<uint8_t> chunk(static_cast<size_t>(std::min<uint64_t>(texture.payload_stored,MiB)));
        uint64_t remaining=texture.payload_stored;
        if(!texture.payload_codec) {
            while(remaining) {
                const auto count=static_cast<size_t>(std::min<uint64_t>(remaining,chunk.size()));
                Check(bool(in.read(reinterpret_cast<char*>(chunk.data()),static_cast<std::streamsize>(count))),"BEM read failed");
                consume(std::span<const uint8_t>(chunk.data(),count));remaining-=count;
            }
            return true;
        }
        struct Stream {ZSTD_DStream* s=ZSTD_createDStream();~Stream(){ZSTD_freeDStream(s);}} stream;
        Check(stream.s && !ZSTD_isError(ZSTD_initDStream(stream.s)),"Zstd stream unavailable");
        if(max_window_log)Check(!ZSTD_isError(ZSTD_DCtx_setParameter(stream.s,ZSTD_d_windowLogMax,max_window_log)),"Invalid preview Zstd window limit");
        std::vector<uint8_t> decoded(MiB);uint64_t total=0;size_t status=1;bool first=true;
        while(remaining) {
            const auto count=static_cast<size_t>(std::min<uint64_t>(remaining,chunk.size()));
            Check(bool(in.read(reinterpret_cast<char*>(chunk.data()),static_cast<std::streamsize>(count))),"BEM read failed");remaining-=count;
            if(first){first=false;Check(ZSTD_getFrameContentSize(chunk.data(),count)==expected,"Zstd frame extent/content size differs");}
            ZSTD_inBuffer input{chunk.data(),count,0};
            while(input.pos<input.size) {
                Check(status!=0,"Trailing bytes after Zstd frame");const auto consumed=input.pos;
                ZSTD_outBuffer output{decoded.data(),decoded.size(),0};
                status=ZSTD_decompressStream(stream.s,&output,&input);
                Check(!ZSTD_isError(status),"Invalid Zstd payload or preview window limit exceeded");
                Check(output.pos<=expected-total,"Zstd frame exceeds texture size");total+=output.pos;
                if(output.pos)consume(std::span<const uint8_t>(decoded.data(),output.pos));
                Check(status==0 || input.pos!=consumed || output.pos,"Zstd stream made no progress");
            }
        }
        Check(status==0 && total==expected,"Invalid Zstd payload");return true;
    } catch(const std::exception& e){error=e.what();return false;}
}
bool DecodeBemTexturePayload(const BemPayloadSource& source,const BemTexture& texture,std::vector<uint8_t>& out,std::string& error) {
    out.clear();error.clear();
    try {
        Check(texture.info.data_size && texture.info.data_size<=INT32_MAX,"Invalid deferred texture payload extent");
        out.resize(texture.info.data_size);size_t offset=0;
        if(VisitBemTexturePayload(source,texture,[&](std::span<const uint8_t> bytes){
            Check(bytes.size()<=out.size()-offset,"Texture exceeds declared size");
            std::memcpy(out.data()+offset,bytes.data(),bytes.size());offset+=bytes.size();
        },error))return true;
    }catch(const std::exception& e){error=e.what();}
    out.clear();out.shrink_to_fit();return false;
}
bool ParseBem(std::span<const uint8_t> bytes,BemPocData& out,std::string& error,bool skip_validation,bool loading_optimization,std::string_view resource_id) {
    out={}; error.clear(); try {
        Container c; c.skip_validation=skip_validation; c.loading_optimization=loading_optimization; c.read=[&](uint64_t off,size_t n) { Check(off<=bytes.size() && n<=bytes.size()-off,"Truncated BEM");
            return std::vector<uint8_t>(bytes.begin()+off,bytes.begin()+off+n); };
        c.Open(bytes.size()); BemPocData parsed; c.Decode({},parsed,{},nullptr,resource_id); out=std::move(parsed); return true;
    } catch(const std::exception& e) {error=e.what(); return false;}
}
// Inserts one root-level manifest field by editing the manifest bytes in place,
// so every payload block is copied verbatim. The Android installer uses this to
// backfill `game_baseline` into packages built before section 15 existed without
// paying for a texture decode/re-encode cycle.
bool InsertBemManifestField(const std::filesystem::path& input,const std::filesystem::path& output,
    std::string_view name,std::string_view value,std::string& error) {
    try {
        std::ifstream in(input,std::ios::binary); Check(bool(in),"Cannot open package");
        Header header{}; in.read(reinterpret_cast<char*>(&header),sizeof(header));
        Check(in.gcount()==static_cast<std::streamsize>(sizeof(header)),"Truncated BEM header");
        Check(std::memcmp(header.magic,"BEM\0PKG\0",8)==0 && Supported(header.major,header.minor) && header.size==sizeof(Header) && !header.flags,
            "Unsupported BEM header");
        Check(header.manifest>0 && header.manifest<=4*MiB,"Invalid BEM manifest size");
        auto fileSize=std::filesystem::file_size(input);
        Check(header.file==fileSize && fileSize>=sizeof(Header)+header.manifest &&
            header.count<=(fileSize-sizeof(Header)-header.manifest)/sizeof(Entry),"Invalid BEM file length");
        std::string manifest(static_cast<size_t>(header.manifest),'\0');
        in.read(manifest.data(),static_cast<std::streamsize>(manifest.size()));
        Check(in.gcount()==static_cast<std::streamsize>(manifest.size()),"Truncated BEM manifest");
        std::vector<Entry> entries(header.count);
        if(header.count) {
            in.read(reinterpret_cast<char*>(entries.data()),static_cast<std::streamsize>(entries.size()*sizeof(Entry)));
            Check(in.gcount()==static_cast<std::streamsize>(entries.size()*sizeof(Entry)),"Truncated payload directory");
        }
        uint64_t end=sizeof(Header)+header.manifest+entries.size()*sizeof(Entry);
        for(const auto& e:entries) {
            Check(e.codec<=1 && !e.reserved && e.offset==end && e.stored>0,"Invalid payload directory");
            end+=e.stored;
        }
        Check(end==fileSize,"Trailing or missing package bytes");
        // Extension data can contain a key or a string with the same name.
        // Only the root field makes a backfill redundant.
        if(ParseManifest(manifest).contains(std::string(name))) {error="Field already present";return false;}
        auto open=manifest.find_first_not_of(" \t\r\n");
        Check(open!=std::string::npos && manifest[open]=='{',"Manifest does not open with an object");
        auto next=manifest.find_first_not_of(" \t\r\n",open+1);
        const bool empty=next!=std::string::npos && manifest[next]=='}';
        std::string fragment=J(std::string(name)).dump();
        fragment+=':'; fragment+=value;
        if(!empty) fragment+=',';
        manifest.insert(open+1,fragment);
        Check(manifest.size()<=4*MiB,"Manifest too large after insertion");
        Check(ParseManifest(manifest).contains(std::string(name)),"Inserted field does not read back");
        uint64_t offset=sizeof(Header)+manifest.size()+entries.size()*sizeof(Entry);
        for(auto& e:entries) {e.offset=offset;offset+=e.stored;}
        Check(offset<=2ull*1024*MiB,"Package exceeds 2 GiB");
        Header written{}; std::memcpy(written.magic,"BEM\0PKG\0",8);
        written.major=header.major; written.minor=header.minor; written.size=sizeof(Header);
        written.file=offset; written.manifest=manifest.size(); written.count=header.count;
        std::ofstream out(output,std::ios::binary); Check(bool(out),"Cannot create output package");
        out.write(reinterpret_cast<const char*>(&written),sizeof(written));
        out.write(manifest.data(),static_cast<std::streamsize>(manifest.size()));
        if(!entries.empty())
            out.write(reinterpret_cast<const char*>(entries.data()),static_cast<std::streamsize>(entries.size()*sizeof(Entry)));
        std::array<char,65536> buffer{};
        while(in) {in.read(buffer.data(),static_cast<std::streamsize>(buffer.size()));
            out.write(buffer.data(),in.gcount());}
        Check(in.eof(),"Package read failed");
        out.close(); Check(bool(out),"Output flush failed");
        // Read the result back through the same validator the runtime uses.
        BemPackageInfo check; std::string failure;
        Check(ReadBemPackageInfo(output,check,failure),"Inserted package does not validate: "+failure);
        return true;
    } catch(const std::exception& failure) {
        error=failure.what();
        std::error_code ignored; std::filesystem::remove(output,ignored);
        return false;
    }
}

std::vector<std::string> AndroidInstallResources(const BemPackageInfo& info) {
    if(info.resources.empty()) return {""};
    std::vector<std::string> ids;
    for(const auto platform:{"android-arm64","windows-x64"}) {
        for(const auto& resource:info.resources)
            if(std::find(resource.platforms.begin(),resource.platforms.end(),platform)!=resource.platforms.end())
                ids.push_back(resource.id);
        if(!ids.empty()) break;
    }
    return ids;
}
bool RewriteBemTextures(const std::filesystem::path& input,const std::filesystem::path& output,
    const TextureTransform& transform,const std::function<void()>& checkpoint,std::string& report,std::string& error,
    bool skip_validation,BemLoadMode mode) {
    // Caller owns a unique staging directory. Never overwrite a published package.
    if (std::filesystem::exists(output)) { error="Output already exists"; return false; }
    auto spool=output; spool += ".payloads";
    if (std::filesystem::exists(spool)) { error="Staging payload file already exists"; return false; }
    bool ok=File(input,error,[&](Container& c) {
        std::vector<std::string> validationSelections=c.info.appearances;
        if(c.usesOptions) validationSelections.push_back(c.info.default_options);
        // Each resource has its own component IDs, texture mask and budget.
        // A staged conversion may preserve existing omissions but never cause
        // a previously usable slot to disappear.
        const auto resources=c.runtime?AndroidInstallResources(c.info):std::vector<std::string>{""};
        auto omitted=[](const BemPocData& parsed) {
            std::vector<std::pair<uint32_t,std::string>> result;
            for(const auto& component:parsed.components) if(component.runtime_omitted)
                result.emplace_back(component.info.component_id,component.omission_reason);
            return result;
        };
        struct Selection {
            std::string appearance,resource,emptyReason;
            std::vector<std::pair<uint32_t,std::string>> omissions;
        };
        std::vector<Selection> checks;
        bool anyUsable=false;
        for(const auto& appearance:validationSelections) for(const auto& resource:resources) {
            checkpoint(); BemPocData parsed;c.decoded=0;
            auto& check=checks.emplace_back();
            check.appearance=appearance;check.resource=resource;
            try {
                c.Decode(appearance,parsed,{},nullptr,resource);
                check.omissions=omitted(parsed);
                anyUsable=true;
            } catch(const NoUsableChanges& issue) {
                check.emptyReason=issue.what();
            }
        }
        Check(anyUsable,"No usable resource selection before texture conversion");
        std::ofstream data(spool,std::ios::binary); Check(bool(data),"Cannot create staging payloads");
        std::vector<Entry> entries;
        auto append=[&](uint32_t codec,uint64_t decoded,const std::vector<uint8_t>& bytes) {
            Check(entries.size()<c.limits.directory,"Installed payload directory exceeds limit");
            auto id=entries.size(); entries.push_back({codec,0,0,bytes.size(),decoded});
            data.write(reinterpret_cast<const char*>(bytes.data()),bytes.size()); Check(bool(data),"Staging disk write failed");
            return id;
        };
        // A full RGBA mip chain may already occupy hundreds of MiB. Stream
        // the compressed frame into the existing spool instead of allocating
        // another full-sized output buffer. We never write more than the raw
        // size, so a raw fallback overwrites every byte of a partial frame.
        std::unique_ptr<ZSTD_CCtx,decltype(&ZSTD_freeCCtx)> compressor(ZSTD_createCCtx(),ZSTD_freeCCtx);
        std::vector<uint8_t> packed(ZSTD_CStreamOutSize());
        auto appendPacked=[&](const std::vector<uint8_t>& bytes,int level) {
            const auto start=data.tellp();
            Check(start>=0,"Staging payload position unavailable");
            auto* ctx=compressor.get();
            if(ctx && !ZSTD_isError(ZSTD_CCtx_reset(ctx,ZSTD_reset_session_only)) &&
                !ZSTD_isError(ZSTD_CCtx_setParameter(ctx,ZSTD_c_compressionLevel,level)) &&
                !ZSTD_isError(ZSTD_CCtx_setPledgedSrcSize(ctx,bytes.size()))) {
                ZSTD_inBuffer inputBytes{bytes.data(),0,0};
                size_t stored=0;
                for(;;) {
                    checkpoint();
                    inputBytes.size=std::min(bytes.size(),inputBytes.pos+size_t(MiB));
                    const bool last=inputBytes.size==bytes.size();
                    ZSTD_outBuffer outputBytes{packed.data(),packed.size(),0};
                    const auto before=inputBytes.pos;
                    const auto status=ZSTD_compressStream2(ctx,&outputBytes,&inputBytes,
                        last?ZSTD_e_end:ZSTD_e_continue);
                    if(ZSTD_isError(status) || outputBytes.pos>=bytes.size()-stored ||
                        (!outputBytes.pos && before==inputBytes.pos && (status || !last))) break;
                    if(outputBytes.pos) {
                        data.write(reinterpret_cast<const char*>(packed.data()),outputBytes.pos);
                        Check(bool(data),"Staging disk write failed");
                        stored+=outputBytes.pos;
                    }
                    if(last && status==0 && inputBytes.pos==bytes.size()) {
                        Check(entries.size()<c.limits.directory,"Installed payload directory exceeds limit");
                        entries.push_back({1,0,0,stored,bytes.size()});
                        return entries.size()-1;
                    }
                }
                data.seekp(start);
                Check(bool(data),"Staging payload rewind failed");
            }
            return append(0,bytes.size(),bytes);
        };
        std::map<uint32_t,size_t> copied;
        auto copy=[&](BemJson& ref,const std::vector<uint8_t>* raw=nullptr) {
            auto old=U(ref); auto it=copied.find(old);
            if(it==copied.end()) { checkpoint(); const auto& e=c.directory.at(old);
                const auto id=e.codec?append(e.codec,e.decoded,c.Stored(old)):
                    raw?appendPacked(*raw,9):appendPacked(c.Stored(old),9);
                it=copied.emplace(old,id).first; }
            ref=it->second;
        };
        auto manifest=c.manifest;
        // A ZIP container has no binary header, so a packer may record the version in the
        // manifest instead. The rewritten binary carries it in the header, so drop the hint.
        if(c.is_zip) manifest.erase("format_version");
        BemJson changes=BemJson::array();
        // Identical texture descriptors share converted output; geometry/texture aliases are kept separate.
        std::map<std::string,BemJson> converted;
        auto convertTexture=[&](size_t i) {
            auto& texture=manifest["textures"][i];
            checkpoint(); auto key=texture.dump(); auto found=converted.find(key);
            if(found!=converted.end()) { texture=found->second; return; }
            auto original=texture; auto id=U(texture.at("payload"));
            Check(c.directory.at(id).decoded<=c.limits.budget && c.directory[id].decoded<=INT32_MAX,
                "Texture exceeds native upload or selection budget");
            auto bytes=c.DecodePayloadBytes(id);
            // A descriptor already rejected by the source validation cannot
            // be fed to a codec. Preserve its bytes and identity unchanged.
            if(!c.invalidTextures.contains(static_cast<uint32_t>(i))) transform(c.manifest,texture,bytes);
            Check(!bytes.empty() && bytes.size()<=c.limits.budget && bytes.size()<=INT32_MAX,
                "Converted texture exceeds native upload or selection budget");
            if(texture == original) {
                if(c.directory[id].codec) std::vector<uint8_t>().swap(bytes);
                copy(texture["payload"],&bytes);
            } else {
                texture["payload"]=appendPacked(bytes,3);
            }
            converted.emplace(key,texture);
            changes.push_back({{"name",texture.at("original_name")},{"source_format",original.at("format")},
                {"format",texture.at("format")},{"bytes",entries.at(U(texture.at("payload"))).decoded}});
        };
        std::set<size_t> prepared;
        if(c.major==2) {
            // Keep every original payload ID. This preserves author extensions
            // and nested plans even if an optional operation is unknown here.
            // A texture may be transformed in its existing directory slot only
            // when it is the sole use. Aliases to other assets retain the
            // original bytes and any converted variants get new IDs.
            std::map<uint32_t,size_t> exclusive;
            std::set<uint32_t> aliases;
            for(size_t i=0;i<manifest.at("textures").size();++i) {
                const auto id=U(manifest.at("textures")[i].at("payload"));
                if(!exclusive.emplace(id,i).second) aliases.insert(id);
            }
            const auto protect=[&](const J& ref) {
                if(ref.is_number_integer()) aliases.insert(U(ref));
            };
            for(const auto& [key,item]:manifest.items()) {
                if(key=="preview" || key=="ui") protect(item);
                else if(key!="textures") VisitPayloadReferences(item,protect);
            }
            for(const auto& mesh:manifest.at("meshes")) {
                if(c.usesOptions) for(const auto& draw:mesh.at("draws")) protect(draw.at("indices"));
                else protect(mesh.at("indices"));
            }
            const auto& target=manifest.at("target");
            if(auto skeletons=target.find("skeletons");skeletons!=target.end()) {
                for(const auto& skeleton:*skeletons) {
                    const auto& poses=skeleton.at("rest_poses");
                    protect(poses.at("source_payload"));
                    protect(poses.at("target_payload"));
                }
                for(const auto& component:target.at("components"))
                    if(auto bindings=component.find("bind_space");bindings!=component.end())
                        for(const auto& binding:*bindings) protect(binding.at("poses"));
            }
            for(uint32_t id=0;id<c.directory.size();++id) {
                if(auto owner=exclusive.find(id);owner!=exclusive.end() && !aliases.contains(id)) {
                    convertTexture(owner->second);
                    prepared.insert(owner->second);
                } else {
                    J ref=id;
                    copy(ref);
                }
                Check(entries.size()==size_t(id)+1,"Rewritten directory ordering changed");
            }
        } else {
            for(auto& mesh:manifest["meshes"]) {
                for(auto& stream:mesh["streams"]) copy(stream["payload"]);
                if(c.usesOptions) for(auto& draw:mesh["draws"]) copy(draw["indices"]);
                else copy(mesh["indices"]);
            }
            if(manifest.contains("mesh_deformations")) for(auto& channel:manifest["mesh_deformations"])
                for(auto& frame:channel["frames"]) if(frame.contains("payload")) copy(frame["payload"]);
            auto& target=manifest.at("target");
            if(auto skeletons=target.find("skeletons");skeletons!=target.end()) {
                for(auto& skeleton:*skeletons) {
                    auto& poses=skeleton.at("rest_poses");
                    copy(poses.at("source_payload"));
                    copy(poses.at("target_payload"));
                }
                for(auto& component:target.at("components")) {
                    if(auto bindings=component.find("bind_space");bindings!=component.end())
                        for(auto& binding:*bindings) copy(binding.at("poses"));
                }
            }
            if(manifest.contains("drivers")) for(auto& driver:manifest["drivers"])
                if(driver.contains("sound") && driver.at("sound").contains("payload")) copy(driver["sound"]["payload"]);
            for(const auto* field:{"preview","ui"}) if(manifest.contains(field)) copy(manifest[field]);
        }
        // Named ZIP members are not numbered payloads. Only materialize them
        // when rewriting the archive as a binary package, never during rendering.
        if(!c.zipAssets.empty()){
            struct Writer {
                mz_zip_archive zip{};
                ~Writer(){if(zip.m_pState)mz_zip_writer_end(&zip);}
            } ui;
            uint64_t total=0;
            for(const auto& [name,index]:c.zipAssets){
                checkpoint();
                mz_zip_archive_file_stat st{};
                Check(mz_zip_reader_file_stat(&c.zip,index,&st),"Invalid ZIP asset");
                const bool cover=name=="preview.png";
                if(cover) Check(st.m_uncomp_size<=8u*1024*1024,"Package preview exceeds 8 MiB");
                else {
                    Check(st.m_uncomp_size<=512u*1024*1024-total,"UI assets exceed 512 MiB");
                    total+=st.m_uncomp_size;
                }
                std::vector<uint8_t> bytes(static_cast<size_t>(st.m_uncomp_size));
                Check(mz_zip_reader_extract_to_mem(&c.zip,index,bytes.data(),bytes.size(),0),"Cannot read ZIP asset");
                if(cover){
                    Check(bytes.size()>=8&&!std::memcmp(bytes.data(),"\x89PNG\r\n\x1a\n",8),"Invalid package preview");
                    manifest["preview"]=append(0,bytes.size(),bytes);
                }else{
                    const auto relative=name.substr(3);
                    Check(!relative.empty() && relative.front()!='/' && relative.find(':')==std::string::npos &&
                        ("/"+relative+"/").find("/../")==std::string::npos,"Invalid UI asset path");
                    if(relative=="index.html")Check(!bytes.empty(),"Empty UI entry");
                    if(!ui.zip.m_pState)Check(mz_zip_writer_init_heap(&ui.zip,0,0),"Cannot create UI archive");
                    Check(mz_zip_writer_add_mem(&ui.zip,relative.c_str(),bytes.data(),bytes.size(),6),"Cannot add UI resource");
                }
            }
            if(ui.zip.m_pState){
                void* raw=nullptr;size_t length=0;
                Check(mz_zip_writer_finalize_heap_archive(&ui.zip,&raw,&length),"Cannot finalize UI archive");
                std::unique_ptr<void,decltype(&mz_free)> owner(raw,mz_free);
                Check(length<=512u*1024*1024,"UI archive exceeds 512 MiB");
                auto* begin=static_cast<uint8_t*>(raw);
                manifest["ui"]=append(0,length,std::vector<uint8_t>(begin,begin+length));
            }
        }
        for(size_t i=0;i<manifest["textures"].size();++i) if(!prepared.contains(i)) convertTexture(i);
        data.close(); Check(bool(data),"Payload flush failed"); checkpoint();
        bool astc=false; for(const auto& t:manifest["textures"]) if(U(t["format"])>=48 && U(t["format"])<=50) astc=true;
        auto& capabilities=manifest["required_capabilities"];
        const auto astcCapability=std::find(capabilities.begin(),capabilities.end(),"texture-astc");
        if(astc && astcCapability==capabilities.end()) capabilities.push_back("texture-astc");
        if(!astc && astcCapability!=capabilities.end()) capabilities.erase(astcCapability);
        manifest["android_install"]={{"revision",1},{"source_platform",manifest["target"].value("platform","windows-x64")}};
        auto json=manifest.dump(); Check(json.size()<=4*MiB,"Installed manifest exceeds limit");
        uint64_t offset=sizeof(Header)+json.size()+entries.size()*sizeof(Entry);
        for(auto& e:entries) {e.offset=offset;offset+=e.stored;}
        Check(offset<=2ull*1024*MiB,"Installed package exceeds 2 GiB");
        Header header{}; std::memcpy(header.magic,"BEM\0PKG\0",8); header.major=c.major;header.minor=c.minor;header.size=sizeof(Header);
        header.file=offset;header.manifest=json.size();header.count=static_cast<uint32_t>(entries.size());
        std::ofstream out(output,std::ios::binary); Check(bool(out),"Cannot create installed package");
        out.write(reinterpret_cast<const char*>(&header),sizeof(header)); out.write(json.data(),json.size());
        out.write(reinterpret_cast<const char*>(entries.data()),entries.size()*sizeof(Entry));
        std::ifstream payloads(spool,std::ios::binary); std::array<char,65536> buffer{};
        while(payloads) {checkpoint();payloads.read(buffer.data(),buffer.size());out.write(buffer.data(),payloads.gcount());}
        Check(payloads.eof(),"Staging read failed"); out.close(); Check(bool(out),"Installed package flush failed");
        for(const auto& check:checks) {
            checkpoint();BemPocData parsed;std::string failure;bool empty=false;
            const bool loaded=LoadBem(output,parsed,failure,check.appearance,nullptr,skip_validation,true,{},
                UINT64_MAX,true,check.resource,mode,&empty);
            if(!loaded && empty && check.emptyReason==failure) continue;
            Check(loaded,"Installed validation: "+failure);
            Check(check.emptyReason.empty() && omitted(parsed)==check.omissions,
                "Texture conversion changed the set of usable components");
            for(const auto& texture:parsed.textures) {
                checkpoint();
                if(!VisitBemTexturePayload(*parsed.payload_source,texture,
                    [&](std::span<const uint8_t>){checkpoint();},failure))
                    throw std::runtime_error("Installed texture validation: "+failure);
            }
        }
        BemJson summary={{"package_id",c.info.package_id},{"character_id",c.info.character_id},{"name",c.info.name},
            {"target_kind",c.info.target_kind},{"target_id",c.info.target_id},{"resource_keys",c.info.resource_keys},
            {"textures",changes},{"bytes",offset},{"revision",1},{"bem_major",c.major},{"bem_minor",c.minor}};
        if(c.usesOptions) {summary["default_options"]=c.info.default_options;
            summary["option_groups"]=manifest.at("option_groups");
            summary["selection_constraints"]=manifest.value("selection_constraints",J::array());}
        else {summary["default_appearance"]=c.info.default_appearance;summary["appearances"]=c.info.appearances;}
        summary["parameters"]=c.parameters;
        summary["parameter_groups_json"]=c.info.parameter_groups_json;
        summary["default_parameters"]=c.info.default_parameters;
        report=summary.dump();
    },skip_validation,true,true,false,mode);
    std::error_code ignored; std::filesystem::remove(spool,ignored);
    if(!ok) std::filesystem::remove(output,ignored);
    return ok;
}
}
