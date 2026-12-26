#pragma once
#include "generic_model_matcher.h"
#include "android_lod_relations.generated.h"
#include "mod_registry.h"

namespace BetterEndfieldNext::CustomModel::AndroidBem2 {
inline bool IsWorld(const CharacterAdapter& adapter,std::string_view resource) {
    return adapter.bem2 && resource==adapter.world_resource &&
        (!adapter.explicit_resource || resource.ends_with("_postmodel"));
}
// Only Unity's trailing renderer suffix belongs to the LOD. For example the
// "02" in cloth_02_lod1_11 is significant and must not be stripped.
inline std::string_view MeshPart(std::string_view name) {
    const auto slash=name.rfind('/');
    if (slash!=name.npos) name.remove_prefix(slash+1);
    const auto lod=name.rfind("_lod");
    if (lod==name.npos || lod+4>=name.size() || name[lod+4]<'0' || name[lod+4]>'3') return name;
    auto rest=name.substr(lod+5);
    if (rest.empty() || (rest.size()>1 && rest.front()=='_' &&
        rest.find_first_not_of("0123456789",1)==rest.npos)) return name.substr(0,lod);
    return name;
}
inline std::string MobileName(std::string name) {
    if (name.starts_with("M_actor_lod_") || name.starts_with("T_actor_lod_")) name.erase(8,4);
    return name;
}

// The manifest is evidence of a known naming difference, not a requirement
// for a new character. Always resolve against this World's actual renderers.
template<class Validate>
GenericMatching::Match SelectWorld(std::span<const GenericMatching::Candidate> candidates,
    const GenericMatching::Request& request,std::string_view ui_resource,Validate&& validate) {
    using namespace GenericMatching;
    const auto source=request.verified_receiver_path.empty()?request.mesh_name:request.verified_receiver_path;
    const auto part=MeshPart(source);
    if (part.empty()) return {};
    const std::string source_path="Mesh_all/lod0/"+std::string(part)+"_lod0";
    LodCounterpart known;
    const bool mapped=FindExactAndroidLod1Relation(AndroidLodRelations(),AndroidLodAssetScope(),
        request.character,ui_resource,request.resource,source_path,request.mesh_name,known)==RelationStatus::Matched;
    Match result;
    unsigned best=0;
    for (size_t i=0;i<candidates.size();++i) {
        const auto& c=candidates[i];
        if (!c.renderer || c.key.character!=request.character || c.key.resource!=request.resource ||
            (c.pristine.origin!=DonorOrigin::Pristine && c.pristine.origin!=DonorOrigin::SavedOriginal)) continue;
        const auto region=ClassifyReceiver(c.key.path);
        if (region!=Region::Lod0 && region!=Region::Lod1) continue;
        const bool direct=!request.verified_receiver_path.empty() && c.key.path==request.verified_receiver_path;
        const bool exact=mapped && c.key.path==known.target_path && c.pristine.name==known.target_mesh;
        const bool path=MeshPart(c.key.path)==part;
        const bool mesh=MeshPart(c.pristine.name)==MeshPart(request.mesh_name);
        if (!direct && !exact && !path && !mesh) continue;
        const unsigned score=direct?12u:exact?10u:(path?4u:0u)+(mesh?3u:0u)+(region==Region::Lod1?1u:0u);
        if (score<best || !validate(c)) continue;
        if (score>best) {result={};best=score;}
        result.index=i;
        ++result.valid_count;
    }
    result.status=result.valid_count==1?MatchStatus::Matched:
        result.valid_count?MatchStatus::Ambiguous:MatchStatus::Missing;
    return result;
}
}
