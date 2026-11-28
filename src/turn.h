// Which way a solid faces: a unit quaternion, (x y z) its axis times the sine of
// half the angle, w the cosine. A volume's turn, in its window's frame -- x to
// the right, y up, z out of the page towards whoever is looking -- carrying the
// function's own axes to those.
//
// No raylib here: the VR side turns it with the hand, and the window side with
// the mouse, and they are the same turn.
#pragma once

#include <cmath>

namespace sb::turn {

struct Q {
  float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;
};

// `a` after `b`: what `b` does, then what `a` does.
inline Q Multiply(Q a, Q b) {
  return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
          a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
          a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
          a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

inline Q Conjugate(Q q) { return {-q.x, -q.y, -q.z, q.w}; }

inline Q Normalised(Q q) {
  const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
  if (n < 1e-6f) return {};
  return {q.x / n, q.y / n, q.z / n, q.w / n};
}

// Right-handed: about x, y goes towards z; about y, z goes towards x.
inline Q AboutX(float angle) { return {std::sin(angle * 0.5f), 0.0f, 0.0f, std::cos(angle * 0.5f)}; }
inline Q AboutY(float angle) { return {0.0f, std::sin(angle * 0.5f), 0.0f, std::cos(angle * 0.5f)}; }
// About `axis`, which is of length one.
inline Q About(const float axis[3], float angle) {
  const float s = std::sin(angle * 0.5f);
  return {axis[0] * s, axis[1] * s, axis[2] * s, std::cos(angle * 0.5f)};
}

// The rows of its matrix: where the frame's x, y and z come from, in the
// function's axes. Row r dotted with a vector of the function's is that
// vector's r-th coordinate in the frame.
inline void Rows(Q q, float row[3][3]) {
  const float x = q.x, y = q.y, z = q.z, w = q.w;
  row[0][0] = 1.0f - 2.0f * (y * y + z * z);
  row[0][1] = 2.0f * (x * y - z * w);
  row[0][2] = 2.0f * (x * z + y * w);
  row[1][0] = 2.0f * (x * y + z * w);
  row[1][1] = 1.0f - 2.0f * (x * x + z * z);
  row[1][2] = 2.0f * (y * z - x * w);
  row[2][0] = 2.0f * (x * z - y * w);
  row[2][1] = 2.0f * (y * z + x * w);
  row[2][2] = 1.0f - 2.0f * (x * x + y * y);
}

// The turn a yaw and a pitch gave, when that was how a volume was turned:
// round its own up by the yaw, then tipped towards you by the pitch.
inline Q FromYawPitch(float yaw, float pitch) { return Multiply(AboutX(pitch), AboutY(yaw)); }

}  // namespace sb::turn
