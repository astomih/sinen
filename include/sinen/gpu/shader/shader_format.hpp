#ifndef SINEN_SHADER_FORMAT_HPP
#define SINEN_SHADER_FORMAT_HPP

namespace sinen {
enum class ShaderFormat {
  // Keep these values stable for the shader compiler plugin ABI.
  SPIRV = 0,
  SPIRV_1_3 = 4,
};
}

#endif // !SINEN_SHADER_FORMAT_HPP
