// Matching the phone filming you to the room (calibrate.h), as a screen of its
// own over the canvas -- which in VR is the screen in the room.
//
// The phone's picture, live. You hold your right hand where it can see, keep
// it still and pinch; a moment later -- the phone's picture runs behind -- the
// picture freezes, and you point at your fingertip in it and pinch on it. That
// is one pair. From six the camera is worked out, again after each more, and
// the picture shows the hand's joints where the match puts them, to check it
// by: on your hand, it is right. Enter keeps it, Backspace takes the last pair
// back, Escape leaves.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "calibrate.h"
#include "fontstore.h"
#include "raylib.h"
#include "video.h"
#include "xr.h"

namespace sb {

class CameraMatch {
 public:
  ~CameraMatch() { Stop(); }

  // Starts watching the camera a recording would use. False, and why, if
  // there is none.
  bool Start(std::string* error);
  // Lets go of the camera and the textures.
  void Stop();

  enum class Outcome { Going, Kept, Left };
  // Each frame, in place of the canvas's own input. `pinched` is the right
  // hand's pinch as it is, wherever the laser points.
  Outcome Update(const xr::Session& session, bool pinched);
  void    Draw(FontStore& fonts, const xr::Session& session) const;

  // What was kept: the camera, for a picture `Aspect()` wide.
  const calibrate::Camera& Match() const { return camera_; }
  double                   Aspect() const;

 private:
  enum class Phase { Watching, Settling, Marking };
  Rectangle Picture() const;   // where the picture is drawn, in the window
  void      Say(const std::string& note);
  void      Solve();

  std::unique_ptr<video::Live> live_;
  std::vector<unsigned char>   pixels_;
  Texture2D                    liveTexture_{};
  Texture2D                    frozenTexture_{};

  Phase                         phase_ = Phase::Watching;
  bool                          wasPinched_ = false;
  double                        settleFrom_ = 0.0;
  float                         pending_[3] = {0.0f, 0.0f, 0.0f};
  std::vector<calibrate::Pair>  pairs_;
  bool                          solved_ = false;
  calibrate::Camera             camera_;
  double                        miss_ = 0.0;
  std::string                   note_;
  double                        noteUntil_ = 0.0;
};

}  // namespace sb
