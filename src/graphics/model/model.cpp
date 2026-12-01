#include "model_import.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <future>

// internal
#include <core/allocator/global_allocator.hpp>
#include <core/buffer/buffer.hpp>
#include <core/core.hpp>
#include <core/data/ptr.hpp>
#include <core/profiler.hpp>
#include <core/thread/future_poll.hpp>
#include <core/thread/global_thread_pool.hpp>
#include <core/thread/load_context.hpp>
#include <graphics/graphics.hpp>
#include <graphics/model/model.hpp>
#include <math/geometry/skinned_vertex.hpp>
#include <math/geometry/vertex.hpp>
#include <math/mat4.hpp>
#include <math/math.hpp>
#include <platform/io/asset_reader.hpp>

#include <meshoptimizer.h>

#include <math/matrix.hpp>
#include <math/quaternion.hpp>
#include <math/vector.hpp>

namespace sinen {
std::pair<Ptr<gpu::Buffer>, Ptr<gpu::Buffer>>
createVertexIndexBuffer(const Array<Vertex> &vertices,
                        const Array<uint32_t> &indices);
Ptr<gpu::Buffer>
createSkinnedVertexBuffer(const Array<SkinnedVertex> &vertices);
Ptr<gpu::Buffer> createBuffer(size_t size, const void *data,
                             gpu::BufferUsage usage);
Array<Ptr<gpu::Buffer>> createLodIndexBuffers(const Mesh &mesh,
                                              const Ptr<gpu::Buffer> &base);

namespace {
struct AsyncModelState {
  std::future<void> future;
  String debugName;
  model_import::Scene scene;
  Model::LoadOptions options;
  TaskGroup group;
  bool ok = false;
  std::atomic<bool> finalized = false;
};

static void optimizeIndexOrder(Mesh &mesh, Array<UInt32> &indices) {
  auto data = mesh.data();
  if (indices.empty() || data->vertices.empty()) {
    return;
  }

  Array<UInt32> cacheOptimized(indices.size());
  meshopt_optimizeVertexCache(cacheOptimized.data(), indices.data(),
                              indices.size(), data->vertices.size());
  meshopt_optimizeOverdraw(indices.data(), cacheOptimized.data(),
                           cacheOptimized.size(), &data->vertices[0].position.x,
                           data->vertices.size(), sizeof(Vertex), 1.05f);
}

static size_t triangleIndexCount(size_t count) { return (count / 3) * 3; }

static String normalizeFormatHint(StringView hint) {
  if (hint.starts_with('.'))
    hint.remove_prefix(1);
  String normalized(hint);
  std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                 [](unsigned char c) {
                   return static_cast<char>(std::tolower(c));
                 });
  return normalized;
}

static String formatHintFromPath(StringView path) {
  const auto dot = path.find_last_of('.');
  const auto slash = path.find_last_of("/\\");
  return dot == StringView::npos || (slash != StringView::npos && dot < slash)
             ? String()
             : normalizeFormatHint(path.substr(dot));
}

static void optimizeMesh(Mesh &mesh) {
  ZoneScopedN("Model mesh optimize");
  auto data = mesh.data();
  if (data->indices.size() < 3 || data->vertices.empty()) {
    return;
  }

  optimizeIndexOrder(mesh, data->indices);

  data->lods.clear();
  data->lods.push_back(
      Mesh::Data::Lod{.indices = data->indices, .threshold = 0.0f});

  constexpr float ratios[] = {0.60f, 0.35f, 0.18f};
  constexpr float thresholds[] = {14.0f, 28.0f, 56.0f};
  constexpr float maxError = 1e-2f;

  size_t previousCount = data->indices.size();
  for (size_t i = 0; i < std::size(ratios); ++i) {
    const size_t targetCount = triangleIndexCount(
        static_cast<size_t>(data->indices.size() * ratios[i]));
    if (targetCount < 12 || targetCount >= previousCount) {
      continue;
    }

    Array<UInt32> simplified(data->indices.size());
    float error = 0.0f;
    size_t simplifiedCount = meshopt_simplify(
        simplified.data(), data->indices.data(), data->indices.size(),
        &data->vertices[0].position.x, data->vertices.size(), sizeof(Vertex),
        targetCount, maxError, 0, &error);
    simplifiedCount = triangleIndexCount(simplifiedCount);
    if (simplifiedCount < 12 || simplifiedCount >= previousCount) {
      continue;
    }

    simplified.resize(simplifiedCount);
    optimizeIndexOrder(mesh, simplified);
    data->lods.push_back(Mesh::Data::Lod{.indices = std::move(simplified),
                                         .threshold = thresholds[i],
                                         .error = error});
    previousCount = simplifiedCount;
  }
}

static bool importScene(std::span<const char> bytes, StringView path,
                        StringView format, AsyncModelState &state) {
  if (bytes.empty())
    return false;
  const StringView view(bytes.data(), bytes.size());
  const auto first = view.find_first_not_of(" \t\r\n\xef\xbb\xbf");
  const bool fbx = format == "fbx" ||
                   (format.empty() && !view.starts_with("glTF") &&
                    (first == StringView::npos || view[first] != '{'));
  const bool gltf = format.empty() || format == "gltf" || format == "glb" ||
                    format == "vrm";
  if (!(fbx ? model_import::loadFbx(bytes, path, state.options, state.scene)
            : gltf && model_import::loadGltf(bytes, path, state.options,
                                             state.scene)))
    return false;

  for (auto &part : state.scene.parts) {
    model_import::generateTangents(part.mesh);
    optimizeMesh(part.mesh);
  }
  return !state.scene.parts.empty();
}

} // namespace

