// **Where a volume stands in the room, and how a camera sees into it** -- for
// the headset's eyes while it is on, and for the phone filming you afterwards,
// which see the same cube from two places.
//
// A volume stands in front of its window on the screen: its edge the window's
// width, its middle over the window's middle, out from the screen by its
// half-edge and a hair, turned by the screen and then by its own turn. A camera
// is handed over as an eye and the rays through a rectangle's right edge, top
// edge and middle, in the room; what the volume's shader wants is those in the
// cube's own coordinates, its corners at plus and minus one.
//
// Raylib-free.
#pragma once

#include "xr.h"

namespace sb::solid {

struct Standing {
  bool  stands = false;
  float centre[3] = {0.0f, 0.0f, 0.0f};
  float half = 0.0f;                          // half its edge, metres
  float facing[4] = {0.0f, 0.0f, 0.0f, 1.0f}; // its axes to the room's
};

// Over its window: the screen's pose and size in metres, and the window's in
// pixels.
Standing Stand(const xr::Solid& solid, const xr::Pose& screen, float screenWidth,
               float screenHeight, int windowWidth, int windowHeight);

// A point of the room in the cube's coordinates.
void Inside(const Standing& at, const float point[3], float out[3]);
// A direction of the room in the cube's coordinates, scaled as points are.
void InsideAlong(const Standing& at, const float along[3], float out[3]);
// A corner, 0 to 7 (bit 0 x, bit 1 y, bit 2 z), in the room.
void Corner(const Standing& at, int which, float out[3]);
// The twelve edges, as pairs of corners.
extern const int kEdges[12][2];

// A camera at `eye`, its rays through a rectangle's right edge, top edge and
// middle being `right`, `up` and `ahead` in the room: the same, as the cube's
// shader wants them, into `out` (which keeps its rectangle).
void ToCube(const Standing& at, const float eye[3], const float right[3], const float up[3],
            const float ahead[3], xr::SolidView* out);

}  // namespace sb::solid
