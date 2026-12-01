#include <renderer/renderer.hpp>

#include <core/logger/log.hpp>
#include <core/profiler.hpp>
#include <gpu/shader/builtin_shader.hpp>
#include <graphics/graphics.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>

namespace sinen {
namespace {

#include <gpu/shader/default/renderer_npr.frag.snb.hpp>
#include <gpu/shader/default/renderer_pbr.frag.snb.hpp>
#include <gpu/shader/default/renderer_pbr_ibl.frag.snb.hpp>
#include <gpu/shader/default/renderer_skinned.vert.snb.hpp>
#include <gpu/shader/default/renderer_vertex.vert.snb.hpp>

bool preparePipeline(Ptr<GraphicsPipeline> &pipeline,
                     const unsigned char *fragmentBundle, size_t bundleSize,
                     bool skinned = false) {
  const auto sampleCount = Graphics::getMSAASampleCount();
  if (pipeline && pipeline->get() &&
      (1u << static_cast<UInt32>(
           pipeline->get()->getCreateInfo().multiSampleState.sampleCount)) ==
          sampleCount) {
    return true;
  }

  auto vertex = BuiltinShader::createFromBundle(
      skinned ? renderer_skinned_vert_snb : renderer_vertex_vert_snb,
      skinned ? renderer_skinned_vert_snb_len : renderer_vertex_vert_snb_len,
      ShaderStage::Vertex);
  auto fragment = BuiltinShader::createFromBundle(fragmentBundle, bundleSize,
                                                  ShaderStage::Fragment);
  if (!vertex.getRaw() || !fragment.getRaw()) {
    Log::error("Failed to create renderer shaders");
    return false;
  }

  pipeline = makePtr<GraphicsPipeline>(GlobalAllocator::get());
  pipeline->setVertexShader(vertex);
  pipeline->setFragmentShader(fragment);
  pipeline->setEnableDepthTest(true);
  pipeline->setEnableAnimation(skinned);
  pipeline->build();
  return pipeline->get() != nullptr;
}

template <class T> Buffer uniformBuffer(const T &value) {
  auto buffer = makeBuffer(sizeof(T), BufferType::Binary);
  std::memcpy(buffer.data(), &value, sizeof(T));
  return buffer;
}

struct LightUniform {
  float positionAndType[4];
  float directionAndIntensity[4];
  float colorAndInnerCos[4];
  float outerCos[4];
};
static_assert(sizeof(LightUniform) == 64);

LightUniform makeLightUniform(const Light &light) {
  return std::visit(
      [](const auto &value) {
        using T = std::decay_t<decltype(value)>;
        Vec3 position;
        Vec3 direction;
        float type = 0.0f;
        float innerCos = 1.0f;
        float outerCos = 1.0f;
        if constexpr (!std::is_same_v<T, DirectionalLight>) {
          position = value.getPosition();
          type = 1.0f;
        }
        if constexpr (!std::is_same_v<T, PointLight>) {
          direction = value.getDirection();
        }
        if constexpr (std::is_same_v<T, SpotLight>) {
          type = 2.0f;
          innerCos = std::cos(Math::toRadians(value.getInnerAngle()));
          outerCos = std::cos(Math::toRadians(value.getOuterAngle()));
        }
        const auto &color = value.getColor();
        return LightUniform{
            {position.x, position.y, position.z, type},
            {direction.x, direction.y, direction.z, value.getIntensity()},
            {color.r, color.g, color.b, innerCos},
            {outerCos, 0.0f, 0.0f, 0.0f},
        };
      },
      light);
}

bool hasTexture(const Ptr<Texture> &texture, gpu::TextureType type) {
  return texture && texture->getRaw() &&
         texture->getRaw()->getCreateInfo().type == type;
}

Ptr<Texture> solidTexture(const Color &color) {
  auto texture = Texture::create();
  texture->fill(color);
  return texture;
}

void bindTexture(Material &material, UInt32 slot, const Model &model,
                 TextureKey key, const Ptr<Texture> &fallback) {
  const auto texture = model.getTexture(key);
  material.setTexture(slot, hasTexture(texture, gpu::TextureType::Texture2D)
                                ? texture
                                : fallback);
}

} // namespace

void PBRRenderer::setLight(const Light &value) { light = value; }

void PBRRenderer::setPointLight(const Vec3 &position, float intensity,
                                const Color &color) {
  setLight(PointLight(position, intensity, color));
}
void PBRRenderer::setFillLight(const Light &value) { fillLight = value; }
void PBRRenderer::clearFillLight() { fillLight.reset(); }
void PBRRenderer::setExposure(float value) { exposure = std::max(0.0f, value); }
void PBRRenderer::setAlphaCutoff(float value) {
  alphaCutoff = std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;
}

void PBRRenderer::setEnvironment(const Environment &value) {
  environment = value;
}

void PBRRenderer::clearEnvironment() { environment = {}; }

void PBRRenderer::setGlobalIllumination(const GlobalIllumination &volume,
                                        float intensity) {
  giTexture = volume.getTexture();
  giMinimum = volume.getMinimum();
  giExtent = volume.getMaximum() - giMinimum;
  giCounts = volume.getProbeCounts();
  giIntensity = std::isfinite(intensity) ? std::max(intensity, 0.0f) : 0.0f;
}
void PBRRenderer::clearGlobalIllumination() { giTexture.reset(); }

void PBRRenderer::drawModel(Render3DPass &pass, const Model &model,
                            const Transform &transform) {
  ZoneScopedN("PBRRenderer::drawModel");
  std::optional<Buffer> skinnedWorld;
  if (model.hasSkeletalAnimation()) {
    const auto world = transform.getWorldMatrix();
    const auto bones = model.getBoneUniformBuffer();
    // Keep the world matrix and joint palette in one 16 KiB vertex uniform.
    skinnedWorld = makeBuffer(bones.size(), BufferType::Binary);
    auto *dst = static_cast<char *>(skinnedWorld->data());
    std::memcpy(dst, &world, sizeof(world));
    std::memcpy(dst + sizeof(world), bones.data(), bones.size() - sizeof(world));
  }
  drawModelPart(pass, model, transform, skinnedWorld ? &*skinnedWorld : nullptr);
}

void PBRRenderer::drawModelPart(Render3DPass &pass, const Model &model,
                               const Transform &transform,
                               const Buffer *skinnedWorld) {
  if (!model.getParts().empty()) {
    auto camera = pass.getCamera();
    const auto world = Mat4::transpose(transform.getWorldMatrix());
    for (const auto &part : model.getParts()) {
      if (skinnedWorld && part->animationVertexBuffer) {
        // The bind pose bounds do not cover all animated positions.
        drawModelPart(pass, *part, transform, skinnedWorld);
        continue;
      }
      const auto &b = part->getAABB();
      AABB bounds;
      for (int i = 0; i < 8; ++i) {
        const auto p = Vec3::transform(Vec3(i & 1 ? b.max.x : b.min.x,
                                            i & 2 ? b.max.y : b.min.y,
                                            i & 4 ? b.max.z : b.min.z),
                                       world);
        if (i == 0)
          bounds.min = bounds.max = p;
        else {
          bounds.min =
              Vec3(std::min(bounds.min.x, p.x), std::min(bounds.min.y, p.y),
                   std::min(bounds.min.z, p.z));
          bounds.max =
              Vec3(std::max(bounds.max.x, p.x), std::max(bounds.max.y, p.y),
                   std::max(bounds.max.z, p.z));
        }
      }
      if (camera.isAABBInFrustum(bounds)) {
        drawModelPart(pass, *part, transform, skinnedWorld);
      }
    }
    return;
  }
  if (!model.vertexBuffer || !model.indexBuffer) {
    return;
  }

  const bool useIBL =
      hasTexture(environment.brdfLut, gpu::TextureType::Texture2D) &&
      hasTexture(environment.irradiance, gpu::TextureType::Cube) &&
      hasTexture(environment.prefiltered, gpu::TextureType::Cube);
  const bool skinned = skinnedWorld && model.animationVertexBuffer;
  auto &pipeline = useIBL ? (skinned ? skinnedIblPipeline : iblPipeline)
                          : (skinned ? skinnedDirectPipeline : directPipeline);
  const bool ready = useIBL
                         ? preparePipeline(pipeline, renderer_pbr_ibl_frag_snb,
                                           renderer_pbr_ibl_frag_snb_len,
                                           skinned)
                         : preparePipeline(pipeline, renderer_pbr_frag_snb,
                                           renderer_pbr_frag_snb_len, skinned);
  if (!ready) {
    return;
  }

  if (!white) {
    white = solidTexture(Color(1.0f));
    black = solidTexture(Color(0.0f));
    defaultMetallicRoughness = solidTexture(Color(0.0f, 1.0f, 0.0f, 1.0f));
  }

  Material material(pipeline);
  bindTexture(material, 0, model, TextureKey::BaseColor, white);
  bindTexture(material, 1, model, TextureKey::Normal, white);
  bindTexture(material, 2, model, TextureKey::DiffuseRoughness,
              defaultMetallicRoughness);
  bindTexture(material, 3, model, TextureKey::Emissive, black);
  bindTexture(material, 4, model, TextureKey::LightMap, white);

  float maxMip = 0.0f;
  material.setTexture(useIBL ? 8 : 5, giTexture ? giTexture : white);
  if (useIBL) {
    material.setTexture(5, environment.brdfLut);
    material.setTexture(6, environment.irradiance);
    material.setTexture(7, environment.prefiltered);
    const auto levels =
        environment.prefiltered->getRaw()->getCreateInfo().numLevels;
    maxMip = static_cast<float>(std::max(levels, 1u) - 1);
  }

  const auto &cameraPosition = pass.getCamera().getPosition();
  const bool useNormalMap = hasTexture(model.getTexture(TextureKey::Normal),
                                       gpu::TextureType::Texture2D);
  const auto &surface = model.getSurfaceProperties();
  auto cutoff = std::max(alphaCutoff, surface.alphaCutoff);
  const auto base = model.getTexture(TextureKey::BaseColor);
  if (surface.autoAlphaMask && base && base->hasTransparency())
    cutoff = std::max(cutoff, 0.5f);
  const auto normal = model.getTexture(TextureKey::Normal);
  const bool normalRG =
      useNormalMap && normal->getRaw()->getCreateInfo().format ==
                          gpu::TextureFormat::R8G8_UNORM;
  const struct {
    float cameraPositionAndMaxMip[4];
    float settings[4];
    LightUniform light;
    LightUniform fillLight;
    float giMinimumAndIntensity[4];
    float giInverseExtent[4];
    float giProbeCounts[4];
    float materialSettings[4];
    float surfaceFactors[4];
    float emissiveFactor[4];
  } lighting = {
      {cameraPosition.x, cameraPosition.y, cameraPosition.z, maxMip},
      {useNormalMap ? 1.0f : 0.0f, exposure, fillLight ? 1.0f : 0.0f,
       giTexture ? 1.0f : 0.0f},
      makeLightUniform(light),
      fillLight ? makeLightUniform(*fillLight) : LightUniform{},
      {giMinimum.x, giMinimum.y, giMinimum.z, giIntensity},
      {giExtent.x > 0 ? 1.0f / giExtent.x : 0.0f,
       giExtent.y > 0 ? 1.0f / giExtent.y : 0.0f,
       giExtent.z > 0 ? 1.0f / giExtent.z : 0.0f, 0.0f},
      {giCounts.x, giCounts.y, giCounts.z, 0.0f},
      {cutoff, surface.normalY, normalRG ? 1.0f : 0.0f, 0.0f},
      {surface.constantMetallicRoughness ? 1.0f : surface.roughnessFactor,
       surface.constantMetallicRoughness ? 1.0f : surface.metallicFactor, 0, 0},
      {surface.emissiveFactor.r, surface.emissiveFactor.g,
       surface.emissiveFactor.b, 0},
  };
  material.setUniformBuffer(0, uniformBuffer(lighting));
  material.setUniformBuffer(
      1, skinned ? *skinnedWorld : uniformBuffer(transform.getWorldMatrix()));
  pass.drawModel(model, transform, material);
}

void NPRRenderer::setLight(const Light &value) { light = value; }

void NPRRenderer::setLightDirection(const Vec3 &direction) {
  if (const auto *current = std::get_if<DirectionalLight>(&light)) {
    auto updated = *current;
    updated.setDirection(-1.0f * direction);
    setLight(updated);
  } else {
    setLight(DirectionalLight(-1.0f * direction));
  }
}

void NPRRenderer::setShadowColor(const Color &color) { shadowColor = color; }

void NPRRenderer::setBands(UInt32 value) { bands = std::max(2u, value); }

void NPRRenderer::drawModel(Render3DPass &pass, const Model &model,
                            const Transform &transform) {
  if (!model.getParts().empty()) {
    for (const auto &part : model.getParts())
      drawModel(pass, *part, transform);
    return;
  }
  if (!model.vertexBuffer || !model.indexBuffer ||
      !preparePipeline(pipeline, renderer_npr_frag_snb,
                       renderer_npr_frag_snb_len)) {
    return;
  }

  const struct {
    float shadowColorAndBands[4];
    LightUniform light;
  } lighting = {
      {shadowColor.r, shadowColor.g, shadowColor.b, static_cast<float>(bands)},
      makeLightUniform(light),
  };
  Material material(pipeline);
  material.setUniformBuffer(0, uniformBuffer(lighting));
  material.setUniformBuffer(1, uniformBuffer(transform.getWorldMatrix()));
  pass.drawModel(model, transform, material);
}

} // namespace sinen