void Model::finalizeImport(const Ptr<void> &opaque) {
  auto state = std::static_pointer_cast<AsyncModelState>(opaque);
  ScopedLoadContext context(state->group);
  auto &scene = state->scene;
  Hashmap<String, Ptr<Texture>> cache;
  Array<Array<Ptr<Texture>>> images;
  images.resize(scene.materials.size());
  for (size_t i = 0; i < scene.materials.size(); ++i) {
    auto &material = scene.materials[i];
    auto &textures = images[i];
    textures.resize(6);
    for (size_t t = 0; t < 6; ++t) {
      const auto &source = material.textures[t];
      if (!source)
        continue;
      if (const auto found = cache.find(source.key); found != cache.end()) {
        textures[t] = found->second;
        continue;
      }
      auto image = Texture::create();
      if (!source.path.empty())
        image->load(source.path, state->options.maxTextureSize);
      else {
        auto buffer = makeBuffer(source.bytes.size(), BufferType::Binary);
        std::memcpy(buffer.data(), source.bytes.data(), source.bytes.size());
        image->load(buffer, state->options.maxTextureSize);
      }
      textures[t] = image;
      cache.insert_or_assign(source.key, image);
    }
    if (!textures[2]) {
      auto image = Texture::create();
      image->fill(
          Color(0, std::clamp(material.surface.roughnessFactor, 0.0f, 1.0f),
                std::clamp(material.surface.metallicFactor, 0.0f, 1.0f), 1));
      textures[2] = image;
      material.surface.constantMetallicRoughness = true;
    }
    const auto &emission = material.surface.emissiveFactor;
    if (!textures[4] && (emission.r > 0 || emission.g > 0 || emission.b > 0)) {
      textures[4] = Texture::create();
      textures[4]->fill(Color(1.0f));
    }
  }
  for (auto &part : scene.parts) {
    auto child = makePtr<Model>(GlobalAllocator::get());
    child->mesh = std::move(part.mesh);
    child->surface = scene.materials[part.material].surface;
    child->textures = images[part.material];
    child->materialCount = 1;
    if (part.skin.empty()) {
      child->updateBounds();
    } else {
      child->localAABB = part.poseBounds;
      child->animationVertexBuffer = createSkinnedVertexBuffer(part.skin);
    }
    const auto data = child->mesh.data();
    auto buffers = createVertexIndexBuffer(data->vertices, data->indices);
    child->vertexBuffer = std::move(buffers.first);
    child->indexBuffer = std::move(buffers.second);
    const auto &tangents = data->tangents;
    child->tangentBuffer = createBuffer(tangents.size() * sizeof(Vec4),
                                         tangents.data(), gpu::BufferUsage::Vertex);
    child->lodIndexBuffers =
        createLodIndexBuffers(child->mesh, child->indexBuffer);
    parts.push_back(std::move(child));
  }
  Array<bool> used(scene.materials.size(), false);
  for (const auto &part : scene.parts)
    used[part.material] = true;
  materialCount =
      static_cast<UInt32>(std::count(used.begin(), used.end(), true));
  if (parts.empty())
    return;
  localAABB = parts[0]->localAABB;
  for (const auto &part : parts) {
    const auto &b = part->localAABB;
    localAABB.min = Vec3(std::min(localAABB.min.x, b.min.x),
                         std::min(localAABB.min.y, b.min.y),
                         std::min(localAABB.min.z, b.min.z));
    localAABB.max = Vec3(std::max(localAABB.max.x, b.max.x),
                         std::max(localAABB.max.y, b.max.y),
                         std::max(localAABB.max.z, b.max.z));
  }
  if (parts.size() == 1) {
    const auto child = parts.front();
    mesh = std::move(child->mesh);
    surface = std::move(child->surface);
    textures = std::move(child->textures);
    vertexBuffer = std::move(child->vertexBuffer);
    indexBuffer = std::move(child->indexBuffer);
    tangentBuffer = std::move(child->tangentBuffer);
    animationVertexBuffer = std::move(child->animationVertexBuffer);
    lodIndexBuffers = std::move(child->lodIndexBuffers);
    parts.clear();
  }
  if (!scene.clips.empty() && !scene.bones.empty()) {
    boneMap = std::move(scene.bones);
    if (scene.vrm) {
      vrmAnimations = std::move(scene.clips);
      for (auto &clip : vrmAnimations)
        clip.second.owner = this;
    } else {
      skeletalAnimation = std::move(scene.clips.front().second);
      skeletalAnimation.owner = this;
    }
    play(0.0f);
  }
}

