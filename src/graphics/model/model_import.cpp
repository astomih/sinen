#include "model_import.hpp"

#include <platform/io/asset_reader.hpp>

#include <algorithm>
#include <cmath>

namespace sinen::model_import {
namespace {
Vec3 normalizedOr(const Vec3 &value, const Vec3 &fallback) {
  return value.lengthSqrt() > 1e-16f ? Vec3::normalize(value) : fallback;
}
} // namespace

GeometryTransform::GeometryTransform(const Mat4 &matrix) : matrix(matrix) {
  const Vec3 x(matrix[0][0], matrix[1][0], matrix[2][0]);
  const Vec3 y(matrix[0][1], matrix[1][1], matrix[2][1]);
  const Vec3 z(matrix[0][2], matrix[1][2], matrix[2][2]);
  cofactorX = Vec3::cross(y, z);
  cofactorY = Vec3::cross(z, x);
  cofactorZ = Vec3::cross(x, y);
  determinant = Vec3::dot(x, cofactorX);
}

Vec3 GeometryTransform::point(const Vec3 &p) const {
  return Vec3(matrix[0][0] * p.x + matrix[0][1] * p.y + matrix[0][2] * p.z +
                  matrix[0][3],
              matrix[1][0] * p.x + matrix[1][1] * p.y + matrix[1][2] * p.z +
                  matrix[1][3],
              matrix[2][0] * p.x + matrix[2][1] * p.y + matrix[2][2] * p.z +
                  matrix[2][3]);
}

Vec3 GeometryTransform::normal(const Vec3 &n) const {
  if (std::abs(determinant) < 1e-12f)
    return n;
  return (cofactorX * n.x + cofactorY * n.y + cofactorZ * n.z) *
         (1.0f / determinant);
}

String indexName(size_t index) { return String(std::to_string(index)); }

Image embeddedImage(String key, const void *data, size_t size) {
  if (!data || size == 0)
    return {};
  const auto *begin = static_cast<const char *>(data);
  return {std::move(key), {}, Array<char>(begin, begin + size)};
}

Image externalImage(StringView modelPath, StringView reference,
                    bool searchFbx) {
  if (reference.empty() || reference.find('\0') != StringView::npos)
    return {};
  String relative(reference);
  std::replace(relative.begin(), relative.end(), '\\', '/');
  const auto slash = modelPath.find_last_of("/\\");
  const String directory = slash == StringView::npos
                               ? String()
                               : String(modelPath.substr(0, slash + 1));
  if (relative.front() != '/' && relative.find(':') == String::npos) {
    const auto path = directory + relative;
    if (AssetReader::exists(path))
      return {path, path, {}};
  }
  if (searchFbx) {
    const auto found = relative.find_last_of('/');
    const auto basename =
        found == String::npos ? relative : relative.substr(found + 1);
    for (const auto folder : {"", "Textures/", "textures/"}) {
      const auto path = directory + folder + basename;
      if (!basename.empty() && AssetReader::exists(path))
        return {path, path, {}};
    }
  }
  return {};
}

void applyMaterialOptions(Material &material,
                          const Model::LoadOptions &options) {
  auto &surface = material.surface;
  surface.normalY = options.flipNormalY ? -1.0f : 1.0f;
  surface.autoAlphaMask = options.packedSpecular;
  if (options.packedSpecular) {
    surface.metallicFactor = surface.roughnessFactor = 1.0f;
    material.textures[5] = material.textures[2];
    if (material.textures[4])
      surface.emissiveFactor = Color(1.0f);
  }
}

UInt32 registerJoint(Scene &scene, StringView name, String nodeName,
                     const Mat4 &inverseBind) {
  const auto index = static_cast<UInt32>(scene.bones.size());
  String key(name);
  while (key.empty() || scene.bones.contains(key))
    key += "#" + indexName(index);
  scene.bones.emplace(
      std::move(key),
      Model::BoneInfo{inverseBind, {}, index, std::move(nodeName)});
  return index;
}

void addInfluence(SkinnedVertex &vertex, UInt32 joint, float weight) {
  if (!std::isfinite(weight) || weight <= 0.0f)
    return;
  size_t slot = 0;
  for (size_t i = 1; i < 4; ++i)
    if (vertex.boneWeights[i] < vertex.boneWeights[slot])
      slot = i;
  if (weight > vertex.boneWeights[slot]) {
    vertex.boneIDs[slot] = static_cast<float>(joint);
    vertex.boneWeights[slot] = weight;
  }
}

void placePart(Part &part, const GeometryTransform &world,
               std::span<const Joint> joints, bool animate) {
  auto data = part.mesh.data();
  if (part.skin.empty()) {
    for (auto &vertex : data->vertices) {
      vertex.position = world.point(vertex.position);
      vertex.normal = normalizedOr(world.normal(vertex.normal), Vec3(0, 1, 0));
    }
    if (world.determinant < 0)
      for (size_t i = 0; i < data->indices.size(); i += 3)
        std::swap(data->indices[i + 1], data->indices[i + 2]);
    return;
  }

  Array<GeometryTransform> poses;
  poses.reserve(joints.size());
  for (const auto &joint : joints)
    poses.emplace_back(joint.bindPose);
  for (size_t i = 0; i < data->vertices.size(); ++i) {
    auto &vertex = data->vertices[i];
    auto &skin = part.skin[i];
    Vec3 position(0.0f), normal(0.0f);
    float total = 0.0f;
    for (size_t slot = 0; slot < 4; ++slot) {
      const float weight = skin.boneWeights[slot];
      if (weight <= 0)
        continue;
      const auto joint = static_cast<UInt32>(skin.boneIDs[slot]);
      position += poses[joint].point(vertex.position) * weight;
      normal += poses[joint].normal(vertex.normal) * weight;
      total += weight;
      skin.boneIDs[slot] = static_cast<float>(joints[joint].paletteIndex);
    }
    if (total > 0) {
      position /= total;
      skin.boneWeights /= total;
    } else {
      position = world.point(vertex.position);
      normal = world.normal(vertex.normal);
    }
    if (!animate || total <= 0) {
      vertex.position = position;
      vertex.normal = normalizedOr(normal, Vec3(0, 1, 0));
    }
    if (i == 0) {
      part.poseBounds = AABB(position, position);
    } else {
      auto &min = part.poseBounds.min;
      auto &max = part.poseBounds.max;
      min = Vec3(std::min(min.x, position.x), std::min(min.y, position.y),
                 std::min(min.z, position.z));
      max = Vec3(std::max(max.x, position.x), std::max(max.y, position.y),
                 std::max(max.z, position.z));
    }
  }
  if (!animate)
    part.skin.clear();
}

void generateNormals(Mesh &mesh) {
  const auto data = mesh.data();
  for (auto &vertex : data->vertices)
    vertex.normal = Vec3(0.0f);
  for (size_t i = 0; i < data->indices.size(); i += 3) {
    auto &a = data->vertices[data->indices[i]];
    auto &b = data->vertices[data->indices[i + 1]];
    auto &c = data->vertices[data->indices[i + 2]];
    const auto normal =
        Vec3::cross(b.position - a.position, c.position - a.position);
    a.normal += normal;
    b.normal += normal;
    c.normal += normal;
  }
  for (auto &vertex : data->vertices)
    vertex.normal = normalizedOr(vertex.normal, Vec3(0, 1, 0));
}

void generateTangents(Mesh &mesh) {
  const auto data = mesh.data();
  const auto count = data->vertices.size();
  Array<Vec3> tangents(count, Vec3(0.0f));
  Array<Vec3> bitangents(count, Vec3(0.0f));
  for (size_t i = 0; i < data->indices.size(); i += 3) {
    const auto ids = std::span(data->indices).subspan(i, 3);
    const auto &a = data->vertices[ids[0]];
    const auto &b = data->vertices[ids[1]];
    const auto &c = data->vertices[ids[2]];
    const auto ab = b.position - a.position;
    const auto ac = c.position - a.position;
    const auto uvAB = b.uv - a.uv;
    const auto uvAC = c.uv - a.uv;
    const float det = uvAB.x * uvAC.y - uvAC.x * uvAB.y;
    if (std::abs(det) < 1e-6f)
      continue;
    const auto tangent = (ab * uvAC.y - ac * uvAB.y) * (1.0f / det);
    const auto bitangent = (ac * uvAB.x - ab * uvAC.x) * (1.0f / det);
    for (const auto id : ids) {
      tangents[id] += tangent;
      bitangents[id] += bitangent;
    }
  }
  data->tangents.resize(count);
  for (size_t i = 0; i < count; ++i) {
    const auto n = data->vertices[i].normal;
    const auto t = normalizedOr(tangents[i] - n * Vec3::dot(n, tangents[i]),
                                Vec3(0.0f));
    const float sign =
        Vec3::dot(Vec3::cross(n, t), bitangents[i]) < 0 ? -1.0f : 1.0f;
    data->tangents[i] = Vec4(t, sign);
  }
}

} // namespace sinen::model_import
