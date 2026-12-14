#include "vulkan_command.hpp"

#include "vulkan_convert.hpp"
#include "vulkan_device.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace sinen::gpu::vulkan {
static VkDeviceSize alignUp(VkDeviceSize value, VkDeviceSize alignment) {
  if (alignment == 0) {
    return value;
  }
  return (value + alignment - 1) & ~(alignment - 1);
}

void memoryBarrier(VkCommandBuffer cmd, VkPipelineStageFlags2 srcStage,
                   VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage,
                   VkAccessFlags2 dstAccess) {
  VkMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
  barrier.srcStageMask = srcStage;
  barrier.srcAccessMask = srcAccess;
  barrier.dstStageMask = dstStage;
  barrier.dstAccessMask = dstAccess;
  VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dependency.memoryBarrierCount = 1;
  dependency.pMemoryBarriers = &barrier;
  vkCmdPipelineBarrier2(cmd, &dependency);
}

struct ImageScope {
  VkPipelineStageFlags2 stages;
  VkAccessFlags2 access;
};
static ImageScope imageScope(VkImageLayout layout) {
  switch (layout) {
  case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
    return {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};
  case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
    return {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT};
  case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
    return {VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
  case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
    return {VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
  case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
    return {VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
  case VK_IMAGE_LAYOUT_GENERAL:
    return {VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
  default:
    return {VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};
  }
}

CommandBuffer::CommandBuffer(const CreateInfo &createInfo, Device &device,
                             VkCommandBuffer commandBuffer,
                             VkSemaphore imageAvailable)
    : gpu::CommandBuffer(createInfo), device(device),
      commandBuffer(commandBuffer), imageAvailable(imageAvailable),
      descriptorPools(createInfo.allocator),
      uniformRange(device.getUniformRange()),
      vertexUniformSlotOffsets(createInfo.allocator),
      fragmentUniformSlotOffsets(createInfo.allocator),
      computeUniformSlotOffsets(createInfo.allocator),
      referencedBuffers(createInfo.allocator),
      referencedTextures(createInfo.allocator),
      referencedSamplers(createInfo.allocator),
      referencedPipelines(createInfo.allocator),
      referencedComputePipelines(createInfo.allocator),
      referencedAccelerationStructures(createInfo.allocator),
      referencedRayTracingPipelines(createInfo.allocator),
      referencedTransferBuffers(createInfo.allocator) {
  vertexUniformSlotOffsets.resize(32);
  fragmentUniformSlotOffsets.resize(32);
  computeUniformSlotOffsets.resize(32);
}

void CommandBuffer::markSubmitted(uint64_t serial) {
  for (auto &resource : referencedTransferBuffers)
    downCast<TransferBuffer>(resource)->markSubmitted(serial);
}

bool CommandBuffer::recycle() {
  if (vkResetCommandBuffer(commandBuffer, 0) != VK_SUCCESS)
    return false;
  for (size_t i = 0; i < usedPools; ++i)
    if (vkResetDescriptorPool(device.getVkDevice(), descriptorPools[i], 0) !=
        VK_SUCCESS)
      return false;
  usedPools = 0;
  remainingDescriptorSets = 0;
  remainingDescriptors = {};
  descriptorAllocationFailed = false;
  referencedBuffers.clear();
  referencedTextures.clear();
  referencedSamplers.clear();
  referencedPipelines.clear();
  referencedComputePipelines.clear();
  referencedAccelerationStructures.clear();
  referencedRayTracingPipelines.clear();
  referencedTransferBuffers.clear();
  swapchainUsed = false;
  geometryIndex = 0;
  uniforms.used = 0;
  for (auto &stream : geometry)
    stream.used = 0;
  return true;
}

bool CommandBuffer::allocateStream(Stream &stream, VkDeviceSize size,
                                   VkBufferUsageFlags usage) {
  VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  buffer.size = size;
  buffer.usage = usage;
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO;
  allocation.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                     VMA_ALLOCATION_CREATE_MAPPED_BIT;
  VmaAllocationInfo info{};
  if (vmaCreateBuffer(device.getVmaAllocator(), &buffer, &allocation,
                      &stream.buffer, &stream.allocation,
                      &info) != VK_SUCCESS) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: mapped stream allocation failed");
    return false;
  }
  stream.mapped = info.pMappedData;
  stream.capacity = size;
  return true;
}

VkBuffer CommandBuffer::getUniformBuffer() {
  // Transfer-only submissions never allocate uniform storage. Reserve a full
  // descriptor range past the last possible aligned dynamic offset.
  if (!uniforms.buffer &&
      !allocateStream(uniforms, 4 * 1024 * 1024 + uniformRange,
                      VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT))
    return VK_NULL_HANDLE;
  return uniforms.buffer;
}

Ptr<gpu::Buffer>
CommandBuffer::createTransientBuffer(const gpu::Buffer::CreateInfo &info,
                                     const void *data) {
  if (!data || !info.size ||
      (info.usage != BufferUsage::Vertex && info.usage != BufferUsage::Index))
    return nullptr;
  while (geometryIndex < geometry.size() &&
         alignUp(geometry[geometryIndex].used, 16) + info.size >
             geometry[geometryIndex].capacity)
    ++geometryIndex;
  if (geometryIndex == geometry.size()) {
    Stream stream{};
    if (!allocateStream(stream, std::max<VkDeviceSize>(256 * 1024, info.size),
                        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                            VK_BUFFER_USAGE_INDEX_BUFFER_BIT))
      return nullptr;
    geometry.push_back(stream);
  }
  auto &stream = geometry[geometryIndex];
  const auto offset = alignUp(stream.used, 16);
  std::memcpy(static_cast<uint8_t *>(stream.mapped) + offset, data, info.size);
  stream.used = offset + info.size;
  return makePtr<Buffer>(info.allocator, info, device, stream.buffer, offset);
}

CommandBuffer::~CommandBuffer() {
  VkDevice vkDevice = device.getVkDevice();
  if (vkDevice == VK_NULL_HANDLE) {
    return;
  }

  for (VkDescriptorPool pool : descriptorPools)
    vkDestroyDescriptorPool(vkDevice, pool, nullptr);
  for (auto &stream : geometry)
    vmaDestroyBuffer(device.getVmaAllocator(), stream.buffer,
                     stream.allocation);
  if (uniforms.buffer)
    vmaDestroyBuffer(device.getVmaAllocator(), uniforms.buffer,
                     uniforms.allocation);
  vkDestroySemaphore(vkDevice, imageAvailable, nullptr);
  if (commandBuffer != VK_NULL_HANDLE) {
    vkFreeCommandBuffers(vkDevice, device.getCommandPool(), 1, &commandBuffer);
  }
}

bool CommandBuffer::allocateDescriptorSets(
    std::span<const VkDescriptorSetLayout> layouts, VkDescriptorSet *sets,
    std::initializer_list<VkDescriptorPoolSize> required) {
  if (layouts.empty())
    return true;
  if (descriptorAllocationFailed)
    return false;

  constexpr std::array poolSizes = {
      VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 512},
      VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 256},
      VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 256},
      VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 64}};
  const size_t typeCount =
      (device.supportsRayTracing() || device.supportsRayQuery())
          ? poolSizes.size()
          : poolSizes.size() - 1;
  const auto setCount = static_cast<uint32_t>(layouts.size());
  decltype(remainingDescriptors) needed{};
  for (const auto &request : required) {
    const auto end = poolSizes.begin() + typeCount;
    const auto type =
        std::find_if(poolSizes.begin(), end, [&](const auto &size) {
          return size.type == request.type;
        });
    if (type == end) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                   "Vulkan: unsupported descriptor type %d", request.type);
      descriptorAllocationFailed = true;
      return false;
    }
    needed[type - poolSizes.begin()] += request.descriptorCount;
  }

  bool fits = setCount <= remainingDescriptorSets;
  for (size_t i = 0; i < typeCount; ++i)
    fits &= needed[i] <= remainingDescriptors[i];

  const auto vkDevice = device.getVkDevice();
  VkDescriptorSetAllocateInfo allocInfo{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocInfo.descriptorSetCount = setCount;
  allocInfo.pSetLayouts = layouts.data();
  VkResult result = VK_ERROR_OUT_OF_POOL_MEMORY;
  if (fits) {
    allocInfo.descriptorPool = descriptorPools[usedPools - 1];
    result = vkAllocateDescriptorSets(vkDevice, &allocInfo, sets);
  }
  if (result == VK_ERROR_OUT_OF_POOL_MEMORY ||
      result == VK_ERROR_FRAGMENTED_POOL) {
    auto sizes = poolSizes;
    for (size_t i = 0; i < typeCount; ++i)
      sizes[i].descriptorCount = std::max(sizes[i].descriptorCount, needed[i]);
    VkDescriptorPoolCreateInfo poolInfo{
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = std::max(1024u, setCount);
    poolInfo.poolSizeCount = static_cast<uint32_t>(typeCount);
    poolInfo.pPoolSizes = sizes.data();
    // Earlier sets remain live until the command buffer completes.
    if (usedPools == descriptorPools.size()) {
      VkDescriptorPool pool = VK_NULL_HANDLE;
      result = vkCreateDescriptorPool(vkDevice, &poolInfo, nullptr, &pool);
      if (result != VK_SUCCESS) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "Vulkan: vkCreateDescriptorPool failed: %d", result);
        descriptorAllocationFailed = true;
        return false;
      }
      descriptorPools.push_back(pool);
    }
    const auto pool = descriptorPools[usedPools++];
    remainingDescriptorSets = poolInfo.maxSets;
    for (size_t i = 0; i < typeCount; ++i)
      remainingDescriptors[i] = sizes[i].descriptorCount;
    allocInfo.descriptorPool = pool;
    result = vkAllocateDescriptorSets(vkDevice, &allocInfo, sets);
  }
  if (result != VK_SUCCESS) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: vkAllocateDescriptorSets failed: %d", result);
    descriptorAllocationFailed = true;
    return false;
  }
  remainingDescriptorSets -= setCount;
  for (size_t i = 0; i < typeCount; ++i)
    remainingDescriptors[i] -= needed[i];
  return true;
}

