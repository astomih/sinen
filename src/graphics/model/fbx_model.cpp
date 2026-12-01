#include "model_import.hpp"

#define UFBX_IMPLEMENTATION
#include <ufbx.h>

#include <core/logger/log.hpp>

#include <memory>
#include <stdexcept>

namespace sinen::model_import {
namespace {

StringView view(ufbx_string value) {
  return value.length ? StringView(value.data, value.length) : StringView();
}

Mat4 matrix(const ufbx_matrix &m) {
  return Mat4(static_cast<float>(m.m00), static_cast<float>(m.m01),
              static_cast<float>(m.m02), static_cast<float>(m.m03),
              static_cast<float>(m.m10), static_cast<float>(m.m11),
              static_cast<float>(m.m12), static_cast<float>(m.m13),
              static_cast<float>(m.m20), static_cast<float>(m.m21),
              static_cast<float>(m.m22), static_cast<float>(m.m23), 0, 0, 0, 1);
}

Vec3 vector3(ufbx_vec3 v) {
  return Vec3(static_cast<float>(v.x), static_cast<float>(v.y),
              static_cast<float>(v.z));
}

Quat quaternion(ufbx_quat q) {
  return Quat(static_cast<float>(q.x), static_cast<float>(q.y),
              static_cast<float>(q.z), static_cast<float>(q.w));
}

Image texture(const ufbx_material_map &map, StringView path) {
  if (!map.texture)
    return {};
  for (auto *file : map.texture->file_textures) {
    const auto content = file->content.size || !file->video
                             ? file->content
                             : file->video->content;
    if (content.size) {
      const auto key =
          "fbx-image-" +
          indexName(file->has_file ? file->file_index : file->element_id);
      return embeddedImage(key, content.data, content.size);
    }
    auto image = externalImage(path, view(file->relative_filename), true);
    if (!image)
      image = externalImage(path, view(file->filename), true);
    if (!image)
      image = externalImage(path, view(file->absolute_filename), true);
    if (image)
      return image;
  }
  return {};
}

Material readMaterial(const ufbx_material &source, StringView path,
                      const Model::LoadOptions &options) {
  Material result;
  auto &surface = result.surface;
  const auto &pbr = source.pbr;
  const auto &legacy = source.fbx;
  surface.materialName = view(source.name);
  const auto base = vector3(pbr.base_color.value_vec3);
  const float factor = static_cast<float>(pbr.base_factor.value_real);
  result.baseColor = Color(base.x * factor, base.y * factor, base.z * factor,
                           static_cast<float>(pbr.opacity.value_real));
  surface.metallicFactor = static_cast<float>(pbr.metalness.value_real);
  surface.roughnessFactor = static_cast<float>(pbr.roughness.value_real);
  const auto emission = vector3(pbr.emission_color.value_vec3) *
                        static_cast<float>(pbr.emission_factor.value_real);
  surface.emissiveFactor = Color(emission.x, emission.y, emission.z, 1.0f);
  result.textures[0] = texture(pbr.base_color, path);
  if (!result.textures[0])
    result.textures[0] = texture(legacy.diffuse_color, path);
  result.textures[1] = texture(pbr.normal_map, path);
  if (!result.textures[1])
    result.textures[1] = texture(legacy.normal_map, path);
  if (!result.textures[1])
    result.textures[1] = texture(legacy.bump, path);
  if (options.packedSpecular) {
    result.textures[2] = texture(legacy.specular_color, path);
    if (!result.textures[2])
      result.textures[2] = texture(pbr.specular_color, path);
  }
  if (!result.textures[2])
    result.textures[2] = texture(pbr.roughness, path);
  result.textures[3] = texture(pbr.metalness, path);
  result.textures[4] = texture(pbr.emission_color, path);
  result.textures[5] = texture(pbr.ambient_occlusion, path);
  applyMaterialOptions(result, options);
  return result;
}

Node hierarchy(const ufbx_node &source) {
  Node node;
  node.name = indexName(source.typed_id);
  node.transformation = matrix(source.node_to_parent);
  for (const auto *child : source.children)
    node.children.push_back(hierarchy(*child));
  return node;
}

template <typename T, typename Keys, typename Convert>
void readTrack(NodeAnimation::Track<T> &track, const Keys &keys,
               const T &fallback, double start, Convert convert) {
  if (!keys.count) {
    track.values.push_back(fallback);
    return;
  }
  track.values.reserve(keys.count);
  track.times.reserve(keys.count);
  for (const auto &key : keys) {
    track.values.push_back(convert(key.value));
    track.times.push_back(static_cast<float>(key.time - start));
  }
}

void readAnimation(const ufbx_scene &source, Scene &scene) {
  if (!source.anim_stacks.count)
    return;
  ufbx_error error{};
  ufbx_bake_opts options{};
  const auto &stack = *source.anim_stacks[0];
  const std::unique_ptr<ufbx_baked_anim, decltype(&ufbx_free_baked_anim)> clip(
      ufbx_bake_anim(&source, stack.anim, &options, &error),
      ufbx_free_baked_anim);
  if (!clip || !clip->nodes.count)
    return;
  const auto start = clip->playback_time_begin;
  Hashmap<String, NodeAnimation> channels;
  for (const auto &node : clip->nodes) {
    const auto &rest = source.nodes[node.typed_id]->local_transform;
    auto &channel = channels[indexName(node.typed_id)];
    readTrack(channel.position, node.translation_keys,
              vector3(rest.translation), start, vector3);
    readTrack(channel.rotation, node.rotation_keys, quaternion(rest.rotation),
              start, quaternion);
    readTrack(channel.scale, node.scale_keys, vector3(rest.scale), start,
              vector3);
  }
  Node root;
  root.name = "#root";
  root.children.push_back(hierarchy(*source.root_node));
  scene.clips.emplace_back(String(view(stack.name)), SkeletalAnimation{})
      .second.load(root, 1.0f, static_cast<float>(clip->playback_duration),
                   channels);
}

Array<Joint> readJoints(const ufbx_skin_deformer &skin, Scene &scene) {
  Array<Joint> joints;
  joints.reserve(skin.clusters.count);
  for (const auto *cluster : skin.clusters) {
    const auto *node = cluster->bone_node;
    const auto palette =
        scene.clips.empty()
            ? 0
            : registerJoint(scene, view(node->name), indexName(node->typed_id),
                            matrix(cluster->geometry_to_bone));
    joints.push_back({matrix(cluster->geometry_to_world), palette});
  }
  return joints;
}

void readPart(const ufbx_node &node, const ufbx_mesh_part &source,
              const ufbx_skin_deformer *skin, std::span<const Joint> joints,
              const GeometryTransform &world, Scene &scene) {
  if (source.num_triangles == 0 || source.num_triangles > UINT32_MAX / 3)
    return;
  const auto &mesh = *node.mesh;
  Part part;
  const auto *material = source.index < node.materials.count
                             ? node.materials[source.index]
                             : nullptr;
  part.material = material ? material->typed_id
                           : static_cast<UInt32>(scene.materials.size() - 1);
  const auto base = scene.materials[part.material].baseColor;
  auto output = part.mesh.data();
  output->vertices.reserve(source.num_triangles * 3);
  Array<UInt32> triangleCorners(mesh.max_face_triangles * 3);
  for (const auto faceIndex : source.face_indices) {
    const auto face = mesh.faces[faceIndex];
    if (face.num_indices < 3)
      continue;
    const auto count = ufbx_triangulate_face(
        triangleCorners.data(), triangleCorners.size(), &mesh, face);
    for (size_t i = 0; i < static_cast<size_t>(count) * 3; ++i) {
      const auto corner = triangleCorners[i];
      const auto p =
          vector3(ufbx_get_vertex_vec3(&mesh.vertex_position, corner));
      const auto n =
          mesh.vertex_normal.exists
              ? vector3(ufbx_get_vertex_vec3(&mesh.vertex_normal, corner))
              : Vec3(0.0f);
      const auto uv = mesh.vertex_uv.exists
                          ? ufbx_get_vertex_vec2(&mesh.vertex_uv, corner)
                          : ufbx_vec2{};
      const auto c = mesh.vertex_color.exists
                         ? ufbx_get_vertex_vec4(&mesh.vertex_color, corner)
                         : ufbx_vec4{1, 1, 1, 1};
      output->vertices.emplace_back(
          p, n, Vec2(static_cast<float>(uv.x), 1.0f - static_cast<float>(uv.y)),
          Color(base.r * static_cast<float>(c.x),
                base.g * static_cast<float>(c.y),
                base.b * static_cast<float>(c.z),
                base.a * static_cast<float>(c.w)));

      if (skin) {
        SkinnedVertex weights{Vec4(0.0f), Vec4(0.0f)};
        const auto &vertex = skin->vertices[mesh.vertex_indices[corner]];
        for (size_t w = 0; w < vertex.num_weights; ++w) {
          const auto &weight = skin->weights[vertex.weight_begin + w];
          addInfluence(weights, weight.cluster_index,
                       static_cast<float>(weight.weight));
        }
        part.skin.push_back(weights);
      }
    }
  }
  const auto count = output->vertices.size();
  if (!count)
    return;

  output->indices.resize(count);
  const ufbx_vertex_stream streams[] = {
      {output->vertices.data(), count, sizeof(Vertex)},
      {part.skin.data(), part.skin.size(), sizeof(SkinnedVertex)},
  };
  ufbx_error error{};
  const size_t unique = ufbx_generate_indices(
      streams, skin ? 2 : 1, output->indices.data(), count, nullptr, &error);
  if (!unique)
    throw std::runtime_error("Cannot index FBX mesh");
  output->vertices.resize(unique);
  if (skin)
    part.skin.resize(unique);
  if (!mesh.vertex_normal.exists)
    generateNormals(part.mesh);
  placePart(part, world, joints, !scene.clips.empty());
  scene.parts.push_back(std::move(part));
}

} // namespace

bool loadFbx(std::span<const char> bytes, StringView path,
             const Model::LoadOptions &options, Scene &scene) {
  ufbx_load_opts config{};
  config.file_format = UFBX_FILE_FORMAT_FBX;
  config.target_axes = ufbx_axes_right_handed_y_up;
  config.target_unit_meters = 1.0;
  config.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_HELPER_NODES;
  config.generate_missing_normals = true;
  config.node_depth_limit = 512;
  ufbx_error error{};
  const std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)> source(
      ufbx_load_memory(bytes.data(), bytes.size(), &config, &error),
      ufbx_free_scene);
  if (!source) {
    char message[512];
    ufbx_format_error(message, sizeof(message), &error);
    Log::error("Cannot read FBX {}: {}", path, message);
    return false;
  }

