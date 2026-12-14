#include "gpu/shader/spirv_shader.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>

using namespace sinen;

namespace {
std::string readSpirv(const char *path) {
  std::ifstream input(std::filesystem::path(SINEN_TEST_SOURCE_DIR) / path,
                      std::ios::binary);
  return {std::istreambuf_iterator<char>(input),
          std::istreambuf_iterator<char>()};
}
} // namespace

TEST(SpirvShader, KeepsOnlyConsumedVertexAttributes) {
  const auto code = readSpirv("src/gpu/shader/default/shader.vert.spv");
  std::string error;
  const auto info = reflectSpirv(code, ShaderStage::Vertex, error);
  ASSERT_TRUE(info) << error;
  EXPECT_EQ(info->vertexInputMask, 0b1101u); // Position, UV and color.
}

TEST(SpirvShader, ReflectsBuiltinFragmentBindings) {
  const auto code = readSpirv("src/gpu/shader/default/renderer_pbr.frag.spv");
  std::string error;
  const auto info = reflectSpirv(code, ShaderStage::Fragment, error);
  ASSERT_TRUE(info) << error;
  EXPECT_EQ(info->numSamplers, 6u);
  EXPECT_EQ(info->numUniformBuffers, 1u);
  ASSERT_FALSE(info->textures.empty());
  EXPECT_EQ(info->textures.front().name, "albedoMap");
  EXPECT_EQ(info->textures.front().slot, 0u);
}

TEST(SpirvShader, ReflectsStorageBuffersInComputeShaders) {
  const auto code = readSpirv("examples/gpu/compute/compute_image.comp.spv");
  std::string error;
  const auto info = reflectSpirv(code, ShaderStage::Compute, error);
  ASSERT_TRUE(info) << error;
  EXPECT_EQ(info->numStorageBuffers, 1u);
  EXPECT_EQ(info->numUniformBuffers, 0u);
}

TEST(SpirvShader, RejectsMalformedCodeAndStageMismatches) {
  auto code = readSpirv("src/gpu/shader/default/shader.vert.spv");
  std::string error;
  ASSERT_TRUE(reflectSpirv(code, ShaderStage::Vertex, error)) << error;
  EXPECT_FALSE(reflectSpirv(code, ShaderStage::Fragment, error));
  code.pop_back();
  EXPECT_FALSE(reflectSpirv(code, ShaderStage::Vertex, error));
}
