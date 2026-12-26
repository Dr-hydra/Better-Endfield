#pragma once
#include "bem_rewrite.h"
namespace betterendfieldnext {
class TextureWorkers;
void CancelTextureCompression();
void ConvertInstalledTexture(TextureWorkers& workers, const BetterEndfieldNext::CustomModel::BemJson& manifest,
    BetterEndfieldNext::CustomModel::BemJson& texture, std::vector<uint8_t>& bytes,
    const BetterEndfieldNext::CustomModel::BemJson& rules, bool astc,
    const std::function<void()>& checkpoint,
    const std::function<void(unsigned, unsigned, float)>& progress = {});
bool RepairNormalTexture(TextureWorkers& workers, const BetterEndfieldNext::CustomModel::BemJson& manifest,
    BetterEndfieldNext::CustomModel::BemJson& texture, std::vector<uint8_t>& bytes, bool astc,
    const std::function<void()>& checkpoint,
    const std::function<void(unsigned, unsigned, float)>& progress = {});
}
