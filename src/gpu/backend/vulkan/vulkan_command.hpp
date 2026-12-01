#pragma once
#include <core/data/array.hpp>
#include <gpu/gpu_command_buffer.hpp>

#include <array>
#include <initializer_list>
#include <span>

#include "vulkan_resources.hpp"

namespace sinen::gpu::vulkan {
class Device;

class CommandBuffer : public gpu::CommandBuffer {
public:
  CommandBuffer(const CreateInfo &createInfo, Device &device,
                VkCommandBuffer commandBuffer, VkFence fence,
                VkBuffer uniformBuffer, VmaAllocation uniformAllocation,
                void *uniformMapped, VkDeviceSize uniformSize,
                VkDeviceSize uniformAlignment);
  ~CommandBuffer() override;

  VkCommandBuffer getNative() const { return commandBuffer; }
  VkFence getFence() const { return fence; }
  bool
  allocateDescriptorSets(std::span<const VkDescriptorSetLayout> layouts,
                         VkDescriptorSet *sets,
                         std::initializer_list<VkDescriptorPoolSize> required);
  VkBuffer getUniformBuffer() const { return uniformBuffer; }
  VmaAllocation getUniformAllocation() const { return uniformAllocation; }
  VkDeviceSize getUniformRange() const { return uniformRange; }

  void markUsesSwapchain(uint32_t imageIndex);
  bool usesSwapchain() const { return swapchainUsed; }
  uint32_t getSwapchainImageIndex() const { return swapchainImageIndex; }

  void keepAlive(Ptr<gpu::Buffer> resource);
  void keepAlive(Ptr<gpu::Texture> resource);
  void keepAlive(Ptr<gpu::Sampler> resource);
  void keepAlive(Ptr<gpu::GraphicsPipeline> resource);
  void keepAlive(Ptr<gpu::ComputePipeline> resource);
  void keepAlive(Ptr<gpu::AccelerationStructure> resource);
  void keepAlive(Ptr<gpu::RayTracingPipeline> resource);
  void keepAlive(Ptr<gpu::TransferBuffer> resource);
  void keepAliveRenderPassHandles(VkRenderPass renderPass,
                                  VkFramebuffer framebuffer);

  void ensureRecording();
  void finishForSubmit();

  void transitionTexture(Texture &texture, VkImageLayout newLayout);

  void setVertexUniformSlotOffset(uint32_t slot, uint32_t offset);
  void setFragmentUniformSlotOffset(uint32_t slot, uint32_t offset);
  void setComputeUniformSlotOffset(uint32_t slot, uint32_t offset);
  uint32_t getVertexUniformSlotOffset(uint32_t slot) const;
  uint32_t getFragmentUniformSlotOffset(uint32_t slot) const;
  uint32_t getComputeUniformSlotOffset(uint32_t slot) const;

  Ptr<gpu::CopyPass> beginCopyPass() override;
  void endCopyPass(Ptr<gpu::CopyPass> copyPass) override;
  Ptr<gpu::ComputePass>
  beginComputePass(const Array<StorageTextureBinding> &storageTextures,
                   const Array<StorageBufferBinding> &storageBuffers) override;
  void endComputePass(Ptr<gpu::ComputePass> computePass) override;
  Ptr<gpu::RayTracingPass> beginRayTracingPass() override;
  void endRayTracingPass(Ptr<gpu::RayTracingPass> rayTracingPass) override;
  Ptr<gpu::RenderPass>
  beginRenderPass(const Array<ColorTargetInfo> &infos,
                  const DepthStencilTargetInfo &depthStencilInfo, float r = 0.f,
                  float g = 0.f, float b = 0.f, float a = 1.f) override;
  void endRenderPass(Ptr<gpu::RenderPass> renderPass) override;
  void pushVertexUniformData(UInt32 slot, const void *data, Size size) override;
  void pushFragmentUniformData(UInt32 slot, const void *data,
                               Size size) override;
  void pushComputeUniformData(UInt32 slot, const void *data,
                              Size size) override;

private:
  uint32_t pushUniformDataInternal(const void *data, Size size);

  Device &device;
  VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  Array<VkDescriptorPool> descriptorPools;
  std::array<uint32_t, 4> remainingDescriptors{};
  uint32_t remainingDescriptorSets = 0;
  bool descriptorAllocationFailed = false;

