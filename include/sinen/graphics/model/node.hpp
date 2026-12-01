#ifndef SINEN_NODE_HPP
#define SINEN_NODE_HPP
#include <core/data/array.hpp>
#include <core/data/string.hpp>
#include <math/matrix.hpp>
#include <math/quaternion.hpp>
#include <math/vector.hpp>
namespace sinen {
class NodeAnimation {
public:
  enum class Interpolation { Linear, Step, Cubic };

  template <typename T> struct Track {
    Array<T> values;
    Array<float> times;
    Array<Vec4> inTangents;
    Array<Vec4> outTangents;
    Interpolation interpolation = Interpolation::Linear;
  };

  Track<Vec3> position;
  Track<Quat> rotation;
  Track<Vec3> scale;
};

class Node {
public:
  String name;
  Mat4 transformation;
  Array<Node> children;
};
} // namespace sinen
#endif
