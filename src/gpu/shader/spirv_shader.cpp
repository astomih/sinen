#include "spirv_shader.hpp"

#include <spirv_reflect.h>

#include <algorithm>
#include <cstring>
#include <limits>

namespace sinen {
namespace {

SpvReflectShaderStageFlagBits reflectStage(ShaderStage stage) {
  switch (stage) {
  case ShaderStage::Vertex:
    return SPV_REFLECT_SHADER_STAGE_VERTEX_BIT;
  case ShaderStage::Fragment:
    return SPV_REFLECT_SHADER_STAGE_FRAGMENT_BIT;
  case ShaderStage::Compute:
    return SPV_REFLECT_SHADER_STAGE_COMPUTE_BIT;
  case ShaderStage::RayGeneration:
    return SPV_REFLECT_SHADER_STAGE_RAYGEN_BIT_KHR;
  case ShaderStage::AnyHit:
    return SPV_REFLECT_SHADER_STAGE_ANY_HIT_BIT_KHR;
  case ShaderStage::ClosestHit:
    return SPV_REFLECT_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;
  case ShaderStage::Miss:
    return SPV_REFLECT_SHADER_STAGE_MISS_BIT_KHR;
  case ShaderStage::Intersection:
    return SPV_REFLECT_SHADER_STAGE_INTERSECTION_BIT_KHR;
  case ShaderStage::Callable:
    return SPV_REFLECT_SHADER_STAGE_CALLABLE_BIT_KHR;
  }
  return {};
}

void addBinding(Array<Shader::ResourceBinding> &bindings,
                const SpvReflectDescriptorBinding &binding) {
  const char *name =
      binding.name && *binding.name ? binding.name : binding.block.name;
  if (name && *name)
    bindings.push_back({String(name), binding.binding});
}

} // namespace

std::optional<SpirvShaderInfo> reflectSpirv(StringView code, ShaderStage stage,
                                            std::string &error) {
  constexpr size_t headerSize = 5 * sizeof(uint32_t);
  if (code.size() < headerSize || code.size() % sizeof(uint32_t) != 0) {
    error = "expected a SPIR-V module";
    return std::nullopt;
  }
  spv_reflect::ShaderModule module(code.size(), code.data());
  if (module.GetResult() != SPV_REFLECT_RESULT_SUCCESS) {
    error = "invalid SPIR-V module";
    return std::nullopt;
  }
  const auto *entry =
      spvReflectGetEntryPoint(&module.GetShaderModule(), "main");
  if (!entry || entry->shader_stage != reflectStage(stage)) {
    error = "SPIR-V has no main entry point for the requested shader stage";
    return std::nullopt;
  }
  uint32_t count = 0;
  const auto enumerate = [&](SpvReflectDescriptorBinding **bindings) {
    return module.EnumerateEntryPointDescriptorBindings(
               "main", &count, bindings) == SPV_REFLECT_RESULT_SUCCESS;
  };
  if (!enumerate(nullptr)) {
    error = "cannot enumerate SPIR-V descriptor bindings";
    return std::nullopt;
  }
  Array<SpvReflectDescriptorBinding *> bindings(count);
  if (!bindings.empty() && !enumerate(bindings.data())) {
    error = "cannot read SPIR-V descriptor bindings";
    return std::nullopt;
  }

  SpirvShaderInfo info;
  if (stage == ShaderStage::Vertex) {
    for (uint32_t i = 0; i < entry->input_variable_count; ++i) {
      const auto &input = *entry->input_variables[i];
      if (input.built_in >= 0)
        continue;
      // Preserve the full declaration for compound inputs that can occupy
      // multiple locations. Sinen's standard vertex streams use 32-bit vectors.
      if (input.member_count || input.array.dims_count ||
          input.numeric.matrix.column_count ||
          input.numeric.scalar.width > 32 || input.location >= 32) {
        info.vertexInputMask = ~0u;
        break;
      }
      info.vertexInputMask |= 1u << input.location;
    }
  }
  uint32_t version = 0;
  std::memcpy(&version, code.data() + sizeof(uint32_t), sizeof(version));
  if (version == 0x00010300)
    info.format = ShaderFormat::SPIRV_1_3;
  for (const auto *binding : bindings) {
    if (binding->count != 1 ||
        binding->binding == std::numeric_limits<uint32_t>::max()) {
      error = "SPIR-V descriptor arrays and invalid binding indices are "
              "unsupported";
      return std::nullopt;
    }
    const uint32_t slots = binding->binding + 1;
    switch (binding->descriptor_type) {
    case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
      info.numUniformBuffers = std::max(info.numUniformBuffers, slots);
      addBinding(info.uniformBuffers, *binding);
      break;
    case SPV_REFLECT_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
      info.numSamplers = std::max(info.numSamplers, slots);
      addBinding(info.textures, *binding);
      break;
    case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER:
      info.numStorageBuffers = std::max(info.numStorageBuffers, slots);
      break;
    case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_IMAGE:
      info.numStorageTextures = std::max(info.numStorageTextures, slots);
      break;
    default:
      break;
    }
  }
  return info;
}

} // namespace sinen
