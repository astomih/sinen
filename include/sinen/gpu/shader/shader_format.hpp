#ifndef SINEN_SHADER_FORMAT_HPP
#define SINEN_SHADER_FORMAT_HPP

namespace sinen {
enum class ShaderFormat {
  // Keep the format IDs used in existing shader bundles.
  SPIRV = 0,
  SPIRV_1_3 = 4,
};
}

#endif // !SINEN_SHADER_FORMAT_HPP
