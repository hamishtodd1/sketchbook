#include "camera_match.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "capture.h"
#include "rlgl.h"
#include "text.h"
#include "theme.h"

namespace sb {
namespace {

// The phone's picture runs this far behind the room, and more; the frame
// frozen for marking is taken this long after the pinch, from a hand that has
// to have kept still meanwhile.
constexpr double kSettle = 0.6;
constexpr float  kStill = 0.015f;   // metres it may wander and still be still
constexpr int    kAtLeast = 6;      // pairs before there is a camera
constexpr float  kBand = 64.0f;     // the words above the picture, in pixels

Texture2D MakeTexture(int width, int height) {
  Texture2D texture{};
  texture.id = rlLoadTexture(nullptr, width, height, PIXELFORMAT_UNCOMPRESSED_R8G8B8, 1);
  texture.width = width;
  texture.height = height;
  texture.mipmaps = 1;
  texture.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8;
  SetTextureFilter(texture, TEXTURE_FILTER_BILINEAR);
  return texture;
}

}  // namespace

bool CameraMatch::Start(std::string* error) {
  Stop();
  const std::string input = capture::CameraInput();
  int width = 0, height = 0;
  if (input.empty() || !video::ProbeInput(input, &width, &height)) {
    *error = "no camera to watch (is the phone connected as a webcam?)";
    return false;
  }
  live_ = std::make_unique<video::Live>(input, width, height, 1280);
  liveTexture_ = MakeTexture(live_->Width(), live_->Height());
  frozenTexture_ = MakeTexture(live_->Width(), live_->Height());
  phase_ = Phase::Watching;
  pairs_.clear();
  solved_ = false;
  wasPinched_ = true;   // a pinch already held when it opened is not a mark
  note_.clear();
  return true;
}

void CameraMatch::Stop() {
  live_.reset();
  if (liveTexture_.id != 0) UnloadTexture(liveTexture_);
  if (frozenTexture_.id != 0) UnloadTexture(frozenTexture_);
  liveTexture_ = {};
  frozenTexture_ = {};
}

double CameraMatch::Aspect() const {
  return live_ && live_->Height() > 0
             ? static_cast<double>(live_->Width()) / static_cast<double>(live_->Height())
             : 16.0 / 9.0;
}

Rectangle CameraMatch::Picture() const {
  const float w = static_cast<float>(GetScreenWidth());
  const float h = static_cast<float>(GetScreenHeight()) - kBand;
  const float aspect = static_cast<float>(Aspect());
  float pw = w, ph = w / aspect;
  if (ph > h) {
    ph = h;
    pw = h * aspect;
  }
  return {(w - pw) * 0.5f, kBand + (h - ph) * 0.5f, pw, ph};
}

void CameraMatch::Say(const std::string& note) {
  note_ = note;
  noteUntil_ = GetTime() + 4.0;
}

void CameraMatch::Solve() {
  solved_ = pairs_.size() >= static_cast<std::size_t>(kAtLeast) &&
            calibrate::Solve(pairs_, Aspect(), &camera_, &miss_);
}

CameraMatch::Outcome CameraMatch::Update(const xr::Session& session, bool pinched) {
  if (!live_) return Outcome::Left;
  if (live_->Take(&pixels_) && liveTexture_.id != 0) UpdateTexture(liveTexture_, pixels_.data());
  if (live_->Stopped()) {
    TraceLog(LOG_WARNING, "VR: the camera's picture stopped");
    return Outcome::Left;
  }

  if (IsKeyPressed(KEY_ESCAPE)) return Outcome::Left;
  if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) {
    if (solved_) return Outcome::Kept;
    Say("Not matched yet: it needs " + std::to_string(kAtLeast) + " marks, and 10 or more is better");
  }
  if (IsKeyPressed(KEY_BACKSPACE)) {
    if (phase_ != Phase::Watching) {
      phase_ = Phase::Watching;   // not this one
    } else if (!pairs_.empty()) {
      pairs_.pop_back();
      Solve();
    }
  }

  const bool pinchedNow = pinched && !wasPinched_;
  wasPinched_ = pinched;
  float tip[3];
  const bool seen = session.Fingertip(tip);

  switch (phase_) {
    case Phase::Watching:
      // A pinch is a mark begun: where the fingertip is now, and the picture
      // once the phone has caught up with it.
      if (pinchedNow && seen) {
        std::copy(tip, tip + 3, pending_);
        settleFrom_ = GetTime();
        phase_ = Phase::Settling;
      }
      break;
    case Phase::Settling: {
      if (!seen) {
        phase_ = Phase::Watching;
        Say("Lost sight of your hand or controller");
        break;
      }
      const float dx = tip[0] - pending_[0], dy = tip[1] - pending_[1], dz = tip[2] - pending_[2];
      if (std::sqrt(dx * dx + dy * dy + dz * dz) > kStill) {
        phase_ = Phase::Watching;
        Say("You moved -- keep still for a moment after pressing");
        break;
      }
      if (GetTime() - settleFrom_ >= kSettle && !pixels_.empty()) {
        UpdateTexture(frozenTexture_, pixels_.data());
        phase_ = Phase::Marking;
      }
      break;
    }
    case Phase::Marking: {
      // Where the fingertip is in the frozen picture: a click there, from the
      // laser's pinch or the mouse.
      const Rectangle picture = Picture();
      const Vector2   at = GetMousePosition();
      if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(at, picture)) {
        calibrate::Pair pair;
        for (int k = 0; k < 3; ++k) pair.room[k] = pending_[k];
        // The picture is shown mirrored, as a mirror is: the camera's own u
        // is from its other side.
        pair.u = 1.0 - (at.x - picture.x) / picture.width;
        pair.v = (at.y - picture.y) / picture.height;
        pairs_.push_back(pair);
        Solve();
        phase_ = Phase::Watching;
        wasPinched_ = true;   // the pinch that marked is not the next mark's
      }
      break;
    }
  }
  return Outcome::Going;
}