  VkBuffer uniformBuffer = VK_NULL_HANDLE;
  VmaAllocation uniformAllocation = VK_NULL_HANDLE;
  void *uniformMapped = nullptr;
  VkDeviceSize uniformSize = 0;
  VkDeviceSize uniformAlignment = 256;
  VkDeviceSize uniformWriteOffset = 0;
  VkDeviceSize uniformRange = 0;

  Array<uint32_t> vertexUniformSlotOffsets;
  Array<uint32_t> fragmentUniformSlotOffsets;
  Array<uint32_t> computeUniformSlotOffsets;
  Array<Ptr<gpu::Buffer>> referencedBuffers;
  Array<Ptr<gpu::Texture>> referencedTextures;
  Array<Ptr<gpu::Sampler>> referencedSamplers;
  Array<Ptr<gpu::GraphicsPipeline>> referencedPipelines;
  Array<Ptr<gpu::ComputePipeline>> referencedComputePipelines;
  Array<Ptr<gpu::AccelerationStructure>> referencedAccelerationStructures;
  Array<Ptr<gpu::RayTracingPipeline>> referencedRayTracingPipelines;
  Array<Ptr<gpu::TransferBuffer>> referencedTransferBuffers;
  Array<VkRenderPass> referencedRenderPasses;
  Array<VkFramebuffer> referencedFramebuffers;

  bool recording = false;
  bool swapchainUsed = false;
  uint32_t swapchainImageIndex = 0;
};

class CopyPass : public gpu::CopyPass {
public:
  bool copyBufferToTexture(const BufferRegion &src, const TextureRegion &dst,
                           UInt32 bytesPerRow) override;
  CopyPass(Device &device, CommandBuffer &commandBuffer);
  ~CopyPass() override = default;

  void uploadTexture(const TextureTransferInfo &src, const TextureRegion &dst,
                     bool cycle) override;
  void downloadTexture(const TextureRegion &src,
                       const TextureTransferInfo &dst) override;
  void uploadBuffer(const BufferTransferInfo &src, const BufferRegion &dst,
                    bool cycle) override;
  void downloadBuffer(const BufferRegion &src,
                      const BufferTransferInfo &dst) override;
  void copyTexture(const TextureLocation &src, const TextureLocation &dst,
                   UInt32 width, UInt32 height, UInt32 depth,
                   bool cycle) override;

private:
  Device &device;
  CommandBuffer &commandBuffer;
};

class RenderPass : public gpu::RenderPass {
public:
  RenderPass(Device &device, CommandBuffer &commandBuffer);
  ~RenderPass() override = default;

  void begin(const Array<ColorTargetInfo> &infos,
             const DepthStencilTargetInfo &depthStencilInfo, float r, float g,
             float b, float a);
  void end();

  void
  bindGraphicsPipeline(Ptr<gpu::GraphicsPipeline> graphicsPipeline) override;
  void bindVertexBuffers(UInt32 slot,
                         const Array<BufferBinding> &bindings) override;
  void bindIndexBuffer(const BufferBinding &binding,
                       IndexElementSize indexElementSize) override;
  void
  bindFragmentSamplers(UInt32 slot,
                       const Array<TextureSamplerBinding> &bindings) override;
  void bindFragmentSampler(UInt32 startSlot,
                           const TextureSamplerBinding &binding) override;
  void bindAccelerationStructures(UInt32 startSlot,
                                  const Array<Ptr<gpu::AccelerationStructure>>
                                      &accelerationStructures) override;
  void setViewport(const Viewport &viewport) override;
  void setScissor(Int32 x, Int32 y, Int32 width, Int32 height) override;
  void drawPrimitives(UInt32 numVertices, UInt32 numInstances,
                      UInt32 firstVertex, UInt32 firstInstance) override;
  void drawIndexedPrimitives(UInt32 numIndices, UInt32 numInstances,
                             UInt32 firstIndex, UInt32 vertexOffset,
                             UInt32 firstInstance) override;

private:
  bool ensureDescriptorSet();
  bool ensureAccelerationStructureDescriptorSet();
  bool bindDescriptorSet();

  Device &device;
  CommandBuffer &commandBuffer;
  VkCommandBuffer cmd = VK_NULL_HANDLE;