Model::Model() : textures(6) {}

void Model::load(StringView path) { load(path, LoadOptions{}); }

void Model::load(StringView path, const LoadOptions &options) {
  loadSource(String(path), {}, formatHintFromPath(path), options);
}

void Model::load(const Buffer &buffer) { load(buffer, ""); }

void Model::load(const Buffer &buffer, StringView formatHint) {
  load(buffer, formatHint, LoadOptions{});
}

void Model::load(const Buffer &buffer, StringView formatHint,
                 const LoadOptions &options) {
  loadSource({}, buffer, normalizeFormatHint(formatHint), options);
}

void Model::loadSource(String path, std::optional<Buffer> buffer, String formatHint,
                       const LoadOptions &options) {
  const TaskGroup group = LoadContext::current();
  group.add();

  vertexBuffer.reset();
  tangentBuffer.reset();
  clearAnimation();
  indexBuffer.reset();
  lodIndexBuffers.clear();
  textures.assign(6, nullptr);
  parts.clear();
  mesh = Mesh();
  localAABB = {};
  surface = {};
  materialCount = 0;

  auto state = makePtr<AsyncModelState>();
  state->options = options;
  state->group = group;
  state->debugName = path.empty() ? "Model::load(buffer)" : "Model::load(" + path + ")";
  const Ptr<void> stateVoid = std::static_pointer_cast<void>(state);
  data = stateVoid;

  state->future = globalThreadPool().submit(
      [state, path = std::move(path), buffer = std::move(buffer),
       formatHint = std::move(formatHint)] {
        try {
          String file;
          std::span<const char> bytes;
          if (buffer && buffer->size() > 0) {
            bytes = {static_cast<const char *>(buffer->data()),
                     static_cast<size_t>(buffer->size())};
          } else if (!path.empty()) {
            file = AssetReader::readAsString(path);
            bytes = std::span<const char>(file.data(), file.size());
          }
          state->ok = importScene(bytes, path, formatHint, *state);
          if (!state->ok)
            Log::error("{}: no supported model geometry", state->debugName);
        } catch (const std::exception &e) {
          Log::error("{} failed: {}", state->debugName, e.what());
        } catch (...) {
          Log::error("{} failed with an unknown exception", state->debugName);
        }
      });

  scheduleFuturePoll(
      state, group,
      [](std::function<void()> f) { Graphics::addPreDrawFunc(std::move(f)); },
      [this, state, stateVoid] {
        if (state->finalized.exchange(true) || data != stateVoid)
          return;
        if (state->ok)
          finalizeImport(stateVoid);
        data.reset();
      },
      [this, stateVoid] {
        if (data == stateVoid)
          data.reset();
      });
}