void CameraMatch::Draw(FontStore& fonts, const xr::Session& session) const {
  const float w = static_cast<float>(GetScreenWidth());
  const float h = static_cast<float>(GetScreenHeight());
  DrawRectangle(0, 0, static_cast<int>(w), static_cast<int>(h), kCodeBg);
  const Rectangle picture = Picture();
  const Texture2D& shown = phase_ == Phase::Marking ? frozenTexture_ : liveTexture_;
  // Mirrored, so that moving a hand right moves it right in the picture -- as
  // it does in a mirror, which is what a camera facing you is taken for.
  if (shown.id != 0) {
    DrawTexturePro(shown, {0.0f, 0.0f, -static_cast<float>(shown.width), static_cast<float>(shown.height)},
                   picture, {0.0f, 0.0f}, 0.0f, WHITE);
  }
  const auto place = [&](double u, double v) {
    return Vector2{picture.x + static_cast<float>(1.0 - u) * picture.width,
                   picture.y + static_cast<float>(v) * picture.height};
  };

  // The marks so far; and, once there is a camera, where it puts each mark's
  // fingertip -- a line from one to the other is how far out it is.
  for (const calibrate::Pair& pair : pairs_) {
    const Vector2 mark = place(pair.u, pair.v);
    if (solved_) {
      double u = 0.0, v = 0.0;
      if (camera_.Project(pair.room, &u, &v)) DrawLineEx(mark, place(u, v), 2.0f, kDropHot);
    }
    DrawRing(mark, 5.0f, 7.5f, 0.0f, 360.0f, 24, kAccent);
  }

  // The check: each fingertip the headset has (a controller's tip), where the
  // match says it is, on the live picture.
  xr::Body body;
  session.Snapshot(&body);
  if (solved_ && phase_ != Phase::Marking) {
    for (const xr::Reach& reach : body.hands) {
      if (reach.kind == 0) continue;
      for (const xr::Pose* point : {&reach.tip, &reach.middle}) {
        if (point == &reach.middle && reach.kind != 1) continue;
        const double room[3] = {point->position[0], point->position[1], point->position[2]};
        double       u = 0.0, v = 0.0;
        if (camera_.Project(room, &u, &v)) DrawCircleV(place(u, v), 5.0f, {255, 214, 64, 230});
      }
    }
  }

  // What to do now, said for what the right hand is: a hand pinches and
  // marks its index fingertip, a controller pulls its trigger and marks its
  // tip, where its laser starts.
  const bool  controller = body.hands[1].kind == 2;
  const char* press = controller ? "pull the trigger" : "pinch";
  std::string say;
  char        buffer[240];
  if (phase_ == Phase::Settling) {
    say = "Hold still...";
  } else if (phase_ == Phase::Marking) {
    std::snprintf(buffer, sizeof(buffer),
                  "Point at %s in the picture and %s on it. Backspace: not this one.",
                  controller ? "the right controller's tip, where its laser starts,"
                             : "the tip of your index finger",
                  press);
    say = buffer;
  } else if (!solved_) {
    std::snprintf(buffer, sizeof(buffer),
                  "Hold %s where the camera can see it, keep it still, and %s. "
                  "%zu marked: 10 or more, near the camera and far from it, high and low.",
                  controller ? "the right controller" : "your right hand", press, pairs_.size());
    say = buffer;
  } else {
    std::snprintf(buffer, sizeof(buffer),
                  "%zu marked, off by %.1f pixels on average. The yellow dots should sit on %s. "
                  "%s for another; Backspace takes the last back; Enter keeps it.",
                  pairs_.size(), miss_ * static_cast<double>(live_ ? live_->Width() : 0),
                  controller ? "the controllers' tips" : "your fingertips",
                  controller ? "Pull the trigger" : "Pinch");
    say = buffer;
  }
  const float em = 17.0f;
  text::Draw(fonts, Face::MainRegular, say, {16.0f, 28.0f}, em, kCodeFg);
  const std::string second =
      GetTime() < noteUntil_ ? note_ : std::string("Matching the camera to the room -- Escape leaves");
  text::Draw(fonts, Face::MainRegular, second, {16.0f, 52.0f}, em * 0.85f,
             GetTime() < noteUntil_ ? kDropHot : Fade(kCodeFg, 0.6f));
}

}  // namespace sb