  if (!options.staticScene) {
    size_t jointCount = 0;
    for (const auto *mesh : source->meshes)
      if (mesh->skin_deformers.count)
        jointCount += mesh->skin_deformers[0]->clusters.count;
    if (jointCount && jointCount < Model::shaderBoneCapacity)
      readAnimation(*source, scene);
    else if (jointCount >= Model::shaderBoneCapacity)
      Log::warn("The model {} has {} joint bindings and will use its rest pose",
                path, jointCount);
  }

  for (const auto *material : source->materials)
    scene.materials.push_back(readMaterial(*material, path, options));
  auto &fallback = scene.materials.emplace_back();
  fallback.surface.metallicFactor = 0.0f;
  fallback.surface.emissiveFactor = Color(0, 0, 0, 1);
  applyMaterialOptions(fallback, options);

  Array<Array<Joint>> skins(source->meshes.count);
  for (const auto *mesh : source->meshes)
    if (mesh->skin_deformers.count)
      skins[mesh->typed_id] = readJoints(*mesh->skin_deformers[0], scene);

  for (const auto *node : source->nodes) {
    if (!node->mesh)
      continue;
    const auto &mesh = *node->mesh;
    const auto &joints = skins[mesh.typed_id];
    const auto *skin = joints.empty() ? nullptr : mesh.skin_deformers[0];
    const GeometryTransform world(matrix(node->geometry_to_world));
    for (const auto &part : mesh.material_parts)
      readPart(*node, part, skin, joints, world, scene);
  }
  return !scene.parts.empty();
}

} // namespace sinen::model_import
