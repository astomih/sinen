#ifndef SINEN_SHADER_HPP
#define SINEN_SHADER_HPP
#include <core/buffer/buffer.hpp>
#include <core/data/array.hpp>
#include <core/data/ptr.hpp>
#include <core/data/string.hpp>
#include <gpu/gpu.hpp>
#include <gpu/shader/shader_stage.hpp>

#include <cstdint>
#include <functional>

namespace sinen {
struct SpirvShaderInfo;
/**
 * @brief Shader
 *
 */
class Shader {
public:
  struct ResourceBinding;

  Shader();
  Shader(const Ptr<gpu::Shader> &raw);
  static Shader fromSpirv(StringView code, ShaderStage stage);

  static constexpr const char *metaTableName() { return "sn.Shader"; }

  void load(StringView name, ShaderStage stage);
  void compileAndLoad(StringView name, ShaderStage stage);
  void compileAndLoad(StringView name, ShaderStage stage, ShaderFormat format);

  bool isReady() const;
  Ptr<gpu::Shader> getRaw();
  ShaderFormat getFormat() const;
  ShaderStage getStage() const;
  Buffer getCode() const;
  uint32_t getNumSamplers() const;
  uint32_t getNumStorageBuffers() const;
  uint32_t getNumStorageTextures() const;
  uint32_t getNumUniformBuffers() const;
  const Array<ResourceBinding> &getUniformBufferBindings() const;
  const Array<ResourceBinding> &getTextureBindings() const;
  bool findUniformBufferSlot(StringView name, uint32_t &slot) const;
  bool findTextureSlot(StringView name, uint32_t &slot) const;

  struct ResourceBinding {
    String name;
    uint32_t slot = 0;
  };

private:
  struct Data;
  static void createModule(Data &data, Array<char> code, SpirvShaderInfo info);
  void loadAsync(String debugName, ShaderStage stage,
                 std::function<Array<char>()> readCode);

  Ptr<Data> data;
};
} // namespace sinen
#endif // !SINEN_SHADER_HPP
