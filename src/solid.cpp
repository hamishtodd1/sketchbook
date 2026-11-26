#include "solid.h"

#include <cmath>

namespace sb::solid {
namespace {

// How far its back stands off the screen, in metres.
constexpr float kGap = 0.02f;

struct Q {
  float x, y, z, w;
};
Q Times(Q a, Q b) {
  return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
          a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
          a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
          a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
Q Unit(Q q) {
  const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
  if (n < 1e-6f) return {0.0f, 0.0f, 0.0f, 1.0f};
  return {q.x / n, q.y / n, q.z / n, q.w / n};
}
// `v` turned by `q`.
void Rotate(Q q, const float v[3], float out[3]) {
  const float tx = 2.0f * (q.y * v[2] - q.z * v[1]);
  const float ty = 2.0f * (q.z * v[0] - q.x * v[2]);
  const float tz = 2.0f * (q.x * v[1] - q.y * v[0]);
  out[0] = v[0] + q.w * tx + (q.y * tz - q.z * ty);
  out[1] = v[1] + q.w * ty + (q.z * tx - q.x * tz);
  out[2] = v[2] + q.w * tz + (q.x * ty - q.y * tx);
}
Q Facing(const Standing& at) { return {at.facing[0], at.facing[1], at.facing[2], at.facing[3]}; }
Q Backwards(const Standing& at) { return {-at.facing[0], -at.facing[1], -at.facing[2], at.facing[3]}; }

}  // namespace

const int kEdges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3},
                           {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};

Standing Stand(const xr::Solid& solid, const xr::Pose& screen, float screenWidth,
               float screenHeight, int windowWidth, int windowHeight) {
  Standing at;
  if (solid.side <= 0.0f || windowWidth <= 0 || windowHeight <= 0 || screenWidth <= 0.0f) {
    return at;
  }
  const Q     turn{screen.orientation[0], screen.orientation[1], screen.orientation[2],
                   screen.orientation[3]};
  const float metres = screenWidth / static_cast<float>(windowWidth);
  at.half = solid.side * metres * 0.5f;
  const float local[3] = {(solid.x / static_cast<float>(windowWidth) - 0.5f) * screenWidth,
                          (0.5f - solid.y / static_cast<float>(windowHeight)) * screenHeight,
                          at.half + kGap};
  float out[3];
  Rotate(turn, local, out);
  for (int i = 0; i < 3; ++i) at.centre[i] = screen.position[i] + out[i];
  const Q facing = Unit(Times(turn, {solid.turn[0], solid.turn[1], solid.turn[2], solid.turn[3]}));
  at.facing[0] = facing.x;
  at.facing[1] = facing.y;
  at.facing[2] = facing.z;
  at.facing[3] = facing.w;
  at.stands = true;
  return at;
}

void InsideAlong(const Standing& at, const float along[3], float out[3]) {
  Rotate(Backwards(at), along, out);
  const float scale = 1.0f / at.half;
  for (int i = 0; i < 3; ++i) out[i] *= scale;
}

void Inside(const Standing& at, const float point[3], float out[3]) {
  const float from[3] = {point[0] - at.centre[0], point[1] - at.centre[1], point[2] - at.centre[2]};
  InsideAlong(at, from, out);
}

void Corner(const Standing& at, int which, float out[3]) {
  const float local[3] = {(which & 1) ? at.half : -at.half, (which & 2) ? at.half : -at.half,
                          (which & 4) ? at.half : -at.half};
  Rotate(Facing(at), local, out);
  for (int i = 0; i < 3; ++i) out[i] += at.centre[i];
}

void ToCube(const Standing& at, const float eye[3], const float right[3], const float up[3],
            const float ahead[3], xr::SolidView* out) {
  Inside(at, eye, out->origin);
  InsideAlong(at, right, out->right);
  InsideAlong(at, up, out->up);
  InsideAlong(at, ahead, out->ahead);
}

}  // namespace sb::solid