  Ptr<GraphicsPipeline> boundPipeline = nullptr;
  VkDescriptorSet vertexUniformSet = VK_NULL_HANDLE;
  VkDescriptorSet fragmentSamplerSet = VK_NULL_HANDLE;
  VkDescriptorSet fragmentUniformSet = VK_NULL_HANDLE;
  VkDescriptorSet accelerationStructureSet = VK_NULL_HANDLE;
  UInt32 accelerationStructureStartSlot = 0;
  Array<Ptr<gpu::AccelerationStructure>> accelerationStructures;
  VkRenderPass renderPass = VK_NULL_HANDLE;
  VkFramebuffer framebuffer = VK_NULL_HANDLE;
};

class ComputePass : public gpu::ComputePass {
public:
  ComputePass(Device &device, CommandBuffer &commandBuffer,
              Array<StorageBufferBinding> storageBuffers);
  ~ComputePass() override = default;

  void bindComputePipeline(Ptr<gpu::ComputePipeline> computePipeline) override;
  void bindAccelerationStructures(UInt32 startSlot,
                                  const Array<Ptr<gpu::AccelerationStructure>>
                                      &accelerationStructures) override;
  void dispatchWorkgroups(UInt32 groupCountX, UInt32 groupCountY,
                          UInt32 groupCountZ) override;

private:
  bool ensureDescriptorSet();
  bool ensureAccelerationStructureDescriptorSet();
  bool bindDescriptorSet();

  Device &device;
  CommandBuffer &commandBuffer;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  Ptr<ComputePipeline> boundPipeline = nullptr;
  VkDescriptorSet storageBufferSet = VK_NULL_HANDLE;
  VkDescriptorSet uniformSet = VK_NULL_HANDLE;
  VkDescriptorSet accelerationStructureSet = VK_NULL_HANDLE;
  UInt32 accelerationStructureStartSlot = 0;
  Array<Ptr<gpu::AccelerationStructure>> accelerationStructures;
  Array<StorageBufferBinding> storageBuffers;
};

class RayTracingPass : public gpu::RayTracingPass {
public:
  RayTracingPass(Device &device, CommandBuffer &commandBuffer);
  ~RayTracingPass() override = default;

  void buildBottomLevelAccelerationStructure(
      Ptr<gpu::AccelerationStructure> dst,
      const Array<gpu::RayTracingGeometry> &geometries,
      Ptr<gpu::Buffer> scratchBuffer, UInt64 scratchOffset,
      gpu::RayTracingBuildFlags flags,
      Ptr<gpu::AccelerationStructure> src = nullptr) override;
  void buildTopLevelAccelerationStructure(
      Ptr<gpu::AccelerationStructure> dst, const gpu::BufferBinding &instances,
      UInt32 instanceCount, Ptr<gpu::Buffer> scratchBuffer,
      UInt64 scratchOffset, gpu::RayTracingBuildFlags flags,
      Ptr<gpu::AccelerationStructure> src = nullptr) override;
  void bindAccelerationStructures(UInt32 startSlot,
                                  const Array<Ptr<gpu::AccelerationStructure>>
                                      &accelerationStructures) override;
  void bindStorageBuffers(
      UInt32 startSlot,
      const Array<gpu::StorageBufferBinding> &storageBuffers) override;
  void bindRayTracingPipeline(Ptr<gpu::RayTracingPipeline> pipeline) override;
  void dispatchRays(const gpu::RayTracingShaderTableRegion &rayGeneration,
                    const gpu::RayTracingShaderTableRegion &miss,
                    const gpu::RayTracingShaderTableRegion &hit,
                    const gpu::RayTracingShaderTableRegion &callable,
                    UInt32 width, UInt32 height, UInt32 depth) override;

private:
  bool bindDescriptorSets();

  Device &device;
  CommandBuffer &commandBuffer;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  Ptr<RayTracingPipeline> boundPipeline = nullptr;
  UInt32 accelerationStructureStartSlot = 0;
  UInt32 storageBufferStartSlot = 0;
  Array<Ptr<gpu::AccelerationStructure>> accelerationStructures;
  Array<gpu::StorageBufferBinding> storageBuffers;
};

} // namespace sinen::gpu::vulkan
