#include <gpu/shader/builtin_shader.hpp>

#include "default/cubemap.frag.spv.hpp"
#include "default/cubemap.vert.spv.hpp"
#include "default/font.frag.spv.hpp"
#include "default/rect_color.frag.spv.hpp"
#include "default/shader.frag.spv.hpp"
#include "default/shader.vert.spv.hpp"
#include "default/shader_instance.vert.spv.hpp"

namespace sinen {
static Shader defaultVS;
static Shader defaultInstancedVS;
static Shader defaultFS;
static Shader fontFS;
static Shader rectFS;
static Shader cubemapVS;
static Shader cubemapFS;

Shader BuiltinShader::createFromSpirv(const unsigned char *code, size_t size,
                                      ShaderStage stage) {
  return Shader::fromSpirv(
      StringView(reinterpret_cast<const char *>(code), size), stage);
}

bool BuiltinShader::initialize() {
  defaultVS = createFromSpirv(shader_vert_spv, shader_vert_spv_len,
                              ShaderStage::Vertex);
  defaultInstancedVS =
      createFromSpirv(shader_instance_vert_spv, shader_instance_vert_spv_len,
                      ShaderStage::Vertex);
  defaultFS = createFromSpirv(shader_frag_spv, shader_frag_spv_len,
                              ShaderStage::Fragment);
  fontFS =
      createFromSpirv(font_frag_spv, font_frag_spv_len, ShaderStage::Fragment);
  rectFS = createFromSpirv(rect_color_frag_spv, rect_color_frag_spv_len,
                           ShaderStage::Fragment);
  cubemapVS = createFromSpirv(cubemap_vert_spv, cubemap_vert_spv_len,
                              ShaderStage::Vertex);
  cubemapFS = createFromSpirv(cubemap_frag_spv, cubemap_frag_spv_len,
                              ShaderStage::Fragment);

  return true;
}
void BuiltinShader::shutdown() {
  defaultVS = Shader();
  defaultInstancedVS = Shader();
  defaultFS = Shader();
  fontFS = Shader();
  rectFS = Shader();
  cubemapVS = Shader();
  cubemapFS = Shader();
}

Shader BuiltinShader::getDefaultVS() { return defaultVS; }
Shader BuiltinShader::getDefaultInstancedVS() { return defaultInstancedVS; }
Shader BuiltinShader::getDefaultFS() { return defaultFS; }
Shader BuiltinShader::getFontFS() { return fontFS; }
Shader BuiltinShader::getRectFS() { return rectFS; }
Shader BuiltinShader::getCubemapVS() { return cubemapVS; }
Shader BuiltinShader::getCubemapFS() { return cubemapFS; }

} // namespace sinen