void CommandBuffer::markUsesSwapchain(uint32_t imageIndex) {
  swapchainUsed = true;
  swapchainImageIndex = imageIndex;
}

void CommandBuffer::keepAlive(Ptr<gpu::Buffer> resource) {
  if (resource) {
    referencedBuffers.push_back(std::move(resource));
  }
}

void CommandBuffer::keepAlive(Ptr<gpu::Texture> resource) {
  if (resource) {
    referencedTextures.push_back(std::move(resource));
  }
}

void CommandBuffer::keepAlive(Ptr<gpu::Sampler> resource) {
  if (resource) {
    referencedSamplers.push_back(std::move(resource));
  }
}

void CommandBuffer::keepAlive(Ptr<gpu::GraphicsPipeline> resource) {
  if (resource) {
    referencedPipelines.push_back(std::move(resource));
  }
}

void CommandBuffer::keepAlive(Ptr<gpu::ComputePipeline> resource) {
  if (resource) {
    referencedComputePipelines.push_back(std::move(resource));
  }
}

void CommandBuffer::keepAlive(Ptr<gpu::AccelerationStructure> resource) {
  if (resource) {
    referencedAccelerationStructures.push_back(std::move(resource));
  }
}

void CommandBuffer::keepAlive(Ptr<gpu::RayTracingPipeline> resource) {
  if (resource) {
    referencedRayTracingPipelines.push_back(std::move(resource));
  }
}

void CommandBuffer::keepAlive(Ptr<gpu::TransferBuffer> resource) {
  if (resource) {
    referencedTransferBuffers.push_back(std::move(resource));
  }
}

void CommandBuffer::setVertexUniformSlotOffset(uint32_t slot, uint32_t offset) {
  if (slot >= static_cast<uint32_t>(vertexUniformSlotOffsets.size())) {
    vertexUniformSlotOffsets.resize(slot + 1);
  }
  vertexUniformSlotOffsets[slot] = offset;
}

void CommandBuffer::setFragmentUniformSlotOffset(uint32_t slot,
                                                 uint32_t offset) {
  if (slot >= static_cast<uint32_t>(fragmentUniformSlotOffsets.size())) {
    fragmentUniformSlotOffsets.resize(slot + 1);
  }
  fragmentUniformSlotOffsets[slot] = offset;
}

void CommandBuffer::setComputeUniformSlotOffset(uint32_t slot,
                                                uint32_t offset) {
  if (slot >= static_cast<uint32_t>(computeUniformSlotOffsets.size())) {
    computeUniformSlotOffsets.resize(slot + 1);
  }
  computeUniformSlotOffsets[slot] = offset;
}

