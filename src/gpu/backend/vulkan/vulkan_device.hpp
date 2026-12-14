#pragma once
#include <gpu/gpu_device.hpp>

#include "vulkan_command.hpp"
#include "vulkan_resources.hpp"

#include "vma.hpp"

#include <SDL3/SDL_video.h>
#include <deque>

namespace sinen::gpu::vulkan {
class Texture;

class Device : public gpu::Device {
public:
  explicit Device(const CreateInfo &createInfo);
  ~Device() override;

  bool claimWindow(void *window) override;
  Ptr<gpu::Buffer> createBuffer(const Buffer::CreateInfo &createInfo) override;
  Ptr<gpu::Texture>
  createTexture(const Texture::CreateInfo &createInfo) override;
  Ptr<gpu::Sampler>
  createSampler(const Sampler::CreateInfo &createInfo) override;
  Ptr<gpu::TransferBuffer>
  createTransferBuffer(const TransferBuffer::CreateInfo &createInfo) override;
  Ptr<gpu::Shader> createShader(const Shader::CreateInfo &createInfo) override;
  Ptr<gpu::GraphicsPipeline> createGraphicsPipeline(
      const GraphicsPipeline::CreateInfo &createInfo) override;
  Ptr<gpu::ComputePipeline>
  createComputePipeline(const ComputePipeline::CreateInfo &createInfo) override;
  bool supportsRayTracing() const override {
    return !deviceLost && rayTracingSupported;
  }
  bool supportsRayQuery() const override {
    return !deviceLost && rayQuerySupported;
  }
  gpu::RayTracingAccelerationStructureBuildSizes
  getBottomLevelAccelerationStructureBuildSizes(
      const Array<gpu::RayTracingGeometry> &geometries,
      gpu::RayTracingBuildFlags flags) override;
  gpu::RayTracingAccelerationStructureBuildSizes
  getTopLevelAccelerationStructureBuildSizes(
      UInt32 instanceCount, gpu::RayTracingBuildFlags flags) override;
  Ptr<gpu::AccelerationStructure> createAccelerationStructure(
      const gpu::AccelerationStructure::CreateInfo &createInfo) override;
  Ptr<gpu::RayTracingPipeline> createRayTracingPipeline(
      const gpu::RayTracingPipeline::CreateInfo &createInfo) override;
  Ptr<gpu::CommandBuffer>
  acquireCommandBuffer(const CommandBuffer::CreateInfo &createInfo) override;
  void submitCommandBuffer(Ptr<gpu::CommandBuffer> commandBuffer) override;
  Ptr<gpu::Texture>
  acquireSwapchainTexture(Ptr<gpu::CommandBuffer> commandBuffer) override;
  gpu::TextureFormat getSwapchainFormat() const override;
  void beginFrame() override;
  void endFrame() override;
  void waitForGpuIdle() override;
  void releaseResources() override;
  String getDriver() const override;
  String getName() const override;
  GPUBackendAPI getBackendAPI() const override { return GPUBackendAPI::Vulkan; }

  // Internals for backend classes.
  VkInstance getVkInstance() const { return instance; }
  VkDevice getVkDevice() const { return device; }
  VkPhysicalDevice getVkPhysicalDevice() const { return physicalDevice; }
  VkQueue getQueue() const { return queue; }
  uint32_t getQueueFamilyIndex() const { return queueFamilyIndex; }
  VmaAllocator getVmaAllocator() const { return vmaAllocator; }
  VkCommandPool getCommandPool() const { return commandPool; }
  VkDeviceSize getUniformAlignment() const { return uniformAlignment; }
  VkDeviceSize getUniformRange() const { return uniformRange; }
  const VkPhysicalDeviceRayTracingPipelinePropertiesKHR &
  getRayTracingPipelineProperties() const {
    return rayTracingPipelineProperties;
  }
  VkSampler getDefaultSampler() const { return defaultSampler; }
  VkImageView getDefaultTextureView() const { return defaultTextureView; }
  Ptr<gpu::Sampler> getDefaultSamplerObject() const {
    return defaultSamplerObject;
  }
  Ptr<gpu::Texture> getDefaultTexture() const { return defaultTexture; }
  bool hasValidDevice() const { return device != VK_NULL_HANDLE; }
  void setDebugName(VkObjectType objectType, uint64_t objectHandle,
                    const char *name) const;

  Texture *getSwapchainTexture(uint32_t index) const;
  VkImage getSwapchainImage(uint32_t index) const;

private:
  void initializeVulkan();
  void createInstance();
  void setupDebugMessenger();
  void createSurface();
  void pickPhysicalDevice();
  void createLogicalDevice();
  void createAllocator();
  void createCommandPool();
  void createSwapchain();
  void destroySwapchain();
  void recreateSwapchain();
  bool createDefaultResources();
  void disableRayTracing(const char *reason);
  void markDeviceLost(const char *context);

  SDL_Window *window = nullptr;
  bool initialized = false;
  bool deviceLost = false;

  VkInstance instance = VK_NULL_HANDLE;
  VkDebugUtilsMessengerEXT debugMessenger = VK_NULL_HANDLE;
  VkSurfaceKHR surface = VK_NULL_HANDLE;
  VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  VkQueue queue = VK_NULL_HANDLE;
  uint32_t queueFamilyIndex = 0;

  VmaAllocator vmaAllocator = VK_NULL_HANDLE;
  VkCommandPool commandPool = VK_NULL_HANDLE;

  VkSwapchainKHR swapchain = VK_NULL_HANDLE;
  VkFormat swapchainVkFormat = VK_FORMAT_UNDEFINED;
  VkExtent2D swapchainExtent{};
  std::vector<VkImage> swapchainImages;
  std::vector<VkImageView> swapchainImageViews;
  std::vector<Ptr<Texture>> swapchainTextures;

  VkPhysicalDeviceFeatures enabledFeatures{};
  VkBool32 maintenance4 = VK_FALSE;
  VkPipelineCache pipelineCache = VK_NULL_HANDLE;
  VkDeviceSize uniformAlignment = 1;

  // One timeline covers all submissions to the graphics/compute queue.
  struct Submission {
    uint64_t serial;
    Ptr<CommandBuffer> commands;
  };
  VkSemaphore timeline = VK_NULL_HANDLE;
  uint64_t submitted = 0;
  std::deque<Submission> pending;
  std::vector<Ptr<CommandBuffer>> available;
  std::array<uint64_t, 2> frames{};
  size_t frameIndex = 0;
  std::vector<VkSemaphore> renderFinished;
  friend class TransferBuffer;
  bool reclaim(uint64_t waitUntil = 0);

  Ptr<gpu::Sampler> defaultSamplerObject = nullptr;
  VkSampler defaultSampler = VK_NULL_HANDLE;
  Ptr<Texture> defaultTexture;
  VkImageView defaultTextureView = VK_NULL_HANDLE;

  VkDeviceSize uniformRange = 4096;
  VkDeviceSize storageAlignment = 1;
  bool rayTracingSupported = false;
  bool rayQuerySupported = false;
  VkPhysicalDeviceRayTracingPipelinePropertiesKHR
      rayTracingPipelineProperties{};
};
} // namespace sinen::gpu::vulkan
