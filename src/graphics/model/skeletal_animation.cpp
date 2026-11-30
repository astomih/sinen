#include <graphics/model/model.hpp>
#include <core/logger/log.hpp>
#include <math/math.hpp>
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
  this->nodeAnimMap = nodeAnimationMap;
}
void SkeletalAnimation::update(float timeInSeconds) {
  if (!owner || duration <= 0.0f)
    return;
  float ticksPerSecond =
      this->ticksPerSecond != 0 ? this->ticksPerSecond : 25.0f;
  float timeInTicks = timeInSeconds * ticksPerSecond;
  float animationTime = std::fmod(timeInTicks, duration);
  if (animationTime < 0.0f)
    animationTime += duration;

  readNodeHierarchy(animationTime, root, Mat4(1.0f));
}
void SkeletalAnimation::readNodeHierarchy(float animTime, const Node &node,
                                          const Mat4 &parentTransform) {
  const auto &nodeName = node.name;
  auto nodeTransform = node.transformation;
  if (const auto channel = nodeAnimMap.find(nodeName);
      channel != nodeAnimMap.end()) {
    nodeTransform = interpolateTransform(channel->second, animTime);
  }

  auto globalTransform = parentTransform * nodeTransform;

  const auto &boneMap = owner->getBoneMap();
  auto boneIt = boneMap.find(nodeName);
  if (boneIt != boneMap.end()) {
    finalBoneMatrices[nodeName] = globalInverseTransform * globalTransform *
                                  boneIt->second.offsetMatrix;
  }

  for (const auto &child : node.children) {
    readNodeHierarchy(animTime, child, globalTransform);
  }
}

static size_t getIndex(float time, const Array<float> &keys) {
  const auto after =
      std::upper_bound(keys.begin() + 1, keys.end() - 1, time);
  return static_cast<size_t>(after - keys.begin() - 1);
}

static float keyBlend(float time, const Array<float> &times, size_t index) {
  const auto start = times[index];
  const auto duration = times[index + 1] - start;
  return duration > 0.0f
             ? std::clamp((time - start) / duration, 0.0f, 1.0f)
             : 0.0f;
}

Vec3 interpolateVector3(const Array<Vec3> &keys, const Array<float> &keyTimes,
                        float time, bool isScaling = false) {
  auto count = keys.size();
  if (count == 0) {
    if (isScaling) {
      return Vec3(1, 1, 1);
    }
    return Vec3(0, 0, 0);
  }
  if (count == 1) {
    return keys[0];
  }

  const auto i = getIndex(time, keyTimes);
  const auto t = keyBlend(time, keyTimes, i);
  auto k0 = keys[i];
  auto k1 = keys[i + 1];
  return Vec3::lerp(k0, k1, t);
};
Quat interpolateQuat(const Array<Quat> &keys, const Array<float> &keyTimes,
                     float time) {
  auto count = keys.size();
  if (count == 0) {
    return Quat(0, 0, 0, 1);
  }
  if (count == 1) {
    return keys[0];
  }

  const auto i = getIndex(time, keyTimes);
  const auto t = keyBlend(time, keyTimes, i);
  auto k0 = keys[i];
  auto k1 = keys[i + 1];
  auto q = Quat::slerp(k0, k1, t);
  q = Quat::normalize(q);
  return q;
};

Mat4 SkeletalAnimation::interpolateTransform(const NodeAnimation &channel,
                                             float time) {

  auto scaling =
      interpolateVector3(channel.scale, channel.scaleTime, time, true);
  auto rotation = interpolateQuat(channel.rotation, channel.rotationTime, time);
  auto translation =
      interpolateVector3(channel.position, channel.positionTime, time);

  auto t = Mat4::translate(translation);
  auto r = Mat4::fromQuat(rotation);
  auto s = Mat4::scale(scaling);

  auto m = t * r * s;
  return m;
}
Array<Mat4> SkeletalAnimation::getFinalBoneMatrices() const {
  Array<Mat4> result(owner->getBoneMap().size(), Mat4(1.0f));
  for (const auto &[name, mat] : finalBoneMatrices) {
    auto boneIt = owner->getBoneMap().find(name);
    if (boneIt != owner->getBoneMap().end()) {
      result[boneIt->second.index] = mat;
    } else {
      Log::error("[Warning] bone \"{}\" has no finalTransform. Using identity",
                 name);
    }
  }
  return result;
}
} // namespace sinen