uint32_t CommandBuffer::getVertexUniformSlotOffset(uint32_t slot) const {
  if (slot >= static_cast<uint32_t>(vertexUniformSlotOffsets.size())) {
    return 0;
  }
  return vertexUniformSlotOffsets[slot];
}

uint32_t CommandBuffer::getFragmentUniformSlotOffset(uint32_t slot) const {
  if (slot >= static_cast<uint32_t>(fragmentUniformSlotOffsets.size())) {
    return 0;
  }
  return fragmentUniformSlotOffsets[slot];
}

uint32_t CommandBuffer::getComputeUniformSlotOffset(uint32_t slot) const {
  if (slot >= static_cast<uint32_t>(computeUniformSlotOffsets.size())) {
    return 0;
  }
  return computeUniformSlotOffsets[slot];
}

bool CommandBuffer::ensureRecording() {
  if (recording) {
    return true;
  }

  VkCommandBufferBeginInfo beginInfo{};
  beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if (vkBeginCommandBuffer(commandBuffer, &beginInfo) != VK_SUCCESS) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: vkBeginCommandBuffer failed");
    return false;
  }
  recording = true;
  std::fill(vertexUniformSlotOffsets.begin(), vertexUniformSlotOffsets.end(),
            0u);
  std::fill(fragmentUniformSlotOffsets.begin(),
            fragmentUniformSlotOffsets.end(), 0u);
  std::fill(computeUniformSlotOffsets.begin(), computeUniformSlotOffsets.end(),
            0u);
  return true;
}

void CommandBuffer::transitionTexture(Texture &texture,
                                      VkImageLayout newLayout) {
  // Repeated attachment writes still require a dependency, even with LOAD.
  if (texture.getLayout() == newLayout &&
      (newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ||
       newLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL))
    return;
  VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
  barrier.oldLayout = texture.getLayout();
  barrier.newLayout = newLayout;
  barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = texture.getImage();
  barrier.subresourceRange.aspectMask = texture.getAspectMask();
  barrier.subresourceRange.baseMipLevel = 0;
  barrier.subresourceRange.levelCount = texture.getMipLevels();
  barrier.subresourceRange.baseArrayLayer = 0;
  barrier.subresourceRange.layerCount = texture.getLayers();

  const auto src = imageScope(barrier.oldLayout);
  const auto dst = imageScope(barrier.newLayout);
  barrier.srcStageMask = src.stages;
  barrier.srcAccessMask = src.access;
  barrier.dstStageMask = dst.stages;
  barrier.dstAccessMask = dst.access;
  if (barrier.oldLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR ||
      (swapchainUsed &&
       &texture == device.getSwapchainTexture(swapchainImageIndex) &&
       barrier.oldLayout == VK_IMAGE_LAYOUT_UNDEFINED))
    barrier.srcStageMask = dst.stages;
  VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dependency.imageMemoryBarrierCount = 1;
  dependency.pImageMemoryBarriers = &barrier;
  vkCmdPipelineBarrier2(commandBuffer, &dependency);
  texture.setLayout(newLayout);
}

bool CommandBuffer::finishForSubmit() {
  if (!recording)
    return false;
  auto flush = [&](const Stream &stream) {
    if (stream.used)
      vmaFlushAllocation(device.getVmaAllocator(), stream.allocation, 0,
                         stream.used);
  };
  flush(uniforms);
  for (auto &stream : geometry)
    flush(stream);

  if (swapchainUsed) {
    Texture *swapTex = device.getSwapchainTexture(swapchainImageIndex);
    if (swapTex) {
      transitionTexture(*swapTex, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
  }

  if (vkEndCommandBuffer(commandBuffer) != VK_SUCCESS) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: vkEndCommandBuffer failed");
    return false;
  }
  recording = false;
  return true;
}

Ptr<gpu::CopyPass> CommandBuffer::beginCopyPass() {
  ensureRecording();
  VkPipelineStageFlags2 producers = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT |
                                    VK_PIPELINE_STAGE_2_COPY_BIT |
                                    VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT;
  if (device.supportsRayTracing())
    producers |= VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR |
                 VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
  memoryBarrier(commandBuffer, producers,
                VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT |
                    VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_COPY_BIT,
                VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT);
  return makePtr<CopyPass>(getCreateInfo().allocator, device, *this);
}

void CommandBuffer::endCopyPass(Ptr<gpu::CopyPass>) {
  VkPipelineStageFlags2 consumers = VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT |
                                    VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT |
                                    VK_PIPELINE_STAGE_2_HOST_BIT;
  if (device.supportsRayTracing())
    consumers |= VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR |
                 VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR;
  memoryBarrier(commandBuffer, VK_PIPELINE_STAGE_2_COPY_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT, consumers,
                VK_ACCESS_2_MEMORY_READ_BIT |
                    VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
}

Ptr<gpu::ComputePass> CommandBuffer::beginComputePass(
    const Array<StorageTextureBinding> &,
    const Array<StorageBufferBinding> &storageBuffers) {
  ensureRecording();
  VkPipelineStageFlags2 producers =
      VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
  if (device.supportsRayTracing())
    producers |= VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR;
  memoryBarrier(commandBuffer, producers,
                VK_ACCESS_2_TRANSFER_WRITE_BIT |
                    VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                    VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
  Array<StorageBufferBinding> buffers(storageBuffers,
                                      getCreateInfo().allocator);
  return makePtr<ComputePass>(getCreateInfo().allocator, device, *this,
                              std::move(buffers));
}

void CommandBuffer::endComputePass(Ptr<gpu::ComputePass> /*computePass*/) {}

Ptr<gpu::RayTracingPass> CommandBuffer::beginRayTracingPass() {
  if (!device.supportsRayTracing()) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: ray tracing is not supported by this device");
    return nullptr;
  }
  ensureRecording();
  memoryBarrier(commandBuffer,
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT |
                    VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR |
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR |
                    VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                    VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT |
                    VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR);
  return makePtr<RayTracingPass>(getCreateInfo().allocator, device, *this);
}

void CommandBuffer::endRayTracingPass(
    Ptr<gpu::RayTracingPass> /*rayTracingPass*/) {}

Ptr<gpu::RenderPass>
CommandBuffer::beginRenderPass(const Array<ColorTargetInfo> &infos,
                               const DepthStencilTargetInfo &depthStencilInfo,
                               float r, float g, float b, float a) {
  ensureRecording();
  auto pass = makePtr<RenderPass>(getCreateInfo().allocator, device, *this);
  if (!pass->begin(infos, depthStencilInfo, r, g, b, a))
    return nullptr;
  return pass;
}

void CommandBuffer::endRenderPass(Ptr<gpu::RenderPass> renderPass) {
  downCast<RenderPass>(renderPass)->end();
}

void CommandBuffer::pushVertexUniformData(UInt32 slot, const void *data,
                                          Size size) {
  setVertexUniformSlotOffset(slot, pushUniformDataInternal(data, size));
}

void CommandBuffer::pushFragmentUniformData(UInt32 slot, const void *data,
                                            Size size) {
  setFragmentUniformSlotOffset(slot, pushUniformDataInternal(data, size));
}

void CommandBuffer::pushComputeUniformData(UInt32 slot, const void *data,
                                           Size size) {
  setComputeUniformSlotOffset(slot, pushUniformDataInternal(data, size));
}

uint32_t CommandBuffer::pushUniformDataInternal(const void *data, Size size) {
  ensureRecording();
  if (!getUniformBuffer()) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: uniform buffer not mapped");
    return 0;
  }
  if (size > uniformRange) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: uniform push too large (%zu > %llu)", size,
                 static_cast<unsigned long long>(uniformRange));
    return 0;
  }

  VkDeviceSize aligned = alignUp(uniforms.used, device.getUniformAlignment());
  if (aligned + uniformRange > uniforms.capacity) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: uniform buffer out of space");
    return 0;
  }
  std::memcpy(static_cast<uint8_t *>(uniforms.mapped) + aligned, data, size);
  uniforms.used = aligned + size;
  return static_cast<uint32_t>(aligned);
}

