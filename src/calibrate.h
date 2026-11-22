// Matching the camera filming you to the room.
//
// The phone stands still; you pinch at places it can see, and mark where in its
// picture each was. Each pair is a point in the room and where it landed in the
// picture, and a pinhole camera is what turns the one into the other. From six
// or more this finds it: where it is, which way it faces, how wide it sees.
//
// A picture is measured in fractions of itself -- 0 to 1 across, 0 to 1 down --
// so a match holds however big the picture is shown or recorded.
//
// Raylib-free.
#pragma once

#include <string>
#include <vector>

namespace sb::calibrate {

struct Camera {
  // Room to camera, row-major. The camera looks down its +z, with x to the
  // right of its picture and y down it.
  double rotation[9] = {1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};
  double translation[3] = {0.0, 0.0, 0.0};
  // Its focal length and centre: x in fractions of the picture's width, y of
  // its height.
  double fx = 1.0, fy = 1.0, cx = 0.5, cy = 0.5;

  // Where a point of the room lands in the picture. False behind the camera.
  bool Project(const double room[3], double* u, double* v) const;
  // Where the camera is, in the room.
  void Position(double out[3]) const;
};

struct Pair {
  double room[3] = {0.0, 0.0, 0.0};
  double u = 0.0, v = 0.0;   // where it was marked in the picture
};

// The camera, from at least six pairs, for a picture `aspect` (width over
// height) wide. Its centre is taken to be the picture's middle and its pixels
// square, which a phone's are. False if the pairs do not pin one down: fewer
// than six, or all in one plane. `miss` gets how far a pair's point lands from
// where it was marked -- the root mean square, in fractions of the picture's
// width -- and `misses`, if given, each pair's.
bool Solve(const std::vector<Pair>& pairs, double aspect, Camera* camera, double* miss,
           std::vector<double>* misses = nullptr);

// As a line of numbers, and back.
std::string Write(const Camera& camera);
bool        Read(const std::string& text, Camera* camera);

}  // namespace sb::calibrate
