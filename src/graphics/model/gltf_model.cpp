#include "model_import.hpp"

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#include <meshoptimizer.h>
#include <nlohmann/json.hpp>
#define USE_VRMC_VRM_0_0
#define USE_VRMC_VRM_1_0
#include <VRMC/VRM.h>

#include <core/logger/log.hpp>
#include <platform/io/asset_reader.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>

namespace sinen::model_import {
namespace {

using Gltf = std::unique_ptr<cgltf_data, decltype(&cgltf_free)>;

cgltf_result readBuffer(const cgltf_memory_options *memory,
                        const cgltf_file_options *, const char *path,
                        cgltf_size *size, void **data) {
  const auto bytes = AssetReader::readAsString(path);
  if (bytes.empty() || bytes.size() < *size)
    return cgltf_result_io_error;
  *data = memory->alloc_func(memory->user_data, *size);
  if (!*data)
    return cgltf_result_out_of_memory;
  std::memcpy(*data, bytes.data(), *size);
  return cgltf_result_success;
}

void releaseBuffer(const cgltf_memory_options *memory,
                   const cgltf_file_options *, void *data) {
  memory->free_func(memory->user_data, data);
}

bool decodeMeshopt(cgltf_data &data) {
  for (auto &view : std::span(data.buffer_views, data.buffer_views_count)) {
    if (!view.has_meshopt_compression)
      continue;
    const auto &mc = view.meshopt_compression;
    if (!mc.buffer->data || !mc.stride || mc.count > SIZE_MAX / mc.stride)
      return false;
    auto *dst =
        data.memory.alloc_func(data.memory.user_data, mc.count * mc.stride);
    if (!dst)
      return false;
    view.data = dst;
    const auto *src =
        static_cast<const unsigned char *>(mc.buffer->data) + mc.offset;
    int result = -1;
    switch (mc.mode) {
    case cgltf_meshopt_compression_mode_attributes:
      result =
          meshopt_decodeVertexBuffer(dst, mc.count, mc.stride, src, mc.size);
      break;
    case cgltf_meshopt_compression_mode_triangles:
      result =
          meshopt_decodeIndexBuffer(dst, mc.count, mc.stride, src, mc.size);
      break;
    case cgltf_meshopt_compression_mode_indices:
      result =
          meshopt_decodeIndexSequence(dst, mc.count, mc.stride, src, mc.size);
      break;
    default:
      break;
    }
    if (result != 0)
      return false;
    switch (mc.filter) {
    case cgltf_meshopt_compression_filter_octahedral:
      meshopt_decodeFilterOct(dst, mc.count, mc.stride);
      break;
    case cgltf_meshopt_compression_filter_quaternion:
      meshopt_decodeFilterQuat(dst, mc.count, mc.stride);
      break;
    case cgltf_meshopt_compression_filter_exponential:
      meshopt_decodeFilterExp(dst, mc.count, mc.stride);
      break;
    default:
      break;
    }
  }
  return true;
}

Gltf openGltf(std::span<const char> bytes, StringView path) {
  cgltf_options options{};
  options.file.read = readBuffer;
  options.file.release = releaseBuffer;
  cgltf_data *raw = nullptr;
  if (bytes.size() >= 3 && StringView(bytes.data(), 3) == "\xef\xbb\xbf")
    bytes = bytes.subspan(3);
  auto result = cgltf_parse(&options, bytes.data(), bytes.size(), &raw);
  Gltf data(raw, cgltf_free);
  const String sourcePath(path);
  if (result == cgltf_result_success) {
    for (const auto &buffer : std::span(data->buffers, data->buffers_count)) {
      const StringView uri = buffer.uri ? buffer.uri : "";
      if (!uri.starts_with("data:") &&
          (uri.starts_with('/') || uri.starts_with('\\') ||
           uri.find(':') != StringView::npos)) {
        Log::error("Unsupported glTF buffer URI: {}", uri);
        return Gltf(nullptr, cgltf_free);
      }
    }
    // The file callback needs the allocator defaults selected by cgltf_parse.
    options.memory = data->memory;
    result = cgltf_load_buffers(&options, raw,
                                path.empty() ? nullptr : sourcePath.c_str());
  }
  if (result == cgltf_result_success)
    result = cgltf_validate(raw);
  if (result != cgltf_result_success || !decodeMeshopt(*data)) {
    Log::error("Cannot read glTF {} (cgltf status {})", path,
               static_cast<int>(result));
    return Gltf(nullptr, cgltf_free);
  }
  return data;
}

Mat4 matrix(const float *value) { return Mat4::transpose(Mat4(value)); }

Mat4 nodeMatrix(const cgltf_node &node, bool world) {
  float value[16];
  if (world)
    cgltf_node_transform_world(&node, value);
  else
    cgltf_node_transform_local(&node, value);
  return matrix(value);
}

String nodeKey(const cgltf_data &data, const cgltf_node *node) {
  return indexName(cgltf_node_index(&data, node));
}

Vec3 vector3(const float *v) { return Vec3(v[0], v[1], v[2]); }
Quat quaternion(const float *v) { return Quat(v[0], v[1], v[2], v[3]); }

Array<float> unpack(const cgltf_accessor *accessor, size_t components) {
  if (!accessor)
    return {};
  if (cgltf_num_components(accessor->type) != components ||
      accessor->count > SIZE_MAX / components)
    throw std::runtime_error("Invalid glTF accessor layout");
  Array<float> data(accessor->count * components);
  if (!data.empty() && cgltf_accessor_unpack_floats(accessor, data.data(),
                                                    data.size()) != data.size())
    throw std::runtime_error("Cannot read glTF accessor");
  return data;
}

Array<UInt32> readIndices(const cgltf_accessor *accessor, size_t vertexCount) {
  Array<UInt32> indices(accessor ? accessor->count : vertexCount);
  if (!accessor) {
    for (size_t i = 0; i < indices.size(); ++i)
      indices[i] = static_cast<UInt32>(i);
    return indices;
  }
  cgltf_accessor dense = *accessor;
  dense.is_sparse = false;
  if (dense.buffer_view &&
      cgltf_accessor_unpack_indices(&dense, indices.data(), sizeof(UInt32),
                                    indices.size()) != indices.size())
    throw std::runtime_error("Cannot read glTF indices");
  if (accessor->is_sparse) {
    const auto &sparse = accessor->sparse;
    cgltf_accessor locations{};
    locations.type = cgltf_type_scalar;
    locations.component_type = sparse.indices_component_type;
    locations.offset = sparse.indices_byte_offset;
    locations.buffer_view = sparse.indices_buffer_view;
    locations.stride = cgltf_component_size(locations.component_type);
    cgltf_accessor values = dense;
    values.offset = sparse.values_byte_offset;
    values.buffer_view = sparse.values_buffer_view;
    values.stride = cgltf_component_size(values.component_type);
    for (size_t i = 0; i < sparse.count; ++i) {
      const auto index = cgltf_accessor_read_index(&locations, i);
      if (index >= indices.size())
        throw std::runtime_error("glTF sparse index is out of range");
      indices[index] =
          static_cast<UInt32>(cgltf_accessor_read_index(&values, i));
    }
  }
  if (std::any_of(indices.begin(), indices.end(),
                  [vertexCount](UInt32 index) { return index >= vertexCount; }))
    throw std::runtime_error("glTF index is out of range");
  return indices;
}

Array<UInt32> triangulate(cgltf_primitive_type mode, Array<UInt32> indices) {
  if (mode == cgltf_primitive_type_triangles)
    return indices;
  Array<UInt32> triangles;
  for (size_t i = 2; i < indices.size(); ++i) {
    if (mode == cgltf_primitive_type_triangle_fan) {
      triangles.insert(triangles.end(),
                       {indices[0], indices[i - 1], indices[i]});
    } else if (mode == cgltf_primitive_type_triangle_strip) {
      triangles.insert(triangles.end(), {indices[i - 2 + (i % 2)],
                                         indices[i - 1 - (i % 2)], indices[i]});
    }
  }
  return triangles;
}

Image texture(const cgltf_data &data, const cgltf_texture_view &view,
              StringView path) {
  if (!view.texture)
    return {};
  const auto *image = view.texture->image;
  if (!image && view.texture->has_basisu)
    image = view.texture->basisu_image;
  if (!image)
    return {};
  const auto key = "gltf-image-" + indexName(cgltf_image_index(&data, image));
  if (image->buffer_view)
    return embeddedImage(key, cgltf_buffer_view_data(image->buffer_view),
                         image->buffer_view->size);
  if (!image->uri)
    return {};

  const StringView uri(image->uri);
  if (!uri.starts_with("data:")) {
    String decoded(uri);
    decoded.resize(cgltf_decode_uri(decoded.data()));
    return externalImage(path, decoded, false);
  }
  const auto separator = uri.find(',');
  if (separator == StringView::npos ||
      !uri.substr(0, separator).ends_with(";base64"))
    return {};
  auto encoded = uri.substr(separator + 1);
  encoded.remove_suffix(encoded.ends_with("==")  ? 2
                        : encoded.ends_with('=') ? 1
                                                 : 0);
  if (encoded.empty() || encoded.size() % 4 == 1)
    return {};
  const size_t size = encoded.size() / 4 * 3 + encoded.size() % 4 * 3 / 4;
  const cgltf_options options{};
  void *bytes = nullptr;
  if (cgltf_load_buffer_base64(&options, size, encoded.data(), &bytes) !=
      cgltf_result_success)
    return {};
  const std::unique_ptr<void, decltype(&std::free)> memory(bytes, std::free);
  return embeddedImage(key, memory.get(), size);
}

Material readMaterial(const cgltf_data &data, const cgltf_material &source,
                      StringView path, const Model::LoadOptions &options) {
  Material result;
  auto &surface = result.surface;
  const auto &pbr = source.pbr_metallic_roughness;
  const auto &specular = source.pbr_specular_glossiness;
  const bool useSpecular =
      source.has_pbr_specular_glossiness && !source.has_pbr_metallic_roughness;
  const auto *base =
      useSpecular ? specular.diffuse_factor : pbr.base_color_factor;
  result.baseColor = Color(base[0], base[1], base[2], base[3]);
  surface.materialName = source.name ? source.name : "";
  surface.metallicFactor = useSpecular ? 0.0f : pbr.metallic_factor;
  surface.roughnessFactor =
      useSpecular ? 1.0f - specular.glossiness_factor : pbr.roughness_factor;
  const float emission = source.has_emissive_strength
                             ? source.emissive_strength.emissive_strength
                             : 1.0f;
  surface.emissiveFactor = Color(source.emissive_factor[0] * emission,
                                 source.emissive_factor[1] * emission,
                                 source.emissive_factor[2] * emission, 1.0f);
  if (source.alpha_mode == cgltf_alpha_mode_mask)
    surface.alphaCutoff = source.alpha_cutoff;
  result.textures[0] = texture(
      data, useSpecular ? specular.diffuse_texture : pbr.base_color_texture,
      path);
  result.textures[1] = texture(data, source.normal_texture, path);
  if (options.packedSpecular) {
    result.textures[2] =
        texture(data, specular.specular_glossiness_texture, path);
    if (!result.textures[2] && source.has_specular)
      result.textures[2] =
          texture(data, source.specular.specular_texture, path);
  }
  const auto orm = texture(data, pbr.metallic_roughness_texture, path);
  if (!result.textures[2])
    result.textures[2] = orm;
  result.textures[3] = orm;
  result.textures[4] = texture(data, source.emissive_texture, path);
  result.textures[5] = texture(data, source.occlusion_texture, path);
  applyMaterialOptions(result, options);
  return result;
}

using NodesByName = Hashmap<String, const cgltf_node *>;

void readVrm(const cgltf_data &data, Scene &scene, NodesByName &names) {
  for (const auto &extension :
       std::span(data.data_extensions, data.data_extensions_count)) {
    const StringView name(extension.name);
    if (name != "VRM" && name != "VRMC_vrm")
      continue;
    scene.vrm = true;
    try {
      const auto json = nlohmann::json::parse(extension.data);
      if (const auto human = json.find("humanoid"); human != json.end()) {
        if (const auto bones = human->find("humanBones");
            bones != human->end()) {
          if (name == "VRM") {
            for (const auto &bone : *bones) {
              const auto value = bone.get<VRMC_VRM_0_0::HumanoidBone>();
              if (value.node < data.nodes_count)
                names.try_emplace(String(bone.at("bone").get<std::string>()),
                                  &data.nodes[value.node]);
            }
          } else {
            for (const auto &[key, bone] : bones->items()) {
              const auto value = bone.get<VRMC_VRM_1_0::HumanBone>();
              if (value.node < data.nodes_count)
                names.try_emplace(String(key), &data.nodes[value.node]);
            }
          }
        }
      }
    } catch (const nlohmann::json::exception &error) {
      Log::warn("Cannot read VRM humanoid: {}", error.what());
    } catch (const std::runtime_error &error) {
      Log::warn("Cannot read VRM humanoid: {}", error.what());
    }
    return;
  }
}

Node hierarchy(const cgltf_data &data, const cgltf_node &source, size_t depth) {
  if (depth >= 512)
    throw std::runtime_error("glTF node hierarchy is too deep");
  Node node;
  node.name = nodeKey(data, &source);
  node.transformation = nodeMatrix(source, false);
  for (auto *child : std::span(source.children, source.children_count))
    node.children.push_back(hierarchy(data, *child, depth + 1));
  return node;
}

template <typename T, typename Convert>
void readTrack(NodeAnimation::Track<T> &track,
               const cgltf_animation_sampler &source, size_t components,
               Convert convert) {
  auto times = unpack(source.input, 1);
  const auto values = unpack(source.output, components);
  if (times.empty() || !std::ranges::is_sorted(times) ||
      !std::ranges::all_of(times,
                           [](float time) { return std::isfinite(time); }))
    return;
  const bool cubic =
      source.interpolation == cgltf_interpolation_type_cubic_spline;
  if (values.size() / components != times.size() * (cubic ? 3 : 1))
    return;
  track.values.clear();
  track.times = std::move(times);
  if (source.interpolation == cgltf_interpolation_type_step)
    track.interpolation = NodeAnimation::Interpolation::Step;
  if (cubic)
    track.interpolation = NodeAnimation::Interpolation::Cubic;
  for (size_t i = 0; i < track.times.size(); ++i) {
    const auto *sample = values.data() + i * components * (cubic ? 3 : 1);
    track.values.push_back(convert(sample + (cubic ? components : 0)));
    if (cubic) {
      const auto *out = sample + components * 2;
      track.inTangents.emplace_back(sample[0], sample[1], sample[2],
                                    components == 4 ? sample[3] : 0.0f);
      track.outTangents.emplace_back(out[0], out[1], out[2],
                                     components == 4 ? out[3] : 0.0f);
    }
  }
}

void readClips(const cgltf_data &target, const cgltf_data &source,
               const NodesByName &targetNames, Scene &scene) {
  if (!source.animations_count)
    return;
  Node root;
  root.name = "#root";
  for (const auto &node : std::span(target.nodes, target.nodes_count))
    if (!node.parent)
      root.children.push_back(hierarchy(target, node, 0));

  const bool retarget = &source != &target;
  for (const auto &clip :
       std::span(source.animations, source.animations_count)) {
    if (retarget && (!clip.name || !*clip.name))
      continue;
    Hashmap<String, NodeAnimation> channels;
    float duration = 0.0f;
    for (const auto &sourceChannel :
         std::span(clip.channels, clip.channels_count)) {
      const auto *node = sourceChannel.target_node;
      if (!node ||
          sourceChannel.target_path == cgltf_animation_path_type_weights)
        continue;
      if (retarget) {
        const auto found =
            targetNames.find(String(node->name ? node->name : ""));
        if (found == targetNames.end())
          continue;
        node = found->second;
      }
      const auto [entry, inserted] =
          channels.try_emplace(nodeKey(target, node));
      auto &channel = entry->second;
      if (inserted) {
        channel.position.values.push_back(vector3(node->translation));
        channel.rotation.values.push_back(quaternion(node->rotation));
        channel.scale.values.push_back(vector3(node->scale));
      }
      const auto &sampler = *sourceChannel.sampler;
      const Array<float> *times = nullptr;
      switch (sourceChannel.target_path) {
      case cgltf_animation_path_type_translation:
        readTrack(channel.position, sampler, 3, vector3);
        times = &channel.position.times;
        break;
      case cgltf_animation_path_type_rotation:
        readTrack(channel.rotation, sampler, 4, quaternion);
        times = &channel.rotation.times;
        break;
      case cgltf_animation_path_type_scale:
        readTrack(channel.scale, sampler, 3, vector3);
        times = &channel.scale.times;
        break;
      default:
        break;
      }
      if (times && !times->empty())
        duration = std::max(duration, times->back());
    }
    if (channels.empty())
      continue;
    auto &animation =
        scene.clips
            .emplace_back(clip.name ? clip.name : "", SkeletalAnimation{})
            .second;
    animation.load(root, 1.0f, duration, channels);
    if (!scene.vrm)
      break;
  }
}

void readWeights(const cgltf_primitive &primitive, size_t jointCount,
                 Part &part) {
  const auto count = part.mesh.data()->vertices.size();
  part.skin.resize(count, SkinnedVertex{Vec4(0.0f), Vec4(0.0f)});
  for (const auto &attribute :
       std::span(primitive.attributes, primitive.attributes_count)) {
    if (attribute.type != cgltf_attribute_type_joints)
      continue;
    const auto *weights = cgltf_find_accessor(
        &primitive, cgltf_attribute_type_weights, attribute.index);
    if (!weights)
      continue;
    const auto joints = unpack(attribute.data, 4);
    const auto values = unpack(weights, 4);
    if (joints.size() / 4 != count || values.size() / 4 != count)
      throw std::runtime_error(
          "glTF skin weights do not match the vertex count");
    for (size_t v = 0; v < count; ++v) {
      for (size_t c = 0; c < 4; ++c) {
        const float joint = joints[4 * v + c];
        if (joint >= 0.0f && joint < jointCount)
          addInfluence(part.skin[v], static_cast<UInt32>(joint),
                       values[4 * v + c]);
      }
    }
  }
}

void readPrimitive(const cgltf_data &data, const cgltf_primitive &source,
                   const GeometryTransform &world,
                   std::span<const Joint> joints, Scene &scene) {
  if (source.type != cgltf_primitive_type_triangles &&
      source.type != cgltf_primitive_type_triangle_strip &&
      source.type != cgltf_primitive_type_triangle_fan)
    return;
  const auto *positions =
      cgltf_find_accessor(&source, cgltf_attribute_type_position, 0);
  if (!positions || !positions->count || positions->count > UINT32_MAX)
    return;
  Part part;
  part.material =
      source.material
          ? static_cast<UInt32>(cgltf_material_index(&data, source.material))
          : static_cast<UInt32>(data.materials_count);
  auto mesh = part.mesh.data();
  mesh->indices =
      triangulate(source.type, readIndices(source.indices, positions->count));
  if (mesh->indices.empty() || mesh->indices.size() % 3 != 0)
    return;
  const auto values = unpack(positions, 3);
  const auto normals =
      unpack(cgltf_find_accessor(&source, cgltf_attribute_type_normal, 0), 3);
  const auto uv =
      unpack(cgltf_find_accessor(&source, cgltf_attribute_type_texcoord, 0), 2);
  const auto *colors =
      cgltf_find_accessor(&source, cgltf_attribute_type_color, 0);
  const auto colorSize = colors ? cgltf_num_components(colors->type) : 4;
  if (colorSize != 3 && colorSize != 4)
    throw std::runtime_error("Invalid glTF vertex color");
  const auto rgba = unpack(colors, colorSize);
  if ((!normals.empty() && normals.size() / 3 != positions->count) ||
      (!uv.empty() && uv.size() / 2 != positions->count) ||
      (!rgba.empty() && rgba.size() / colorSize != positions->count))
    throw std::runtime_error("glTF vertex attributes have different lengths");
  const auto base = scene.materials[part.material].baseColor;
  mesh->vertices.reserve(positions->count);
  for (size_t i = 0; i < positions->count; ++i) {
    const auto *color = rgba.empty() ? nullptr : &rgba[i * colorSize];
    mesh->vertices.emplace_back(
        vector3(&values[3 * i]),
        normals.empty() ? Vec3(0.0f) : vector3(&normals[3 * i]),
        uv.empty() ? Vec2(0.0f, 1.0f) : Vec2(uv[2 * i], uv[2 * i + 1]),
        color ? Color(base.r * color[0], base.g * color[1], base.b * color[2],
                      base.a * (colorSize == 4 ? color[3] : 1.0f))
              : base);
  }
  if (normals.empty())
    generateNormals(part.mesh);
  if (!joints.empty())
    readWeights(source, joints.size(), part);
  placePart(part, world, joints, !scene.clips.empty());
  scene.parts.push_back(std::move(part));
}

} // namespace

bool loadGltf(std::span<const char> bytes, StringView path,
              const Model::LoadOptions &options, Scene &scene) {
  const auto data = openGltf(bytes, path);
  if (!data)
    return false;

  NodesByName names;
  for (const auto &node : std::span(data->nodes, data->nodes_count))
    if (node.name && *node.name)
      names.try_emplace(String(node.name), &node);
  readVrm(*data, scene, names);

  if (!options.staticScene) {
    if (scene.vrm && !options.animationPath.empty()) {
      const auto animated = AssetReader::readAsString(options.animationPath);
      if (!animated.empty()) {
        const auto clips = openGltf(std::span(animated.data(), animated.size()),
                                    options.animationPath);
        if (clips)
          readClips(*data, *clips, names, scene);
      }
      if (scene.clips.empty())
        Log::warn("No VRM animation clips in {} match {}",
                  options.animationPath, path);
    } else {
      readClips(*data, *data, names, scene);
    }
  }

  Array<const cgltf_node *> nodes;
  if (const auto *active = data->scene          ? data->scene
                           : data->scenes_count ? data->scenes
                                                : nullptr) {
    for (auto *root : std::span(active->nodes, active->nodes_count))
      nodes.push_back(root);
  } else {
    for (const auto &node : std::span(data->nodes, data->nodes_count))
      if (!node.parent)
        nodes.push_back(&node);
  }

  Array<bool> visited(data->nodes_count, false);
  Array<bool> usedSkins(data->skins_count, false);
  size_t jointCount = 0;
  for (size_t i = 0; i < nodes.size(); ++i) {
    const auto *node = nodes[i];
    const auto id = cgltf_node_index(data.get(), node);
    if (visited[id])
      continue;
    visited[id] = true;
    for (auto *child : std::span(node->children, node->children_count))
      nodes.push_back(child);
    if (node->mesh && node->skin) {
      const auto skin = cgltf_skin_index(data.get(), node->skin);
      if (!usedSkins[skin])
        jointCount += node->skin->joints_count;
      usedSkins[skin] = true;
    }
  }
  if (!scene.clips.empty() && jointCount >= Model::shaderBoneCapacity) {
    Log::warn("The model {} has {} joint bindings and will use its rest pose",
              path, jointCount);
    scene.clips.clear();
  }

  Array<Array<Joint>> skins(data->skins_count);
  for (size_t i = 0; i < skins.size(); ++i) {
    if (!usedSkins[i])
      continue;
    const auto &skin = data->skins[i];
    const auto matrices = unpack(skin.inverse_bind_matrices, 16);
    if (!matrices.empty() && matrices.size() / 16 != skin.joints_count)
      throw std::runtime_error(
          "glTF inverse bind matrices do not match the joints");
    for (size_t j = 0; j < skin.joints_count; ++j) {
      const auto *node = skin.joints[j];
      const auto bind =
          matrices.empty() ? Mat4::identity() : matrix(&matrices[16 * j]);
      const auto palette =
          scene.clips.empty()
              ? 0
              : registerJoint(scene, node->name ? node->name : "",
                              nodeKey(*data, node), bind);
      skins[i].push_back({nodeMatrix(*node, true) * bind, palette});
    }
  }

  for (const auto &source : std::span(data->materials, data->materials_count))
    scene.materials.push_back(readMaterial(*data, source, path, options));
  auto &fallback = scene.materials.emplace_back();
  fallback.surface.emissiveFactor = Color(0, 0, 0, 1);
  applyMaterialOptions(fallback, options);

  for (const auto &node : std::span(data->nodes, data->nodes_count)) {
    if (!node.mesh || !visited[cgltf_node_index(data.get(), &node)])
      continue;
    const GeometryTransform world(nodeMatrix(node, true));
    const auto joints =
        node.skin ? std::span<const Joint>(
                        skins[cgltf_skin_index(data.get(), node.skin)])
                  : std::span<const Joint>();
    for (const auto &primitive :
         std::span(node.mesh->primitives, node.mesh->primitives_count))
      readPrimitive(*data, primitive, world, joints, scene);
  }
  return !scene.parts.empty();
}

} // namespace sinen::model_import
