#include <gpu/shader/shader.hpp>
#include <graphics/graphics.hpp>
#include <platform/io/asset_reader.hpp>

#include <core/allocator/global_allocator.hpp>
#include <core/logger/log.hpp>
#include <core/thread/future_poll.hpp>
#include <core/thread/global_thread_pool.hpp>
#include <core/thread/load_context.hpp>

#include "shader_compiler_service.hpp"
#include "spirv_shader.hpp"

#include <algorithm>
#include <cstring>
#include <future>

namespace sinen {
namespace {

struct AsyncShader {
  std::future<void> future;
  String debugName;
  Array<char> code;
  std::optional<SpirvShaderInfo> info;
};

bool findSlot(const Array<Shader::ResourceBinding> &bindings, StringView name,
              uint32_t &slot) {
  const auto binding =
      std::ranges::find(bindings, name, &Shader::ResourceBinding::name);
  if (binding == bindings.end())
    return false;
  slot = binding->slot;
  return true;
}

} // namespace

struct Shader::Data {
  Ptr<gpu::Shader> shader;
  Array<char> code;
  SpirvShaderInfo info;
  ShaderStage stage = ShaderStage::Vertex;
};

Shader::Shader() : data(makePtr<Data>(GlobalAllocator::get())) {}

Shader::Shader(const Ptr<gpu::Shader> &raw) : Shader() {
  data->shader = raw;
  if (raw) {
    const auto &info = raw->getCreateInfo();
    data->stage = info.stage;
    data->info.format = info.format;
    data->info.numSamplers = info.numSamplers;
    data->info.numStorageBuffers = info.numStorageBuffers;
    data->info.numStorageTextures = info.numStorageTextures;
    data->info.numUniformBuffers = info.numUniformBuffers;
  }
}

void Shader::createModule(Data &data, Array<char> code, SpirvShaderInfo info) {
  auto device = Graphics::getDevice();
  if (!device)
    return;
  gpu::Shader::CreateInfo createInfo{
      .allocator = GlobalAllocator::get(),
      .size = code.size(),
      .data = code.data(),
      .entrypoint = "main",
      .format = info.format,
      .stage = data.stage,
      .numSamplers = info.numSamplers,
      .numStorageBuffers = info.numStorageBuffers,
      .numStorageTextures = info.numStorageTextures,
      .numUniformBuffers = info.numUniformBuffers,
  };
  data.shader = device->createShader(createInfo);
  if (data.shader) {
    data.code = std::move(code);
    data.info = std::move(info);
  }
}

Shader Shader::fromSpirv(StringView code, ShaderStage stage) {
  Shader shader;
  shader.data->stage = stage;
  std::string error;
  auto info = reflectSpirv(code, stage, error);
  if (info)
    createModule(*shader.data, Array<char>(code.begin(), code.end()),
                 std::move(*info));
  else
    Log::error("Shader::fromSpirv failed: {}", error);
  return shader;
}

void Shader::loadAsync(String debugName, ShaderStage stage,
                       std::function<Array<char>()> readCode) {
  data = makePtr<Data>(GlobalAllocator::get());
  data->stage = stage;
  const Ref<Data> target(data);

  auto job = makePtr<AsyncShader>(GlobalAllocator::get());
  job->debugName = std::move(debugName);
  const TaskGroup group = LoadContext::current();
  group.add();
  job->future =
      globalThreadPool().submit([job, stage, readCode = std::move(readCode)] {
        job->code = readCode();
        if (job->code.empty())
          return;
        std::string error;
        job->info = reflectSpirv(StringView(job->code.data(), job->code.size()),
                                 stage, error);
        if (!job->info)
          Log::error("{} failed: {}", job->debugName, error);
      });
  scheduleFuturePoll(
      job, group,
      [](std::function<void()> f) { Graphics::addPreDrawFunc(std::move(f)); },
      [target, job] {
        if (auto data = target.lock(); data && job->info)
          createModule(*data, std::move(job->code), std::move(*job->info));
      });
}

void Shader::load(StringView path, ShaderStage stage) {
  loadAsync("Shader::load(" + String(path) + ")", stage, [path = String(path)] {
    const auto code = AssetReader::readAsString(path);
    return Array<char>(code.begin(), code.end());
  });
}

void Shader::compileAndLoad(StringView path, ShaderStage stage) {
  compileAndLoad(path, stage, ShaderFormat::SPIRV);
}

void Shader::compileAndLoad(StringView path, ShaderStage stage,
                            ShaderFormat format) {
  loadAsync("Shader::compileAndLoad(" + String(path) + ")", stage,
            [path = String(path), stage, format] {
              const auto source = AssetReader::readAsString(path);
              const auto modulePath = AssetReader::getLoadPath(path);
              const auto dot = path.find_last_of('.');
              const auto moduleName = StringView(path).substr(0, dot);
              CompiledShader compiled;
              std::string error;
              if (!compileShaderSource(moduleName, modulePath, source, stage,
                                       format, compiled, error)) {
                Log::error("Shader::compileAndLoad({}) failed: {}", path,
                           error);
                return Array<char>();
              }
              return std::move(compiled.code);
            });
}

bool Shader::isReady() const { return data && data->shader; }
Ptr<gpu::Shader> Shader::getRaw() { return data->shader; }
ShaderFormat Shader::getFormat() const { return data->info.format; }
ShaderStage Shader::getStage() const { return data->stage; }
uint32_t Shader::getNumSamplers() const { return data->info.numSamplers; }
uint32_t Shader::getNumStorageBuffers() const {
  return data->info.numStorageBuffers;
}
uint32_t Shader::getNumStorageTextures() const {
  return data->info.numStorageTextures;
}
uint32_t Shader::getNumUniformBuffers() const {
  return data->info.numUniformBuffers;
}

const Array<Shader::ResourceBinding> &Shader::getUniformBufferBindings() const {
  return data->info.uniformBuffers;
}

const Array<Shader::ResourceBinding> &Shader::getTextureBindings() const {
  return data->info.textures;
}

bool Shader::findUniformBufferSlot(StringView name, uint32_t &slot) const {
  return findSlot(getUniformBufferBindings(), name, slot);
}

bool Shader::findTextureSlot(StringView name, uint32_t &slot) const {
  return findSlot(getTextureBindings(), name, slot);
}

Buffer Shader::getCode() const {
  if (data->code.empty())
    return Buffer(BufferType::Binary, Ptr<void>(), 0);
  auto buffer = makeBuffer(data->code.size(), BufferType::Binary);
  std::memcpy(buffer.data(), data->code.data(), data->code.size());
  return buffer;
}

} // namespace sinen