void Model::loadFromVertexArray(const Mesh &m, bool optimize) {
  data.reset();
  clearAnimation();
  parts.clear();
  surface = {};
  materialCount = 0;
  this->mesh = Mesh(*m.data());
  if (optimize) {
    optimizeMesh(this->mesh);
  }
  updateBounds();
  auto mesh = this->mesh.data();
  auto viBuffer = createVertexIndexBuffer(mesh->vertices, mesh->indices);
  this->vertexBuffer = viBuffer.first;
  this->indexBuffer = viBuffer.second;
  this->lodIndexBuffers = createLodIndexBuffers(this->mesh, this->indexBuffer);
}

bool Model::loadTransientFromVertexArray(
    const Mesh &source, const Ptr<gpu::CommandBuffer> &commands) {
  const auto data = source.data();
  if (!commands || !data || data->vertices.empty() || data->indices.empty()) {
    return false;
  }
  if (data->vertices.size() > UINT32_MAX / sizeof(Vertex) ||
      data->indices.size() > UINT32_MAX / sizeof(UInt32)) {
    return false;
  }
  gpu::Buffer::CreateInfo vertexInfo{};
  vertexInfo.allocator = commands->getCreateInfo().allocator;
  vertexInfo.size = data->vertices.size() * sizeof(Vertex);
  vertexInfo.usage = gpu::BufferUsage::Vertex;
  auto vertices =
      commands->createTransientBuffer(vertexInfo, data->vertices.data());
  if (!vertices) {
    return false;
  }
  gpu::Buffer::CreateInfo indexInfo{};
  indexInfo.allocator = vertexInfo.allocator;
  indexInfo.size = data->indices.size() * sizeof(UInt32);
  indexInfo.usage = gpu::BufferUsage::Index;
  auto indices =
      commands->createTransientBuffer(indexInfo, data->indices.data());
  if (!indices) {
    return false;
  }
  mesh = source;
  this->data.reset();
  clearAnimation();
  parts.clear();
  surface = {};
  materialCount = 0;
  vertexBuffer = std::move(vertices);
  indexBuffer = std::move(indices);
  lodIndexBuffers.clear();
  updateBounds();
  return true;
}

void Model::updateBounds() {
  auto mesh = this->mesh.data();
  AABB aabb;
  if (!mesh->vertices.empty())
    aabb.min = aabb.max = mesh->vertices.front().position;
  for (auto &v : mesh->vertices) {
    aabb.min.x = Math::min(aabb.min.x, v.position.x);
    aabb.min.y = Math::min(aabb.min.y, v.position.y);
    aabb.min.z = Math::min(aabb.min.z, v.position.z);
    aabb.max.x = Math::max(aabb.max.x, v.position.x);
    aabb.max.y = Math::max(aabb.max.y, v.position.y);
    aabb.max.z = Math::max(aabb.max.z, v.position.z);
  }
  this->localAABB = aabb;
}

void Model::loadSprite() {
  Rect rect;
  loadFromVertexArray(rect.createMesh());
}
void Model::loadBox() {
  AABB aabb;
  loadFromVertexArray(aabb.createMesh());
}

const AABB &Model::getAABB() const { return this->localAABB; }

UInt32 Model::getLodCount() const {
  auto data = mesh.data();
  return data->lods.empty() ? 1u : static_cast<UInt32>(data->lods.size());
}

