#pragma once

#include <graphics/model/model.hpp>

#include <array>
#include <span>

namespace sinen::model_import {

struct Image {
  String key;
  String path;
  Array<char> bytes;

  explicit operator bool() const { return !path.empty() || !bytes.empty(); }
};

struct Material {
  std::array<Image, 6> textures;
  Model::SurfaceProperties surface;
  Color baseColor{1.0f};
};

struct Part {
  Mesh mesh;
  UInt32 material = 0;
  Array<SkinnedVertex> skin;
  AABB poseBounds;
};

struct Scene {
  Array<Part> parts;
  Array<Material> materials;
  Model::BoneMap bones;
  Array<std::pair<String, SkeletalAnimation>> clips;
  bool vrm = false;
};

struct Joint {
  Mat4 bindPose;
  UInt32 paletteIndex = 0;
};

struct GeometryTransform {
  explicit GeometryTransform(const Mat4 &matrix);

  Vec3 point(const Vec3 &value) const;
  Vec3 normal(const Vec3 &value) const;

  Mat4 matrix;
  Vec3 cofactorX, cofactorY, cofactorZ;
  float determinant;
};

String indexName(size_t index);
Image embeddedImage(String key, const void *data, size_t size);
Image externalImage(StringView modelPath, StringView reference, bool searchFbx);
void applyMaterialOptions(Material &material,
                          const Model::LoadOptions &options);
UInt32 registerJoint(Scene &scene, StringView name, String nodeName,
                     const Mat4 &inverseBind);
void addInfluence(SkinnedVertex &vertex, UInt32 joint, float weight);
void placePart(Part &part, const GeometryTransform &world,
               std::span<const Joint> joints, bool animate);
void generateNormals(Mesh &mesh);
void generateTangents(Mesh &mesh);

bool loadGltf(std::span<const char> bytes, StringView path,
              const Model::LoadOptions &options, Scene &scene);
bool loadFbx(std::span<const char> bytes, StringView path,
             const Model::LoadOptions &options, Scene &scene);

} // namespace sinen::model_import