CopyPass::CopyPass(Device &device, CommandBuffer &commandBuffer)
    : device(device), commandBuffer(commandBuffer) {}

namespace {
void copyBuffer(VkCommandBuffer cmd, VkBuffer source, VkDeviceSize sourceOffset,
                VkBuffer destination, VkDeviceSize destinationOffset,
                VkDeviceSize size) {
  VkBufferCopy2 region{VK_STRUCTURE_TYPE_BUFFER_COPY_2};
  region.srcOffset = sourceOffset;
  region.dstOffset = destinationOffset;
  region.size = size;
  VkCopyBufferInfo2 copy{VK_STRUCTURE_TYPE_COPY_BUFFER_INFO_2};
  copy.srcBuffer = source;
  copy.dstBuffer = destination;
  copy.regionCount = 1;
  copy.pRegions = &region;
  vkCmdCopyBuffer2(cmd, &copy);
}

VkBufferImageCopy2 imageRegion(const Texture &texture,
                               const TextureRegion &region,
                               VkDeviceSize offset) {
  VkBufferImageCopy2 copy{VK_STRUCTURE_TYPE_BUFFER_IMAGE_COPY_2};
  copy.bufferOffset = offset;
  copy.imageSubresource = {texture.getAspectMask(), region.mipLevel,
                           region.layer, 1};
  copy.imageOffset = {int32_t(region.x), int32_t(region.y), int32_t(region.z)};
  copy.imageExtent = {region.width, region.height, region.depth};
  return copy;
}

void copyToImage(CommandBuffer &commands, VkBuffer source, Texture &target,
                 const VkBufferImageCopy2 &region) {
  commands.transitionTexture(target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  VkCopyBufferToImageInfo2 copy{VK_STRUCTURE_TYPE_COPY_BUFFER_TO_IMAGE_INFO_2};
  copy.srcBuffer = source;
  copy.dstImage = target.getImage();
  copy.dstImageLayout = target.getLayout();
  copy.regionCount = 1;
  copy.pRegions = &region;
  vkCmdCopyBufferToImage2(commands.getNative(), &copy);
  if (target.getCreateInfo().usage == TextureUsage::Sampler)
    commands.transitionTexture(target,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}
} // namespace

void CopyPass::uploadBuffer(const BufferTransferInfo &src,
                            const BufferRegion &dst, bool /*cycle*/) {
  commandBuffer.keepAlive(src.transferBuffer);
  commandBuffer.keepAlive(dst.buffer);
  copyBuffer(commandBuffer.getNative(),
             downCast<TransferBuffer>(src.transferBuffer)->getNative(),
             src.offset, downCast<Buffer>(dst.buffer)->getNative(), dst.offset,
             dst.size);
}

void CopyPass::downloadBuffer(const BufferRegion &src,
                              const BufferTransferInfo &dst) {
  commandBuffer.keepAlive(src.buffer);
  commandBuffer.keepAlive(dst.transferBuffer);
  copyBuffer(commandBuffer.getNative(),
             downCast<Buffer>(src.buffer)->getNative(), src.offset,
             downCast<TransferBuffer>(dst.transferBuffer)->getNative(),
             dst.offset, src.size);
}

void CopyPass::uploadTexture(const TextureTransferInfo &src,
                             const TextureRegion &dst, bool /*cycle*/) {
  commandBuffer.keepAlive(src.transferBuffer);
  commandBuffer.keepAlive(dst.texture);
  const auto target = downCast<Texture>(dst.texture);
  copyToImage(commandBuffer,
              downCast<TransferBuffer>(src.transferBuffer)->getNative(),
              *target, imageRegion(*target, dst, src.offset));
}

bool CopyPass::copyBufferToTexture(const BufferRegion &src,
                                   const TextureRegion &dst,
                                   UInt32 bytesPerRow) {
  if (!validBufferTextureCopy(src, dst, bytesPerRow))
    return false;
  auto source = downCast<Buffer>(src.buffer);
  auto target = downCast<Texture>(dst.texture);
  if (!source || !target)
    return false;
  commandBuffer.keepAlive(src.buffer);
  commandBuffer.keepAlive(dst.texture);
  auto region = imageRegion(*target, dst, src.offset);
  const UInt32 bpp =
      target->getCreateInfo().format == TextureFormat::R32G32B32A32_FLOAT ? 16
                                                                          : 4;
  region.bufferRowLength = bytesPerRow / bpp;
  region.bufferImageHeight = dst.height;
  copyToImage(commandBuffer, source->getNative(), *target, region);
  return true;
}

void CopyPass::downloadTexture(const TextureRegion &src,
                               const TextureTransferInfo &dst) {
  commandBuffer.keepAlive(src.texture);
  commandBuffer.keepAlive(dst.transferBuffer);
  auto source = downCast<Texture>(src.texture);
  const auto oldLayout = source->getLayout();
  commandBuffer.transitionTexture(*source,
                                  VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  const auto region = imageRegion(*source, src, dst.offset);
  VkCopyImageToBufferInfo2 copy{VK_STRUCTURE_TYPE_COPY_IMAGE_TO_BUFFER_INFO_2};
  copy.srcImage = source->getImage();
  copy.srcImageLayout = source->getLayout();
  copy.dstBuffer = downCast<TransferBuffer>(dst.transferBuffer)->getNative();
  copy.regionCount = 1;
  copy.pRegions = &region;
  vkCmdCopyImageToBuffer2(commandBuffer.getNative(), &copy);
  if (oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
    commandBuffer.transitionTexture(*source, oldLayout);
}

void CopyPass::copyTexture(const TextureLocation &src,
                           const TextureLocation &dst, UInt32 width,
                           UInt32 height, UInt32 depth, bool /*cycle*/) {
  commandBuffer.keepAlive(src.texture);
  commandBuffer.keepAlive(dst.texture);
  auto srcTex = downCast<Texture>(src.texture);
  auto dstTex = downCast<Texture>(dst.texture);
  const auto oldLayout = srcTex->getLayout();
  commandBuffer.transitionTexture(*srcTex,
                                  VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  commandBuffer.transitionTexture(*dstTex,
                                  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

  VkImageCopy2 copy{VK_STRUCTURE_TYPE_IMAGE_COPY_2};
  copy.srcSubresource.aspectMask = srcTex->getAspectMask();
  copy.srcSubresource.mipLevel = src.mipLevel;
  copy.srcSubresource.baseArrayLayer = src.layer;
  copy.srcSubresource.layerCount = 1;
  copy.srcOffset = {static_cast<int32_t>(src.x), static_cast<int32_t>(src.y),
                    static_cast<int32_t>(src.z)};
  copy.dstSubresource.aspectMask = dstTex->getAspectMask();
  copy.dstSubresource.mipLevel = dst.mipLevel;
  copy.dstSubresource.baseArrayLayer = dst.layer;
  copy.dstSubresource.layerCount = 1;
  copy.dstOffset = {static_cast<int32_t>(dst.x), static_cast<int32_t>(dst.y),
                    static_cast<int32_t>(dst.z)};
  copy.extent = {width, height, depth};
  VkCopyImageInfo2 info{VK_STRUCTURE_TYPE_COPY_IMAGE_INFO_2};
  info.srcImage = srcTex->getImage();
  info.srcImageLayout = srcTex->getLayout();
  info.dstImage = dstTex->getImage();
  info.dstImageLayout = dstTex->getLayout();
  info.regionCount = 1;
  info.pRegions = &copy;
  vkCmdCopyImage2(commandBuffer.getNative(), &info);
  if (oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
    commandBuffer.transitionTexture(*srcTex, oldLayout);
  if (dstTex->getCreateInfo().usage == TextureUsage::Sampler)
    commandBuffer.transitionTexture(*dstTex,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

RenderPass::RenderPass(Device &device, CommandBuffer &commandBuffer)
    : device(device), commandBuffer(commandBuffer),
      cmd(commandBuffer.getNative()),
      accelerationStructures(commandBuffer.getCreateInfo().allocator) {}

bool RenderPass::begin(const Array<ColorTargetInfo> &infos,
                       const DepthStencilTargetInfo &depthStencilInfo, float r,
                       float g, float b, float a) {
  VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
  rendering.layerCount = 1;
  VkRenderingAttachmentInfo single{};
  std::vector<VkRenderingAttachmentInfo> multiple;
  if (infos.size() > 1)
    multiple.resize(infos.size());
  auto *colors = multiple.empty() ? &single : multiple.data();
  rendering.colorAttachmentCount = static_cast<uint32_t>(infos.size());
  rendering.pColorAttachments = colors;
  auto &extent = rendering.renderArea.extent;
  extent = {UINT32_MAX, UINT32_MAX};
  auto attach = [&](const Ptr<gpu::Texture> &resource, VkImageLayout layout) {
    auto tex = downCast<Texture>(resource);
    if (!tex || !tex->getView()) {
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                   "Vulkan: missing attachment view");
      return VkImageView{};
    }
    commandBuffer.keepAlive(resource);
    extent.width = std::min(extent.width, tex->getWidth());
    extent.height = std::min(extent.height, tex->getHeight());
    commandBuffer.transitionTexture(*tex, layout);
    return tex->getView();
  };
  for (size_t i = 0; i < infos.size(); ++i) {
    const auto &info = infos[i];
    auto &color = colors[i];
    color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.imageView = attach(info.texture, color.imageLayout);
    if (!color.imageView)
      return false;
    color.loadOp = convert::loadOpFrom(info.loadOp);
    color.storeOp = convert::storeOpFrom(info.storeOp);
    color.clearValue.color = {{r, g, b, a}};
    if (info.resolveTexture) {
      color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
      color.resolveImageLayout = color.imageLayout;
      color.resolveImageView = attach(info.resolveTexture, color.imageLayout);
      if (!color.resolveImageView)
        return false;
    }
  }
  VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  VkRenderingAttachmentInfo stencil{};
  if (depthStencilInfo.texture) {
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depth.imageView = attach(depthStencilInfo.texture, depth.imageLayout);
    if (!depth.imageView)
      return false;
    depth.loadOp = convert::loadOpFrom(depthStencilInfo.loadOp);
    depth.storeOp = convert::storeOpFrom(depthStencilInfo.storeOp);
    depth.clearValue.depthStencil = {depthStencilInfo.clearDepth,
                                     depthStencilInfo.clearStencil};
    rendering.pDepthAttachment = &depth;
    if (downCast<Texture>(depthStencilInfo.texture)->getAspectMask() &
        VK_IMAGE_ASPECT_STENCIL_BIT) {
      stencil = depth;
      stencil.loadOp = convert::loadOpFrom(depthStencilInfo.stencilLoadOp);
      stencil.storeOp = convert::storeOpFrom(depthStencilInfo.stencilStoreOp);
      rendering.pStencilAttachment = &stencil;
    }
  }
  if (infos.empty() && !depthStencilInfo.texture)
    return false;
  vkCmdBeginRendering(cmd, &rendering);
  return true;
}

void RenderPass::end() { vkCmdEndRendering(cmd); }

bool RenderPass::ensureDescriptorSet() {
  if (!boundPipeline)
    return false;
  const auto &layout = boundPipeline->getLayoutInfo();
  const auto uniformCount =
      layout.vertexUniformBindingCount + layout.fragmentUniformBindingCount;
  if (!vertexUniformSet) {
    if (uniformCount && !commandBuffer.getUniformBuffer())
      return false;
    const std::array layouts{layout.vertexUniformSetLayout,
                             layout.fragmentUniformSetLayout};
    VkDescriptorSet sets[2]{};
    if (!commandBuffer.allocateDescriptorSets(
            layouts, sets,
            {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, uniformCount}}))
      return false;
    vertexUniformSet = sets[0];
    fragmentUniformSet = sets[1];
    if (uniformCount) {
      VkDescriptorBufferInfo buffer{commandBuffer.getUniformBuffer(), 0,
                                    commandBuffer.getUniformRange()};
      std::vector<VkWriteDescriptorSet> writes(uniformCount);
      for (uint32_t i = 0; i < uniformCount; ++i) {
        auto &write = writes[i];
        const bool vertex = i < layout.vertexUniformBindingCount;
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = vertex ? vertexUniformSet : fragmentUniformSet;
        write.dstBinding = vertex ? i : i - layout.vertexUniformBindingCount;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        write.pBufferInfo = &buffer;
      }
      vkUpdateDescriptorSets(device.getVkDevice(), uniformCount, writes.data(),
                             0, nullptr);
    }
  }

  // Descriptor sets referenced by a recorded draw must remain immutable.
  if (fragmentSamplerSet &&
      std::equal(samplers.begin(), samplers.end(), writtenSamplers.begin(),
                 writtenSamplers.end(), [](const auto &a, const auto &b) {
                   return a.sampler == b.sampler && a.imageView == b.imageView;
                 }))
    return true;
  if (!commandBuffer.allocateDescriptorSets(
          std::span(&layout.fragmentSamplerSetLayout, 1), &fragmentSamplerSet,
          {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            layout.fragmentSamplerBindingCount}}))
    return false;
  writtenSamplers = samplers;
  if (!samplers.empty()) {
    std::vector<VkWriteDescriptorSet> writes(samplers.size());
    for (uint32_t i = 0; i < samplers.size(); ++i) {
      auto &write = writes[i];
      write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      write.dstSet = fragmentSamplerSet;
      write.dstBinding = i;
      write.descriptorCount = 1;
      write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      write.pImageInfo = &samplers[i];
    }
    vkUpdateDescriptorSets(device.getVkDevice(),
                           layout.fragmentSamplerBindingCount, writes.data(), 0,
                           nullptr);
  }
  return true;
}

bool RenderPass::ensureAccelerationStructureDescriptorSet() {
  if (accelerationStructureSet != VK_NULL_HANDLE ||
      accelerationStructures.empty())
    return true;
  const auto &layoutInfo = boundPipeline->getLayoutInfo();
  if (layoutInfo.accelerationStructureSetLayout == VK_NULL_HANDLE)
    return true;
  if (!commandBuffer.allocateDescriptorSets(
          std::span(&layoutInfo.accelerationStructureSetLayout, 1),
          &accelerationStructureSet,
          {{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,
            rayQueryAccelerationStructureBindings}}))
    return false;

  Array<VkAccelerationStructureKHR> handles(
      commandBuffer.getCreateInfo().allocator);
  handles.resize(accelerationStructures.size());
  for (uint32_t i = 0; i < accelerationStructures.size(); ++i) {
    auto native = downCast<AccelerationStructure>(accelerationStructures[i]);
    handles[i] = native ? native->getNative() : VK_NULL_HANDLE;
    commandBuffer.keepAlive(accelerationStructures[i]);
  }

  Array<VkWriteDescriptorSetAccelerationStructureKHR> asInfos(
      commandBuffer.getCreateInfo().allocator);
  Array<VkWriteDescriptorSet> writes(commandBuffer.getCreateInfo().allocator);
  asInfos.resize(handles.size());
  writes.resize(handles.size());
  for (uint32_t i = 0; i < handles.size(); ++i) {
    asInfos[i].sType =
        VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
    asInfos[i].accelerationStructureCount = 1;
    asInfos[i].pAccelerationStructures = &handles[i];
    writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[i].pNext = &asInfos[i];
    writes[i].dstSet = accelerationStructureSet;
    writes[i].dstBinding = accelerationStructureStartSlot + i;
    writes[i].descriptorCount = 1;
    writes[i].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
  }
  vkUpdateDescriptorSets(device.getVkDevice(), writes.size(), writes.data(), 0,
                         nullptr);
  return true;
}

bool RenderPass::bindDescriptorSet() {
  if (!ensureDescriptorSet() || !ensureAccelerationStructureDescriptorSet())
    return false;

  const auto &layoutInfo = boundPipeline->getLayoutInfo();
  dynamicOffsets.clear();
  dynamicOffsets.reserve(layoutInfo.vertexUniformBindingCount +
                         layoutInfo.fragmentUniformBindingCount);
  for (uint32_t i = 0; i < layoutInfo.vertexUniformBindingCount; ++i) {
    dynamicOffsets.push_back(commandBuffer.getVertexUniformSlotOffset(i));
  }
  for (uint32_t i = 0; i < layoutInfo.fragmentUniformBindingCount; ++i) {
    dynamicOffsets.push_back(commandBuffer.getFragmentUniformSlotOffset(i));
  }
  std::array<VkDescriptorSet, 3> sets = {vertexUniformSet, fragmentSamplerSet,
                                         fragmentUniformSet};
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                          layoutInfo.pipelineLayout, 1,
                          static_cast<uint32_t>(sets.size()), sets.data(),
                          dynamicOffsets.size(), dynamicOffsets.data());
  if (accelerationStructureSet != VK_NULL_HANDLE) {
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            layoutInfo.pipelineLayout, 6, 1,
                            &accelerationStructureSet, 0, nullptr);
  }
  return true;
}

void RenderPass::bindGraphicsPipeline(
    Ptr<gpu::GraphicsPipeline> graphicsPipeline) {
  accelerationStructures.clear();
  accelerationStructureSet = VK_NULL_HANDLE;
  if (graphicsPipeline) {
    samplers.assign(
        downCast<GraphicsPipeline>(graphicsPipeline)
            ->getLayoutInfo()
            .fragmentSamplerBindingCount,
        VkDescriptorImageInfo{device.getDefaultSampler(),
                              device.getDefaultTextureView(),
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
    if (graphicsPipeline == boundPipeline)
      return;
  }
  commandBuffer.keepAlive(graphicsPipeline);
  boundPipeline = downCast<GraphicsPipeline>(graphicsPipeline);
  if (!boundPipeline) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: null graphics pipeline binding");
    return;
  }
  vertexUniformSet = VK_NULL_HANDLE;
  fragmentSamplerSet = VK_NULL_HANDLE;
  fragmentUniformSet = VK_NULL_HANDLE;
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                    boundPipeline->getNative());
}

void RenderPass::bindVertexBuffers(UInt32 startSlot,
                                   const Array<BufferBinding> &bindings) {
  // Keep the common streams bound across draws, including instance offsets.
  for (size_t i = 0; i < bindings.size(); ++i) {
    const auto slot = startSlot + static_cast<uint32_t>(i);
    const auto &binding = bindings[i];
    const auto buffer = downCast<Buffer>(binding.buffer);
    const auto handle = buffer->getNative();
    const auto offset = buffer->getOffset() + binding.offset;
    if (slot < vertexBuffers.size()) {
      if (handle == vertexBuffers[slot] && offset == vertexOffsets[slot])
        continue;
      vertexBuffers[slot] = handle;
      vertexOffsets[slot] = offset;
    }
    commandBuffer.keepAlive(binding.buffer);
    vkCmdBindVertexBuffers(cmd, slot, 1, &handle, &offset);
  }
}

void RenderPass::bindIndexBuffer(const BufferBinding &binding,
                                 IndexElementSize indexElementSize) {
  const auto buffer = downCast<Buffer>(binding.buffer);
  const auto offset = buffer->getOffset() + binding.offset;
  const auto type = indexElementSize == IndexElementSize::Uint16
                        ? VK_INDEX_TYPE_UINT16
                        : VK_INDEX_TYPE_UINT32;
  if (indexBuffer == buffer->getNative() && indexOffset == offset &&
      indexType == type)
    return;
  commandBuffer.keepAlive(binding.buffer);
  indexBuffer = buffer->getNative();
  indexOffset = offset;
  indexType = type;
  vkCmdBindIndexBuffer(cmd, indexBuffer, indexOffset, indexType);
}

void RenderPass::bindFragmentSamplers(
    UInt32 startSlot, const Array<TextureSamplerBinding> &bindings) {
  for (const auto &binding : bindings)
    bindFragmentSampler(startSlot++, binding);
}

void RenderPass::bindFragmentSampler(UInt32 slot,
                                     const TextureSamplerBinding &binding) {
  if (slot >= samplers.size())
    return;
  auto texture = downCast<Texture>(binding.texture);
  auto sampler = downCast<Sampler>(binding.sampler);
  // Layout transitions belong to the producing pass, outside dynamic rendering.
  if (!texture || !sampler ||
      texture->getLayout() != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: texture is not ready for sampling");
    return;
  }
  samplers[slot] = {sampler->getNative(), texture->getView(),
                    texture->getLayout()};
  if (fragmentSamplerSet &&
      writtenSamplers[slot].sampler == sampler->getNative() &&
      writtenSamplers[slot].imageView == texture->getView())
    return;
  commandBuffer.keepAlive(binding.texture);
  commandBuffer.keepAlive(binding.sampler);
}

void RenderPass::bindAccelerationStructures(
    UInt32 startSlot,
    const Array<Ptr<gpu::AccelerationStructure>> &accelerationStructures) {
  if (!device.supportsRayQuery()) {
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                "Vulkan: graphics acceleration structure binding ignored "
                "because ray query is disabled");
    return;
  }
  accelerationStructureStartSlot = startSlot;
  accelerationStructureSet = VK_NULL_HANDLE;
  this->accelerationStructures = Array<Ptr<gpu::AccelerationStructure>>(
      accelerationStructures, commandBuffer.getCreateInfo().allocator);
}

void RenderPass::setViewport(const Viewport &viewport) {
  VkViewport vp{};
  vp.x = viewport.x;
  // Flip the Vulkan viewport to match the public coordinate system.
  vp.y = viewport.y + viewport.height;
  vp.width = viewport.width;
  vp.height = -viewport.height;
  vp.minDepth = viewport.minDepth;
  vp.maxDepth = viewport.maxDepth;
  vkCmdSetViewport(cmd, 0, 1, &vp);
}

void RenderPass::setScissor(Int32 x, Int32 y, Int32 width, Int32 height) {
  VkRect2D scissor{};
  scissor.offset = {x, y};
  scissor.extent = {static_cast<uint32_t>(width),
                    static_cast<uint32_t>(height)};
  vkCmdSetScissor(cmd, 0, 1, &scissor);
}

void RenderPass::drawPrimitives(UInt32 numVertices, UInt32 numInstances,
                                UInt32 firstVertex, UInt32 firstInstance) {
  if (bindDescriptorSet())
    vkCmdDraw(cmd, numVertices, numInstances, firstVertex, firstInstance);
}

void RenderPass::drawIndexedPrimitives(UInt32 numIndices, UInt32 numInstances,
                                       UInt32 firstIndex, UInt32 vertexOffset,
                                       UInt32 firstInstance) {
  if (bindDescriptorSet())
    vkCmdDrawIndexed(cmd, numIndices, numInstances, firstIndex, vertexOffset,
                     firstInstance);
}

ComputePass::ComputePass(Device &device, CommandBuffer &commandBuffer,
                         Array<StorageBufferBinding> storageBuffers)
    : device(device), commandBuffer(commandBuffer),
      cmd(commandBuffer.getNative()),
      accelerationStructures(commandBuffer.getCreateInfo().allocator),
      storageBuffers(std::move(storageBuffers)) {}

bool ComputePass::ensureDescriptorSet() {
  if (!boundPipeline)
    return false;
  if (uniformSet != VK_NULL_HANDLE)
    return true;
  const auto &layoutInfo = boundPipeline->getLayoutInfo();
  std::array<VkDescriptorSetLayout, 2> setLayouts = {
      layoutInfo.storageBufferSetLayout, layoutInfo.uniformSetLayout};
  std::array<VkDescriptorSet, 2> sets = {VK_NULL_HANDLE, VK_NULL_HANDLE};

  if (!commandBuffer.allocateDescriptorSets(
          setLayouts, sets.data(),
          {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            layoutInfo.storageBufferBindingCount},
           {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
            layoutInfo.uniformBindingCount}}))
    return false;
  storageBufferSet = sets[0];
  uniformSet = sets[1];

  Array<VkWriteDescriptorSet> writes(commandBuffer.getCreateInfo().allocator);
  Array<VkDescriptorBufferInfo> storageInfos(
      commandBuffer.getCreateInfo().allocator);
  if (layoutInfo.uniformBindingCount && !commandBuffer.getUniformBuffer())
    return false;
  const uint32_t storageCount = std::min<uint32_t>(
      storageBuffers.size(), layoutInfo.storageBufferBindingCount);
  storageInfos.resize(storageCount);
  for (uint32_t i = 0; i < storageCount; ++i) {
    commandBuffer.keepAlive(storageBuffers[i].buffer);
    auto buffer = downCast<Buffer>(storageBuffers[i].buffer);
    if (!buffer) {
      continue;
    }
    VkDescriptorBufferInfo bi{};
    bi.buffer = buffer->getNative();
    bi.offset = 0;
    bi.range = buffer->getCreateInfo().size;
    storageInfos[i] = bi;

    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = storageBufferSet;
    w.dstBinding = i;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w.pBufferInfo = &storageInfos[i];
    writes.push_back(w);
  }

  Array<VkDescriptorBufferInfo> uniformInfos(
      commandBuffer.getCreateInfo().allocator);
  uniformInfos.resize(layoutInfo.uniformBindingCount);
  for (uint32_t i = 0; i < layoutInfo.uniformBindingCount; ++i) {
    VkDescriptorBufferInfo bi{};
    bi.buffer = commandBuffer.getUniformBuffer();
    bi.offset = 0;
    bi.range = commandBuffer.getUniformRange();
    uniformInfos[i] = bi;

    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = uniformSet;
    w.dstBinding = i;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    w.pBufferInfo = &uniformInfos[i];
    writes.push_back(w);
  }

  vkUpdateDescriptorSets(device.getVkDevice(), writes.size(), writes.data(), 0,
                         nullptr);
  return true;
}

bool ComputePass::ensureAccelerationStructureDescriptorSet() {
  if (accelerationStructureSet != VK_NULL_HANDLE ||
      accelerationStructures.empty())
    return true;
  const auto &layoutInfo = boundPipeline->getLayoutInfo();
  if (layoutInfo.accelerationStructureSetLayout == VK_NULL_HANDLE)
    return true;
  if (!commandBuffer.allocateDescriptorSets(
          std::span(&layoutInfo.accelerationStructureSetLayout, 1),
          &accelerationStructureSet,
          {{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,
            rayQueryAccelerationStructureBindings}}))
    return false;

  Array<VkAccelerationStructureKHR> handles(
      commandBuffer.getCreateInfo().allocator);
  handles.resize(accelerationStructures.size());
  for (uint32_t i = 0; i < accelerationStructures.size(); ++i) {
    auto native = downCast<AccelerationStructure>(accelerationStructures[i]);
    handles[i] = native ? native->getNative() : VK_NULL_HANDLE;
    commandBuffer.keepAlive(accelerationStructures[i]);
  }

  Array<VkWriteDescriptorSetAccelerationStructureKHR> asInfos(
      commandBuffer.getCreateInfo().allocator);
  Array<VkWriteDescriptorSet> writes(commandBuffer.getCreateInfo().allocator);
  asInfos.resize(handles.size());
  writes.resize(handles.size());
  for (uint32_t i = 0; i < handles.size(); ++i) {
    asInfos[i].sType =
        VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
    asInfos[i].accelerationStructureCount = 1;
    asInfos[i].pAccelerationStructures = &handles[i];
    writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[i].pNext = &asInfos[i];
    writes[i].dstSet = accelerationStructureSet;
    writes[i].dstBinding = accelerationStructureStartSlot + i;
    writes[i].descriptorCount = 1;
    writes[i].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
  }
  vkUpdateDescriptorSets(device.getVkDevice(), writes.size(), writes.data(), 0,
                         nullptr);
  return true;
}

bool ComputePass::bindDescriptorSet() {
  if (!ensureDescriptorSet() || !ensureAccelerationStructureDescriptorSet())
    return false;
  const auto &layoutInfo = boundPipeline->getLayoutInfo();
  Array<uint32_t> dynamicOffsets(commandBuffer.getCreateInfo().allocator);
  dynamicOffsets.reserve(layoutInfo.uniformBindingCount);
  for (uint32_t i = 0; i < layoutInfo.uniformBindingCount; ++i) {
    dynamicOffsets.push_back(commandBuffer.getComputeUniformSlotOffset(i));
  }
  std::array<VkDescriptorSet, 2> sets = {storageBufferSet, uniformSet};
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                          layoutInfo.pipelineLayout, 0,
                          static_cast<uint32_t>(sets.size()), sets.data(),
                          dynamicOffsets.size(), dynamicOffsets.data());
  if (accelerationStructureSet != VK_NULL_HANDLE) {
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                            layoutInfo.pipelineLayout, 6, 1,
                            &accelerationStructureSet, 0, nullptr);
  }
  return true;
}