UInt32 Model::selectLod(float distance) const {
  auto data = mesh.data();
  if (data->lods.empty()) {
    return 0;
  }

  const Vec3 extent = localAABB.max - localAABB.min;
  const float radius = Math::max(extent.length() * 0.5f, 0.001f);
  const float normalizedDistance = distance / radius;

  UInt32 selected = 0;
  for (UInt32 i = 1; i < data->lods.size(); ++i) {
    if (normalizedDistance >= data->lods[i].threshold) {
      selected = i;
    }
  }
  return selected;
}

const Array<UInt32> &Model::getIndicesForLod(UInt32 lod) const {
  auto data = mesh.data();
  if (lod < data->lods.size() && !data->lods[lod].indices.empty()) {
    return data->lods[lod].indices;
  }
  return data->indices;
}

std::pair<Ptr<gpu::Buffer>, Ptr<gpu::Buffer>>
createVertexIndexBuffer(const Array<Vertex> &vertices,
                        const Array<uint32_t> &indices) {
  auto device = Graphics::getDevice();
  size_t vertexBufferSize = vertices.size() * sizeof(Vertex);
  Ptr<gpu::Buffer> vertexBuffer, indexBuffer;
  gpu::Buffer::CreateInfo vertexBufferInfo{};
  vertexBufferInfo.allocator = GlobalAllocator::get();
  vertexBufferInfo.size = vertexBufferSize;
  vertexBufferInfo.usage = gpu::BufferUsage::Vertex;
  vertexBuffer = device->createBuffer(vertexBufferInfo);

  gpu::Buffer::CreateInfo indexBufferInfo{};
  indexBufferInfo.allocator = GlobalAllocator::get();
  indexBufferInfo.size = indices.size() * sizeof(uint32_t);
  indexBufferInfo.usage = gpu::BufferUsage::Index;
  indexBuffer = device->createBuffer(indexBufferInfo);

  Ptr<gpu::TransferBuffer> transferBuffer;
  {
    {
      gpu::TransferBuffer::CreateInfo info{};
      info.allocator = GlobalAllocator::get();
      info.size = vertexBufferSize;
      info.usage = gpu::TransferBufferUsage::Upload;
      transferBuffer = device->createTransferBuffer(info);
      auto *pMapped = transferBuffer->map(false);
      memcpy(pMapped, vertices.data(), vertices.size() * sizeof(Vertex));
      transferBuffer->unmap();
    }
    {
      gpu::CommandBuffer::CreateInfo info{};
      info.allocator = GlobalAllocator::get();
      auto commandBuffer = device->acquireCommandBuffer(info);
      {

        auto copyPass = commandBuffer->beginCopyPass();
        {

          gpu::BufferTransferInfo src{};
          src.offset = 0;
          src.transferBuffer = transferBuffer;
          gpu::BufferRegion dst{};
          dst.offset = 0;
          dst.size = vertexBufferSize;
          dst.buffer = vertexBuffer;
          copyPass->uploadBuffer(src, dst, false);
        }
        commandBuffer->endCopyPass(copyPass);
      }
      device->submitCommandBuffer(commandBuffer);
    }
  }
  {
    gpu::TransferBuffer::CreateInfo info{};
    info.allocator = GlobalAllocator::get();
    info.size = indexBufferInfo.size;
    info.usage = gpu::TransferBufferUsage::Upload;
    transferBuffer = device->createTransferBuffer(info);
    auto *pMapped = transferBuffer->map(false);
    memcpy(pMapped, indices.data(), indexBufferInfo.size);
    transferBuffer->unmap();
  }
  {
    {
      gpu::CommandBuffer::CreateInfo info{};
      info.allocator = GlobalAllocator::get();
      auto commandBuffer = device->acquireCommandBuffer(info);
      {

        auto copyPass = commandBuffer->beginCopyPass();
        {

          gpu::BufferTransferInfo src{};
          src.offset = 0;
          src.transferBuffer = transferBuffer;
          gpu::BufferRegion dst{};
          dst.offset = 0;
          dst.size = indexBufferInfo.size;
          dst.buffer = indexBuffer;
          copyPass->uploadBuffer(src, dst, false);
        }
        commandBuffer->endCopyPass(copyPass);
      }
      device->submitCommandBuffer(commandBuffer);
    }
  }
  return std::make_pair(vertexBuffer, indexBuffer);
}

