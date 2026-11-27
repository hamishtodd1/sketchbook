// **The way back**: when nothing on the canvas is in the window, where an arrow
// at the window's edge should stand to point at the nearest thing that is.
//
// Plain floats, in the window's pixels, so it knows nothing of raylib.
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace sb::wayback {

struct Box {
  float x = 0.0f, y = 0.0f, width = 0.0f, height = 0.0f;
};

struct Arrow {
  bool  shown = false;
  float x = 0.0f, y = 0.0f;     // its tip
  float dx = 0.0f, dy = 0.0f;   // which way it points, of length 1
};

// Nothing if any box is in the window, even partly. Otherwise the arrow on the
// line from the window's middle to the nearest point of the nearest box, where
// that line leaves the window less `inset`.
inline Arrow Toward(const std::vector<Box>& boxes, float width, float height, float inset) {
  Arrow arrow;
  if (boxes.empty() || width <= 2.0f * inset || height <= 2.0f * inset) return arrow;
  const float cx = width * 0.5f, cy = height * 0.5f;
  float best = -1.0f, px = 0.0f, py = 0.0f;
  for (const Box& b : boxes) {
    if (b.x < width && b.x + b.width > 0.0f && b.y < height && b.y + b.height > 0.0f) return arrow;
    const float nx = std::clamp(cx, b.x, b.x + b.width);
    const float ny = std::clamp(cy, b.y, b.y + b.height);
    const float d = std::hypot(nx - cx, ny - cy);
    if (best < 0.0f || d < best) {
      best = d;
      px = nx;
      py = ny;
    }
  }
  if (best <= 0.0f) return arrow;
  arrow.dx = (px - cx) / best;
  arrow.dy = (py - cy) / best;
  // Out from the middle until the first edge, inset.
  const float tx = std::fabs(arrow.dx) > 1e-6f ? (cx - inset) / std::fabs(arrow.dx) : 1e30f;
  const float ty = std::fabs(arrow.dy) > 1e-6f ? (cy - inset) / std::fabs(arrow.dy) : 1e30f;
  const float t = std::min(tx, ty);
  arrow.x = cx + arrow.dx * t;
  arrow.y = cy + arrow.dy * t;
  arrow.shown = true;
  return arrow;
}

}  // namespace sb::wayback
