#include "backend/vulkan/vulkan_backend.hpp"

#include <gpu/gpu.hpp>
#include <gpu/renderdoc.hpp>

namespace sinen::gpu {
Ptr<Backend> RHI::createBackend(Allocator *allocator,
                                const GPUBackendAPI &api) {
  if (api != GPUBackendAPI::Vulkan) {
    return nullptr;
  }
  RenderDoc::initialize();
  return makePtr<vulkan::Backend>(allocator);
}
} // namespace sinen::gpu