Array<Ptr<gpu::Buffer>> createLodIndexBuffers(const Mesh &mesh,
                                              const Ptr<gpu::Buffer> &base) {
  Array<Ptr<gpu::Buffer>> buffers;
  auto data = mesh.data();
  buffers.reserve(data->lods.size());
  for (size_t i = 0; i < data->lods.size(); ++i) {
    auto &lod = data->lods[i];
    if (i == 0) {
      buffers.push_back(base);
      continue;
    }
    if (lod.indices.empty()) {
      buffers.push_back(nullptr);
      continue;
    }
    buffers.push_back(createBuffer(lod.indices.size() * sizeof(UInt32),
                                   lod.indices.data(),
                                   gpu::BufferUsage::Index));
  }
  return buffers;
}

Ptr<gpu::Buffer>
createSkinnedVertexBuffer(const Array<SkinnedVertex> &vertices) {
  if (vertices.empty())
    return nullptr;
  auto device = Graphics::getDevice();
  size_t vertexBufferSize = vertices.size() * sizeof(SkinnedVertex);
  Ptr<gpu::Buffer> vertexBuffer;
  gpu::Buffer::CreateInfo vertexBufferInfo{};
  vertexBufferInfo.allocator = GlobalAllocator::get();
  vertexBufferInfo.size = vertexBufferSize;
  vertexBufferInfo.usage = gpu::BufferUsage::Vertex;
  vertexBuffer = device->createBuffer(vertexBufferInfo);

  Ptr<gpu::TransferBuffer> transferBuffer;
  {
    {
      gpu::TransferBuffer::CreateInfo info{};
      info.allocator = GlobalAllocator::get();
      info.size = vertexBufferSize;
      info.usage = gpu::TransferBufferUsage::Upload;
      transferBuffer = device->createTransferBuffer(info);
      auto *pMapped = transferBuffer->map(false);
      memcpy(pMapped, vertices.data(), vertices.size() * sizeof(SkinnedVertex));
      transferBuffer->unmap();
    }
    {
      gpu::CommandBuffer::CreateInfo info{};
      info.allocator = GlobalAllocator::get();
      auto commandBuffer = device->acquireCommandBuffer(info);
      {

        auto copyPass = commandBuffer->beginCopyPass();
        {

          gpu::BufferTransferInfo src{};
          src.offset = 0;
          src.transferBuffer = transferBuffer;
          gpu::BufferRegion dst{};
          dst.offset = 0;
          dst.size = vertexBufferSize;
          dst.buffer = vertexBuffer;
          copyPass->uploadBuffer(src, dst, false);
        }
        commandBuffer->endCopyPass(copyPass);
      }
      device->submitCommandBuffer(commandBuffer);
    }
  }
  return vertexBuffer;
}
Ptr<gpu::Buffer> createBuffer(size_t size, const void *data,
                             gpu::BufferUsage usage) {

  if (!data || size == 0)
    return nullptr;
  auto device = Graphics::getDevice();
  Ptr<gpu::Buffer> buffer;
  gpu::Buffer::CreateInfo vertexBufferInfo{};
  vertexBufferInfo.allocator = GlobalAllocator::get();
  vertexBufferInfo.size = size;
  vertexBufferInfo.usage = usage;
  buffer = device->createBuffer(vertexBufferInfo);

  Ptr<gpu::TransferBuffer> transferBuffer;
  {
    {
      gpu::TransferBuffer::CreateInfo info{};
      info.allocator = GlobalAllocator::get();
      info.size = size;
      info.usage = gpu::TransferBufferUsage::Upload;
      transferBuffer = device->createTransferBuffer(info);
      auto *pMapped = transferBuffer->map(false);
      memcpy(pMapped, data, size);
      transferBuffer->unmap();
    }
    {
      gpu::CommandBuffer::CreateInfo info{};
      info.allocator = GlobalAllocator::get();
      auto commandBuffer = device->acquireCommandBuffer(info);
      {

        auto copyPass = commandBuffer->beginCopyPass();
        {

          gpu::BufferTransferInfo src{};
          src.offset = 0;
          src.transferBuffer = transferBuffer;
          gpu::BufferRegion dst{};
          dst.offset = 0;
          dst.size = size;
          dst.buffer = buffer;
          copyPass->uploadBuffer(src, dst, false);
        }
        commandBuffer->endCopyPass(copyPass);
      }
      device->submitCommandBuffer(commandBuffer);
    }
  }
  return buffer;
}

