#include "../modules/custom_model/bem.h"
#include "bem_fixture.h"
#include <iostream>
#include <stdexcept>

using namespace BetterEndfieldNext::CustomModel;
using J=nlohmann::json;

static void Check(bool condition,const std::string& message) {
    if(!condition) throw std::runtime_error(message);
}
static J Manifest(size_t groupCount) {
    J groups=J::array();
    for(size_t i=0;i<groupCount;++i)
        groups.push_back({{"id","g"+std::to_string(i)},{"name","Group"},{"default","off"},
            {"choices",J::array({{{"id","off"},{"name","Off"}},{{"id","on"},{"name","On"}}})}});
    const auto last="g"+std::to_string(groupCount-1);
    J manifest={{"schema",1},{"package_id","bem.capacity.test"},{"name","Capacity test"},
        {"author","Tests"},{"version","1"},{"required_capabilities",J::array({"composable-options"})},
        {"target",{{"platform","windows-x64"},{"character_id","chr_test"},{"profile_id","test"},
            {"revision","r1"},{"world_resource","chr_test_postmodel"},{"ui_resource","chr_test_uimodel"},
            {"components",J::array({{{"id",0},{"mesh_name","Body"},{"original_index_count",3},
                {"bone_names",J::array()},{"materials",J::array()}}})}}},
        {"option_groups",groups},
        {"component_rules",J::array({{{"target",0},{"candidates",J::array({
            {{"operation","keep"},{"when",{{"eq",J::array({last,"off"})}}}},
            {{"operation","hide"},{"when",{{"eq",J::array({last,"on"})}}}}
        })}}})},
        {"meshes",J::array()},{"textures",J::array()}};
    return manifest;
}

static void CheckKeepTextures() {
    auto manifest = Manifest(1);
    manifest["required_capabilities"].push_back("keep-material-textures");
    auto& components = manifest["target"]["components"];
    auto& rules = manifest["component_rules"];
    components[0]["materials"] = {"cloth"};
    components.push_back({{"id",1},{"mesh_name","Trim"},{"original_index_count",6},
        {"bone_names",J::array()},{"materials",{"base","trim"}}});
    auto second = rules[0];
    second["target"] = 1;
    rules.push_back(std::move(second));
    for (unsigned i=0; i<2; ++i) {
        rules[i]["candidates"][0]["material_overrides"] = J::array({
            {{"material_slot",i},{"material_name",i ? "trim" : "cloth"},{"textures",{0,1}}}});
        manifest["textures"].push_back({{"width",4},{"height",4},{"mips",1},{"format",10},
            {"srgb",false},{"original_name",i ? "cloth_N" : "cloth_D"},{"payload",i}});
    }
    BemFixture::File file;
    file.Write(BemFixture::Pack(manifest, 1, {std::vector<uint8_t>(8,1),std::vector<uint8_t>(8,2)}));
    BemPocData data;
    std::string error;
    Check(LoadBem(file.path,data,error,"g0:off"), error);
    Check(data.components.size()==2 && data.textures.size()==2, "Expected both keep receivers and textures");
    for (size_t i=0; i<data.components.size(); ++i) {
        const auto& c = data.components[i];
        Check((c.info.flags & kComponentFlagNoGeometry) && !(c.info.flags & kComponentFlagHidden) &&
              c.indices.empty() && c.draws.empty() && !c.info.vertex_count, "Keep replaced or hid native geometry");
        Check(c.keep_material_overrides.size()==1 && c.keep_material_names.size()==1 &&
              c.keep_material_names[0]==(i ? "trim" : "cloth") &&
              c.keep_material_overrides[0].material_slot==i &&
              c.keep_material_overrides[0].textures==3, "Keep material slot or texture mask changed");
    }
    Check(LoadBem(file.path,data,error,"g0:on"), error);
    Check(data.textures.empty(), "Hidden receivers retained inactive keep textures");
}

int main() {
    try {
        for(size_t count:{size_t{33},size_t{64}}) {
            const auto bytes=BemFixture::Pack(Manifest(count),1);
            BemPocData parsed;std::string error;
            Check(ParseBem(bytes,parsed,error),error);
            Check(parsed.components.size()==1 && !(parsed.components[0].info.flags&kComponentFlagHidden),
                "Default option did not select keep");
            BemFixture::File file;
            file.Write(bytes);
            const auto& path = file.path;
            BemPackageInfo info;
            Check(ReadBemPackageInfo(path,info,error),error);
            Check(info.minor==1 && J::parse(info.option_groups_json).size()==count,"Option group count changed");
            std::string selected;
            for(size_t i=0;i<count;++i) {if(i) selected+='&';selected+="g"+std::to_string(i)+":on";}
            Check(LoadBem(path,parsed,error,selected),error);
            Check(parsed.components.size()==1 && (parsed.components[0].info.flags&kComponentFlagHidden),
                "Last option group did not select hide");
            Check(!LoadBem(path,parsed,error,"g"+std::to_string(count-1)+":missing") &&
                error=="Unknown option choice","Invalid selected choice accepted");
        }
        BemPocData parsed;std::string error;
        Check(!ParseBem(BemFixture::Pack(Manifest(65),1),parsed,error) && error=="Invalid option groups",
            "More than 64 option groups accepted");
        CheckKeepTextures();
        std::cout<<"PASS: BEM 1.1 option capacity and native geometry with keep material masks\n";
        return 0;
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
