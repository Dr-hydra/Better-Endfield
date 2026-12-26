#pragma once
#include <algorithm>
#include <cstdint>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace BetterEndfieldNext::CustomModel::GenericMatching {
enum class Region { Unknown, Lod0, Lod1, Lod2, Lod3, MobileProxy, DesktopProxy, Explicit };
struct ReceiverKey {
    std::string character, resource, path;
    Region region=Region::Unknown;
    bool operator==(const ReceiverKey&) const = default;
};
inline Region ClassifyReceiver(std::string_view path) {
    constexpr std::string_view prefixes[]{"Mesh_all/lod0/","Mesh_all/lod1/","Mesh_all/lod2/",
        "Mesh_all/lod3/","Shadow_Proxy/SP_Mobile/","Shadow_Proxy/SP_Desktop/"};
    constexpr Region regions[]{Region::Lod0,Region::Lod1,Region::Lod2,Region::Lod3,
        Region::MobileProxy,Region::DesktopProxy};
    for (size_t i=0;i<std::size(prefixes);++i) if (path.starts_with(prefixes[i])) {
        const auto leaf=path.substr(prefixes[i].size());
        if (!leaf.empty() && leaf.find('/')==leaf.npos) return regions[i];
    }
    return Region::Unknown;
}
inline bool ReceiverLodAgrees(std::string_view path,uint32_t lod) {
    constexpr std::string_view prefix="Mesh_all/lod";
    if (!path.starts_with(prefix) || path.size()<=prefix.size()) return true;
    const char digit=path[prefix.size()];
    if (digit<'0' || digit>'3' || (path.size()>prefix.size()+1 && path[prefix.size()+1]!='/')) return true;
    return uint32_t(digit-'0')==lod;
}
inline bool SiblingLodPathMatches(std::string_view pathA, std::string_view pathB) {
    if (pathA == pathB) return true;
    constexpr std::string_view prefixes[]{"Mesh_all/lod0/", "Mesh_all/lod1/", "Mesh_all/lod2/", "Mesh_all/lod3/"};
    size_t idxA = 4, idxB = 4;
    for (size_t i = 0; i < 4; ++i) {
        if (pathA.starts_with(prefixes[i])) idxA = i;
        if (pathB.starts_with(prefixes[i])) idxB = i;
    }
    if (idxA == 4 || idxB == 4) return false;
    std::string_view leafA = pathA.substr(prefixes[idxA].size());
    std::string_view leafB = pathB.substr(prefixes[idxB].size());
    for (const auto* s : {"_lod0", "_lod1", "_lod2", "_lod3"}) {
        if (leafA.ends_with(s)) { leafA.remove_suffix(5); break; }
    }
    for (const auto* s : {"_lod0", "_lod1", "_lod2", "_lod3"}) {
        if (leafB.ends_with(s)) { leafB.remove_suffix(5); break; }
    }
    return leafA == leafB;
}
enum class PathStatus { Valid, OutsideRoot, Cycle, TooDeep, InvalidName };
struct RelativePath { PathStatus status=PathStatus::OutsideRoot; std::string path; };
// Walk actual parent objects. An outer scene parent/name never defines the root.
template<class Parent,class Name>
RelativePath CheckedRelativePath(void* root,void* transform,Parent&& parent,Name&& name,size_t limit=128) {
    if (!root || !transform) return {};
    std::vector<void*> visited;
    std::vector<std::string> names;
    while (transform!=root) {
        if (!transform) return {};
        if (std::find(visited.begin(),visited.end(),transform)!=visited.end()) return {PathStatus::Cycle,{}};
        if (visited.size()>=limit) return {PathStatus::TooDeep,{}};
        visited.push_back(transform);
        std::string part=name(transform);
        if (part.empty() || part.find('/')!=part.npos) return {PathStatus::InvalidName,{}};
        names.push_back(std::move(part)); transform=parent(transform);
    }
    RelativePath result{PathStatus::Valid,{}};
    for (auto it=names.rbegin();it!=names.rend();++it) {
        if (!result.path.empty()) result.path.push_back('/');
        result.path+=*it;
    }
    return result;
}
enum class DonorOrigin { Pristine, SavedOriginal, CompletedWithoutOriginal, Unavailable, Ambiguous };
struct MeshIdentity {
    DonorOrigin origin=DonorOrigin::Unavailable;
    void* mesh=nullptr;
    std::string name;
    uint64_t indices=0;
    bool indices_known=false;
    std::string detail; // Why lineage was refused; diagnostics only, never identity.
};
struct Candidate {
    ReceiverKey key;
    void* renderer=nullptr;
    MeshIdentity pristine;
    size_t source_index=SIZE_MAX; // Position in the live renderer index for this resource.
};
struct Request {
    std::string_view character,resource,mesh_name;
    Region region=Region::Lod0;
    uint64_t indices=0;
    bool check_indices=true;
    std::string_view verified_receiver_path;
};
enum class MatchStatus { Matched, Missing, Ambiguous, InvalidIndex };
struct Match { MatchStatus status=MatchStatus::Missing; size_t index=0; size_t valid_count=0; };
// Validation must be read-only. Upload/material construction starts after the
// complete component mapping is unique, including cross-component contracts.
template<class Validate>
Match SelectUnique(std::span<const Candidate> candidates,const Request& request,Validate&& validate) {
    if (request.region==Region::Unknown || request.character.empty() || request.resource.empty() || request.mesh_name.empty())
        return {MatchStatus::InvalidIndex,0,0};
    Match result;
    for (size_t i=0;i<candidates.size();++i) {
        const auto& c=candidates[i];
        if (!c.renderer || c.key.character!=request.character || c.key.resource!=request.resource ||
            c.key.region!=request.region || (request.region!=Region::Explicit && ClassifyReceiver(c.key.path)!=c.key.region)) continue;
        if ((request.region==Region::Explicit || !request.verified_receiver_path.empty()) && c.key.path!=request.verified_receiver_path) continue;
        const auto& identity=c.pristine;
        if ((identity.origin!=DonorOrigin::Pristine && identity.origin!=DonorOrigin::SavedOriginal) ||
            !identity.mesh || identity.name!=request.mesh_name ||
            (request.check_indices && (!identity.indices_known || identity.indices!=request.indices))) continue;
        // Most candidates belong to other components. Only a duplicate of a
        // potential receiver can invalidate this component's binding.
        for (size_t j=0;j<candidates.size();++j)
            if (j!=i && candidates[j].key==c.key) return {MatchStatus::InvalidIndex,0,0};
        if (!validate(c)) continue;
        result.index=i; ++result.valid_count;
    }
    result.status=result.valid_count==1?MatchStatus::Matched:
        result.valid_count?MatchStatus::Ambiguous:MatchStatus::Missing;
    return result;
}
inline bool DistinctReceivers(std::span<void* const> receivers) {
    for (size_t i=0;i<receivers.size();++i)
        if (!receivers[i] || std::find(receivers.begin(),receivers.begin()+i,receivers[i])!=receivers.begin()+i) return false;
    return true;
}
struct AssetScope { std::string platform, snapshot; };
struct ExactLodRelation {
    AssetScope scope;
    std::string character, source_resource, target_resource;
    std::string source_path, source_mesh, target_path, target_mesh;
    bool reference_confirmed=false, mesh_names_confirmed=false;
    uint64_t target_indices=0;
    bool target_indices_known=false;
};
struct LodCounterpart {
    std::string target_path, target_renderer, target_mesh;
    uint64_t target_indices=0;
    bool target_indices_known=false;
};
inline std::string_view StripKnownMeshSuffix(std::string_view name) {
    if (name.ends_with("_8")) return name.substr(0,name.size()-2);
    if (name.ends_with("_20")) return name.substr(0,name.size()-3);
    return name;
}
// An Android World prefab may only have the sibling LOD. Select by the
// declared slot and prefer the highest detail available, never child order.
// This is platform routing even for a package without a game baseline.
template<class Validate>
Match SelectAndroidSibling(std::span<const Candidate> candidates,const Request& request,Validate&& validate) {
    Match result;
    if (request.region!=Region::Explicit) return result;
    Region best=Region::Unknown;
    for (size_t i=0;i<candidates.size();++i) {
        const auto& c=candidates[i];
        if (!c.renderer || c.key.character!=request.character || c.key.resource!=request.resource ||
            c.key.region!=request.region || !c.pristine.mesh ||
            (request.check_indices && (!c.pristine.indices_known || !c.pristine.indices || c.pristine.indices%3)) ||
            (c.pristine.origin!=DonorOrigin::Pristine && c.pristine.origin!=DonorOrigin::SavedOriginal) ||
            !SiblingLodPathMatches(request.verified_receiver_path,c.key.path)) continue;
        const auto detail=ClassifyReceiver(c.key.path);
        if (detail<Region::Lod0 || detail>Region::Lod3) continue;
        // Don't reinterpret a failed rename as a cross-LOD match at the same path.
        if (request.verified_receiver_path==c.key.path &&
            StripKnownMeshSuffix(request.mesh_name)!=StripKnownMeshSuffix(c.pristine.name)) continue;
        if ((best!=Region::Unknown && detail>best) || !validate(c)) continue;
        if (detail!=best) { best=detail; result.valid_count=0; }
        result.index=i; ++result.valid_count;
    }
    result.status=result.valid_count==1?MatchStatus::Matched:
        result.valid_count?MatchStatus::Ambiguous:MatchStatus::Missing;
    return result;
}

