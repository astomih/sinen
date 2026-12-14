#include "vulkan_command.hpp"
#include "vulkan_device.hpp"

#include <SDL3/SDL.h>

#include <algorithm>

#include "volk.hpp"

namespace sinen::gpu::vulkan {
bool Device::reclaim(uint64_t waitUntil) {
  if (deviceLost || !timeline)
    return false;
  if (pending.empty())
    return true;
  uint64_t completed = 0;
  VkResult result = vkGetSemaphoreCounterValue(device, timeline, &completed);
  if (result == VK_SUCCESS && completed < waitUntil) {
    VkSemaphoreWaitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
    wait.semaphoreCount = 1;
    wait.pSemaphores = &timeline;
    wait.pValues = &waitUntil;
    result = vkWaitSemaphores(device, &wait, UINT64_MAX);
    completed = waitUntil;
  }
  if (result != VK_SUCCESS) {
    if (result == VK_ERROR_DEVICE_LOST)
      markDeviceLost("Vulkan: timeline wait failed");
    else
      SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                   "Vulkan: timeline query/wait failed: %d", result);
    return false;
  }
  while (!pending.empty() && pending.front().serial <= completed) {
    auto commands = std::move(pending.front().commands);
    pending.pop_front();
    // Never restart a command buffer still referenced by a caller.
    if (commands.use_count() == 1 && available.size() < 8 &&
        commands->recycle())
      available.push_back(std::move(commands));
  }
  return true;
}

void Device::beginFrame() { reclaim(frames[frameIndex]); }

void Device::endFrame() {
  frames[frameIndex] = submitted;
  frameIndex = (frameIndex + 1) % frames.size();
}

Ptr<gpu::CommandBuffer>
Device::acquireCommandBuffer(const CommandBuffer::CreateInfo &createInfo) {
  if (deviceLost || !commandPool || !timeline)
    return nullptr;
  // Bound staging memory even when a scene uploads many assets before its first
  // frame.
  if (pending.size() >= 32) {
    if (!reclaim(pending.front().serial))
      return nullptr;
  } else if (available.empty() && !reclaim())
    return nullptr;
  for (auto it = available.rbegin(); it != available.rend(); ++it) {
    if ((*it)->getCreateInfo().allocator != createInfo.allocator)
      continue;
    auto cb = std::move(*it);
    available.erase(std::next(it).base());
    return cb->ensureRecording() ? cb : nullptr;
  }

  VkCommandBufferAllocateInfo alloc{
      VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  alloc.commandPool = commandPool;
  alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  alloc.commandBufferCount = 1;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  if (vkAllocateCommandBuffers(device, &alloc, &cmd) != VK_SUCCESS) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: vkAllocateCommandBuffers failed");
    return nullptr;
  }
  VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  VkSemaphore acquire = VK_NULL_HANDLE;
  if (vkCreateSemaphore(device, &info, nullptr, &acquire) != VK_SUCCESS) {
    vkFreeCommandBuffers(device, commandPool, 1, &cmd);
    return nullptr;
  }
  auto cb = makePtr<CommandBuffer>(createInfo.allocator, createInfo, *this, cmd,
                                   acquire);
  return cb->ensureRecording() ? cb : nullptr;
}

Ptr<gpu::Texture>
Device::acquireSwapchainTexture(Ptr<gpu::CommandBuffer> commandBuffer) {
  if (deviceLost || !commandBuffer) {
    return nullptr;
  }
  if (!swapchain) {
    createSwapchain();
    if (!swapchain) {
      return nullptr;
    }
  } else if (window) {
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window, &width, &height);
    const uint32_t drawableWidth = static_cast<uint32_t>(std::max(0, width));
    const uint32_t drawableHeight = static_cast<uint32_t>(std::max(0, height));
    if (drawableWidth == 0 || drawableHeight == 0) {
      return nullptr;
    }
    if (drawableWidth != swapchainExtent.width ||
        drawableHeight != swapchainExtent.height) {
      recreateSwapchain();
      if (!swapchain) {
        return nullptr;
      }
    }
  }
  auto cb = downCast<CommandBuffer>(commandBuffer);
  const auto imageAvailableSemaphore = cb->acquireSemaphore();
  uint32_t imageIndex = 0;
  VkResult res = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX,
                                       imageAvailableSemaphore, VK_NULL_HANDLE,
                                       &imageIndex);
  if (res == VK_ERROR_DEVICE_LOST) {
    markDeviceLost("Vulkan: vkAcquireNextImageKHR failed");
    return nullptr;
  }
  if (res == VK_ERROR_OUT_OF_DATE_KHR) {
    recreateSwapchain();
    if (!swapchain) {
      return nullptr;
    }
    res = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX,
                                imageAvailableSemaphore, VK_NULL_HANDLE,
                                &imageIndex);
    if (res == VK_ERROR_DEVICE_LOST) {
      markDeviceLost("Vulkan: vkAcquireNextImageKHR failed after recreate");
      return nullptr;
    }
  }
  if (res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: vkAcquireNextImageKHR failed: %d", res);
    return nullptr;
  }
  cb->markUsesSwapchain(imageIndex);
  return swapchainTextures[imageIndex];
}

void Device::submitCommandBuffer(Ptr<gpu::CommandBuffer> commandBuffer) {
  if (deviceLost || !commandBuffer) {
    return;
  }
  auto cb = downCast<CommandBuffer>(commandBuffer);
  if (!cb->finishForSubmit())
    return;
  VkCommandBufferSubmitInfo command{
      VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
  command.commandBuffer = cb->getNative();
  VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
  submit.commandBufferInfoCount = 1;
  submit.pCommandBufferInfos = &command;

  VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
  VkSemaphoreSubmitInfo signals[2] = {
      {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO},
      {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO}};
  signals[0].semaphore = timeline;
  signals[0].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  signals[0].value = submitted + 1;
  submit.signalSemaphoreInfoCount = 1;
  submit.pSignalSemaphoreInfos = signals;
  const auto index = cb->getSwapchainImageIndex();
  if (cb->usesSwapchain()) {
    wait.semaphore = cb->acquireSemaphore();
    wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT |
                     VK_PIPELINE_STAGE_2_COPY_BIT;
    submit.waitSemaphoreInfoCount = 1;
    submit.pWaitSemaphoreInfos = &wait;
    signals[1].semaphore = renderFinished[index];
    signals[1].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    submit.signalSemaphoreInfoCount = 2;
  }
  VkResult result = vkQueueSubmit2(queue, 1, &submit, VK_NULL_HANDLE);
  if (result != VK_SUCCESS) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: vkQueueSubmit2 failed: %d", result);
    if (result == VK_ERROR_DEVICE_LOST)
      markDeviceLost("Vulkan: vkQueueSubmit2 failed");
    else if (cb->usesSwapchain())
      recreateSwapchain();
    return;
  }
  cb->markSubmitted(++submitted);
  pending.push_back({submitted, cb});
  if (!cb->usesSwapchain())
    return;

  VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  present.swapchainCount = 1;
  present.pSwapchains = &swapchain;
  present.waitSemaphoreCount = 1;
  present.pWaitSemaphores = &renderFinished[index];
  present.pImageIndices = &index;
  result = vkQueuePresentKHR(queue, &present);
  if (result == VK_ERROR_DEVICE_LOST)
    markDeviceLost("Vulkan: vkQueuePresentKHR failed");
  else if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
    recreateSwapchain();
  else if (result != VK_SUCCESS) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Vulkan: vkQueuePresentKHR failed: %d", result);
    recreateSwapchain();
  }
}
} // namespace sinen::gpu::vulkan