void ComputePass::bindComputePipeline(
    Ptr<gpu::ComputePipeline> computePipeline) {
  commandBuffer.keepAlive(computePipeline);
  boundPipeline = downCast<ComputePipeline>(computePipeline);
  if (!boundPipeline) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: null compute pipeline binding");
    return;
  }
  storageBufferSet = VK_NULL_HANDLE;
  uniformSet = VK_NULL_HANDLE;
  accelerationStructureSet = VK_NULL_HANDLE;
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                    boundPipeline->getNative());
}

void ComputePass::bindAccelerationStructures(
    UInt32 startSlot,
    const Array<Ptr<gpu::AccelerationStructure>> &accelerationStructures) {
  if (!device.supportsRayQuery()) {
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                "Vulkan: compute acceleration structure binding ignored "
                "because ray query is disabled");
    return;
  }
  accelerationStructureStartSlot = startSlot;
  accelerationStructureSet = VK_NULL_HANDLE;
  this->accelerationStructures = Array<Ptr<gpu::AccelerationStructure>>(
      accelerationStructures, commandBuffer.getCreateInfo().allocator);
}

void ComputePass::dispatchWorkgroups(UInt32 groupCountX, UInt32 groupCountY,
                                     UInt32 groupCountZ) {
  if (bindDescriptorSet())
    vkCmdDispatch(cmd, groupCountX, groupCountY, groupCountZ);
}
} // namespace sinen::gpu::vulkan