// Resolve the live target without mutating the authored request. An exact
// resource + path + Mesh name identifies an explicit donor across topology
// edits. Counts still disambiguate path-less packages and all repair proofs.
template<class Validate>
Match SelectNativeFallback(std::span<const Candidate> candidates,const Request& request,
                           Match match,Validate&& validate) {
    if (match.status==MatchStatus::Missing && request.region==Region::Explicit) {
        if (request.check_indices) {
            auto by_path=request;
            by_path.check_indices=false;
            auto found=SelectUnique(candidates,by_path,[&](const Candidate& c) {
                return c.pristine.indices_known && c.pristine.indices && c.pristine.indices%3==0 &&
                       c.pristine.indices!=request.indices && validate(c);
            });
            if (found.status!=MatchStatus::Missing) return found;
        }
#if defined(__ANDROID__)
        return SelectAndroidSibling(candidates,request,validate);
#endif
    }
    if (match.status!=MatchStatus::Ambiguous || request.region==Region::Explicit ||
        !request.verified_receiver_path.empty() || match.index>=candidates.size()) return match;
    // A shared Mesh can be referenced by an effect and its original renderer.
    // The owner is provable only when all hits share the same native Mesh AND
    // exactly one renderer's full leaf equals the unmodified mesh name.
    const auto* shared=candidates[match.index].pristine.mesh;
    size_t owner=candidates.size();
    for (size_t i=0;i<candidates.size();++i) {
        const auto& c=candidates[i];
        if (!c.renderer || c.key.character!=request.character || c.key.resource!=request.resource ||
            c.key.region!=request.region || ClassifyReceiver(c.key.path)!=c.key.region ||
            c.pristine.name!=request.mesh_name ||
            (request.check_indices && (!c.pristine.indices_known || c.pristine.indices!=request.indices))) continue;
        if (c.pristine.mesh!=shared || (c.pristine.origin!=DonorOrigin::Pristine &&
            c.pristine.origin!=DonorOrigin::SavedOriginal)) return match;
        const auto path=std::string_view(c.key.path);
        if (path.substr(path.rfind('/')+1)!=request.mesh_name) continue;
        if (owner!=candidates.size() || !validate(c)) return match;
        owner=i;
    }
    return owner==candidates.size()?match:Match{MatchStatus::Matched,owner,1};
}
inline std::string CanonicalLodLeaf(std::string_view name,Region lod) {
    name=StripKnownMeshSuffix(name);
    const auto suffix=lod==Region::Lod0?std::string_view{"_lod0"}:std::string_view{"_lod1"};
    const auto other=lod==Region::Lod0?std::string_view{"_lod1"}:std::string_view{"_lod0"};
    if (!name.ends_with(suffix) && !name.ends_with(other)) return {};
    auto result=std::string(name);
    if (result.ends_with(other)) result.replace(result.size()-other.size(),other.size(),suffix);
    return result;
}
struct FuzzyLodRequest {
    std::string_view character, target_resource, source_path, source_mesh;
};
// Bounded fallback used only by the existing unchecked/developer route. It
// keeps the component parent path and LOD region fixed, and only removes the
// known Unity mesh suffixes _8/_20 before comparing the LOD leaf.
template<class Validate>
Match SelectBoundedAndroidLod1(std::span<const Candidate> candidates,
    const FuzzyLodRequest& request,Validate&& validate) {
    Match result;
    if (request.character.empty() || request.target_resource.empty() ||
        ClassifyReceiver(request.source_path)!=Region::Lod0 || request.source_mesh.empty()) {
        result.status=MatchStatus::InvalidIndex; return result;
    }
    const auto source_slash=request.source_path.rfind('/');
    if (source_slash==request.source_path.npos) { result.status=MatchStatus::InvalidIndex; return result; }
    const auto source_leaf=request.source_path.substr(source_slash+1);
    const auto expected_leaf=CanonicalLodLeaf(source_leaf,Region::Lod1);
    const auto expected_mesh=CanonicalLodLeaf(request.source_mesh,Region::Lod1);
    if (expected_leaf.empty() || expected_mesh.empty()) { result.status=MatchStatus::Missing; return result; }
    std::string expected_parent{request.source_path.substr(0,source_slash)};
    constexpr std::string_view from="Mesh_all/lod0",to="Mesh_all/lod1";
    if (!expected_parent.starts_with(from)) { result.status=MatchStatus::InvalidIndex; return result; }
    expected_parent.replace(0,from.size(),to);
    for (size_t i=0;i<candidates.size();++i) {
        const auto& c=candidates[i];
        if (!c.renderer || c.key.character!=request.character || c.key.resource!=request.target_resource ||
            c.key.region!=Region::Lod1 || ClassifyReceiver(c.key.path)!=Region::Lod1 ||
            !c.pristine.mesh || (c.pristine.origin!=DonorOrigin::Pristine &&
            c.pristine.origin!=DonorOrigin::SavedOriginal) || !c.pristine.indices_known || !validate(c)) continue;
        const auto slash=c.key.path.rfind('/');
        if (slash==c.key.path.npos || c.key.path.substr(0,slash)!=expected_parent ||
            CanonicalLodLeaf(c.key.path.substr(slash+1),Region::Lod1)!=expected_leaf ||
            CanonicalLodLeaf(c.pristine.name,Region::Lod1)!=expected_mesh) continue;
        for (size_t j=0;j<i;++j) if (candidates[j].key==c.key) {
            result.status=MatchStatus::InvalidIndex; return result;
        }
        result.index=i; ++result.valid_count;
    }
    result.status=result.valid_count==1?MatchStatus::Matched:
        result.valid_count?MatchStatus::Ambiguous:MatchStatus::Missing;
    return result;
}
enum class RelationStatus { Matched, Missing, Ambiguous };
inline RelationStatus FindExactAndroidLod1Relation(std::span<const ExactLodRelation> relations,
    const AssetScope& scope,std::string_view character,std::string_view source_resource,
    std::string_view target_resource,std::string_view source_path,std::string_view source_mesh,LodCounterpart& out) {
    out={}; size_t matches=0;
    if (scope.platform!="Android" || scope.snapshot.empty() || ClassifyReceiver(source_path)!=Region::Lod0)
        return RelationStatus::Missing;
    for (const auto& r:relations) {
        if (r.scope.platform!=scope.platform || r.scope.snapshot!=scope.snapshot || r.character!=character ||
            r.source_resource!=source_resource || r.target_resource!=target_resource || r.source_path!=source_path ||
            r.source_mesh!=source_mesh || !r.reference_confirmed || !r.mesh_names_confirmed || r.target_mesh.empty() ||
            ClassifyReceiver(r.target_path)!=Region::Lod1) continue;
        ++matches;
        out={r.target_path,r.target_path.substr(std::string_view("Mesh_all/lod1/").size()),r.target_mesh,
            r.target_indices,r.target_indices_known};
    }
    return matches==1?RelationStatus::Matched:matches?RelationStatus::Ambiguous:RelationStatus::Missing;
}
// The exact legacy prefab contract covers an unsuffixed _lodN Mesh only.
// Source _20 and target _8 remain independent full Mesh identities. This
// function generates a location, never guesses a suffixed target Mesh name.
inline bool AndroidLod1Counterpart(std::string_view source_path,LodCounterpart& out) {
    out={};
    if (ClassifyReceiver(source_path)!=Region::Lod0) return false;
    auto renderer=source_path.substr(std::string_view("Mesh_all/lod0/").size());
    if (!renderer.ends_with("_lod0")) return false;
    out.target_renderer=renderer; out.target_renderer.back()='1';
    out.target_path="Mesh_all/lod1/"+out.target_renderer;
    out.target_mesh=out.target_renderer;
    return true;
}
// Proxy ownership is by original live Mesh reference. A single component may
// have several proxies; a shared original Mesh with several visible receivers
// needs independent ownership evidence and cannot be resolved by order.
enum class ProxyOwnerStatus { Matched, Missing, Ambiguous };
struct ProxyOwner { ProxyOwnerStatus status=ProxyOwnerStatus::Missing; size_t index=0; };
inline ProxyOwner FindProxyOwner(void* pristine_proxy_mesh,std::span<void* const> visible_pristine_meshes) {
    ProxyOwner result; size_t count=0;
    if (!pristine_proxy_mesh) return result;
    for (size_t i=0;i<visible_pristine_meshes.size();++i) if (visible_pristine_meshes[i]==pristine_proxy_mesh) {
        result.index=i; ++count;
    }
    result.status=count==1?ProxyOwnerStatus::Matched:count?ProxyOwnerStatus::Ambiguous:ProxyOwnerStatus::Missing;
    return result;
}
}
