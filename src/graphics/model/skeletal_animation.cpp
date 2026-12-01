#include <graphics/model/model.hpp>

#include <algorithm>
#include <cmath>

namespace sinen {
void SkeletalAnimation::load(const Node &root, float ticksPerSecond,
                             float duration,
                             Hashmap<String, NodeAnimation> &nodeAnimationMap) {
  this->root = root;
  this->ticksPerSecond = ticksPerSecond;
  this->duration = duration;
  this->globalInverseTransform = Mat4::invert(root.transformation);
  this->nodeAnimMap = std::move(nodeAnimationMap);
  finalBoneMatrices.clear();
}

void SkeletalAnimation::update(float timeInSeconds) {
  if (!owner)
    return;
  const float ticks = ticksPerSecond != 0 ? ticksPerSecond : 25.0f;
  float animationTime =
      duration > 0.0f ? std::fmod(timeInSeconds * ticks, duration) : 0.0f;
  if (animationTime < 0.0f)
    animationTime += duration;
  readNodeHierarchy(animationTime, root, Mat4::identity());
}

void SkeletalAnimation::readNodeHierarchy(float animTime, const Node &node,
                                          const Mat4 &parentTransform) {
  auto local = node.transformation;
  if (const auto channel = nodeAnimMap.find(node.name);
      channel != nodeAnimMap.end()) {
    local = interpolateTransform(channel->second, animTime);
  }
  const auto world = parentTransform * local;
  finalBoneMatrices.insert_or_assign(node.name, globalInverseTransform * world);
  for (const auto &child : node.children)
    readNodeHierarchy(animTime, child, world);
}

namespace {

Vec4 asVec4(const Vec3 &value) { return Vec4(value, 0.0f); }
Vec4 asVec4(const Quat &value) {
  return Vec4(value.x, value.y, value.z, value.w);
}

Vec3 fromVec4(const Vec4 &value, const Vec3 &) {
  return Vec3(value.x, value.y, value.z);
}
Quat fromVec4(const Vec4 &value, const Quat &) {
  return Quat::normalize(Quat(value.x, value.y, value.z, value.w));
}

Vec3 blend(const Vec3 &a, const Vec3 &b, float t) {
  return Vec3::lerp(a, b, t);
}
Quat blend(const Quat &a, const Quat &b, float t) {
  return Quat::normalize(Quat::slerp(a, b, t));
}

template <typename T>
T sample(const NodeAnimation::Track<T> &track, float time, const T &fallback) {
  if (track.values.empty())
    return fallback;
  if (track.values.size() == 1 || time <= track.times.front())
    return track.values.front();
  if (time >= track.times.back())
    return track.values.back();
  const auto after =
      std::upper_bound(track.times.begin(), track.times.end(), time);
  const auto i = static_cast<size_t>(after - track.times.begin() - 1);
  const auto &a = track.values[i];
  const auto &b = track.values[i + 1];
  if (track.interpolation == NodeAnimation::Interpolation::Step)
    return a;
  const float duration = track.times[i + 1] - track.times[i];
  const float t = (time - track.times[i]) / duration;
  if (track.interpolation == NodeAnimation::Interpolation::Linear)
    return blend(a, b, t);
  const float t2 = t * t;
  const float t3 = t2 * t;
  return fromVec4(asVec4(a) * (2 * t3 - 3 * t2 + 1) +
                      track.outTangents[i] * (duration * (t3 - 2 * t2 + t)) +
                      asVec4(b) * (-2 * t3 + 3 * t2) +
                      track.inTangents[i + 1] * (duration * (t3 - t2)),
                  fallback);
}
} // namespace

Mat4 SkeletalAnimation::interpolateTransform(const NodeAnimation &channel,
                                             float time) {
  const auto scaling = sample(channel.scale, time, Vec3(1.0f));
  const auto rotation = sample(channel.rotation, time, Quat(0, 0, 0, 1));
  const auto translation = sample(channel.position, time, Vec3(0.0f));
  return Mat4::translate(translation) * Mat4::fromQuat(rotation) *
         Mat4::scale(scaling);
}

Array<Mat4> SkeletalAnimation::getFinalBoneMatrices() const {
  const auto &bones = owner->getBoneMap();
  Array<Mat4> result(bones.size(), Mat4::identity());
  for (const auto &[name, bone] : bones) {
    const auto world =
        finalBoneMatrices.find(bone.nodeName.empty() ? name : bone.nodeName);
    if (world != finalBoneMatrices.end())
      result[bone.index] = world->second * bone.offsetMatrix;
  }
  return result;
}
} // namespace sinen