Buffer Model::getBoneUniformBuffer() const {
  const auto matrixCount = boneMatrices.size() < shaderBoneCapacity
                               ? boneMatrices.size()
                               : shaderBoneCapacity;
  auto size = shaderBoneCapacity * sizeof(Mat4);
  auto *ptr = (Mat4 *)GlobalAllocator::get()->allocate(size);
  for (size_t i = 0; i < shaderBoneCapacity; ++i) {
    ptr[i] = Mat4::identity();
  }
  if (matrixCount > 0) {
    memcpy(ptr, boneMatrices.data(), matrixCount * sizeof(Mat4));
  }
  auto deleter = Deleter<void>(GlobalAllocator::get(), size);
  return Buffer(BufferType::Binary, Ptr<void>(ptr, std::move(deleter)), size);
}
void Model::play(float start) {
  time = start;
  loadBoneUniform(time);
}

bool Model::playAnimation(StringView name) {
  for (size_t i = 0; i < vrmAnimations.size(); ++i) {
    if (vrmAnimations[i].first == name) {
      currentVrmAnimation = i;
      play(0.0f);
      return true;
    }
  }
  return false;
}

void Model::update(float delta_time) {
  time += delta_time;
  loadBoneUniform(time);
}

void Model::clearAnimation() {
  animationVertexBuffer.reset();
  boneMap.clear();
  boneMatrices.clear();
  skeletalAnimation = {};
  vrmAnimations.clear();
  currentVrmAnimation = 0;
  time = 0.0f;
}

void Model::loadBoneUniform(float start) {
  auto &animation = vrmAnimations.empty()
                        ? skeletalAnimation
                        : vrmAnimations[currentVrmAnimation].second;
  if (animation.owner) {
    animation.update(start);
    boneMatrices = animation.getFinalBoneMatrices();
  }
}
bool Model::hasTexture(TextureKey type) const {
  return getTexture(type) != nullptr;
}
Ptr<Texture> Model::getTexture(TextureKey type) const {
  const auto index = static_cast<UInt32>(type);
  if (index >= textures.size())
    return nullptr;
  if (textures[index])
    return textures[index];
  for (const auto &part : parts)
    if (auto t = part->getTexture(type))
      return t;
  return nullptr;
}
void Model::setTexture(TextureKey type, const Ptr<Texture> &texture) {
  const auto index = static_cast<UInt32>(type);
  if (index >= textures.size())
    return;
  textures[index] = texture;
  for (const auto &part : parts)
    part->setTexture(type, texture);
}

Mesh Model::getMesh() const {
  if (!parts.empty() && mesh.data()->vertices.empty()) {
    auto target = mesh.data();
    for (const auto &part : parts) {
      const auto source = part->getMesh().data();
      const auto offset = static_cast<UInt32>(target->vertices.size());
      target->vertices.insert(target->vertices.end(), source->vertices.begin(),
                              source->vertices.end());
      for (auto index : source->indices)
        target->indices.push_back(offset + index);
    }
  }
  return mesh;
}

UInt32 Model::getTriangleCount() const {
  UInt32 count = 0;
  if (parts.empty())
    return static_cast<UInt32>(mesh.data()->indices.size() / 3);
  for (const auto &part : parts)
    count += part->getTriangleCount();
  return count;
}

bool Model::isReady() const {
  if (data)
    return false;
  if (parts.empty() && (!vertexBuffer || !indexBuffer))
    return false;
  for (const auto &part : parts)
    if (!part->isReady())
      return false;
  for (const auto &texture : textures)
    if (texture && !texture->getRaw())
      return false;
  return true;
}

} // namespace sinen
