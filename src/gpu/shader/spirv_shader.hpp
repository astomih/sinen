#pragma once

#include <gpu/shader/shader.hpp>

#include <optional>
#include <string>

namespace sinen {

struct SpirvShaderInfo {
  ShaderFormat format = ShaderFormat::SPIRV;
  uint32_t vertexInputMask = 0;
  uint32_t numUniformBuffers = 0;
  uint32_t numSamplers = 0;
  uint32_t numStorageBuffers = 0;
  uint32_t numStorageTextures = 0;
  Array<Shader::ResourceBinding> uniformBuffers;
  Array<Shader::ResourceBinding> textures;
};

std::optional<SpirvShaderInfo> reflectSpirv(StringView code, ShaderStage stage,
                                            std::string &error);

} // namespace sinen
