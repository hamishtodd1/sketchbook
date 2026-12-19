// The editor's mixed-reality frames (editor.h): the phone's picture of you in
// the headset, and over it, seen from where the phone was, what you were seeing.
#include "editor.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

#include "raymath.h"
#include "settings.h"
#include "rlgl.h"
#include "screen.h"
#include "solid.h"

namespace sb {
namespace {

// The flat pass-through vertex shader the matte uses.
const char* kEyeVertex = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec4 vertexColor;
uniform mat4 mvp;
out vec2 fragTexCoord;
out vec4 fragColor;
void main() {
  fragTexCoord = vertexTexCoord;
  fragColor = vertexColor;
  gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";

// **The headset with its front cut off**: the obscuring pill, the eyes at
// its back. Drawn on its open front only, the ray through each pixel followed
// in, in the headset's own axes (x right, y up, z back): to the nearer eye,
// or else to the inside wall it meets. A ray that would reach them only
// through a side never comes in by the front, so from the side the eyes are
// hidden and the video shows. Each eye a ball: the iris, the pupil and a glint
// about the way it looks, the lid over its top as far as `lid` says.
const char* kEyeBallVertex = R"(#version 330
in vec3 vertexPosition;
in vec4 vertexColor;
uniform mat4 mvp;
out vec3 world;
void main() {
  world = vertexPosition;
  gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";
const char* kEyeFragment = R"(#version 330
in vec3 world;
uniform vec3 viewer;                 // the phone, in the room
uniform vec3 origin, axisX, axisY, axisZ;   // the headset's axes in the room
uniform vec3 boxLow, boxHigh;        // the pill's bounds, in them; open at boxLow.z
uniform vec3 eye0, eye1;             // the eyes' middles, in them
uniform vec3 gaze0, gaze1;           // the way each looks, unit, in them
uniform float radius;
uniform float lid;                   // 0 open, 1 shut
out vec4 finalColor;
float cover(float d) { return clamp(0.5 - d / max(fwidth(d), 1e-6), 0.0, 1.0); }
vec3 local(vec3 p) { p -= origin; return vec3(dot(p, axisX), dot(p, axisY), dot(p, axisZ)); }

// An eye seen along the ray: its colour, and how much of the pixel it covers;
// `t` how far along the ray its surface is.
vec4 eye(vec3 o, vec3 d, vec3 c, vec3 gaze, out float t) {
  vec3 oc = o - c;
  float b = dot(oc, d);
  float closest = sqrt(max(dot(oc, oc) - b * b, 0.0));
  float inside = cover(closest - radius);
  t = -b - sqrt(max(radius * radius - closest * closest, 0.0));
  vec3 n = normalize(o + d * t - c);
  float from = acos(clamp(dot(n, gaze), -1.0, 1.0));
  vec3 light = normalize(-d + vec3(0.0, 0.6, 0.0));
  float glint = acos(clamp(dot(n, normalize(gaze + light * 0.35)), -1.0, 1.0)) - 0.10;
  vec3 colour = vec3(0.96);
  colour = mix(colour, vec3(0.30, 0.50, 0.80), cover(from - 0.50));
  colour = mix(colour, vec3(0.04), cover(from - 0.22));
  colour = mix(colour, vec3(1.0), cover(glint));
  float edge = 1.0 - 2.0 * lid;
  colour = mix(colour, vec3(0.93, 0.78, 0.66), cover(edge - n.y));
  colour = mix(colour, vec3(0.22, 0.13, 0.10), cover(abs(n.y - edge) - 0.05) * step(0.02, lid));
  colour *= 0.55 + 0.45 * max(dot(n, light), 0.0);
  colour = mix(colour, vec3(0.12), 1.0 - cover(closest - radius * 0.94));
  return vec4(colour, inside);
}

void main() {
  vec3 o = local(viewer);
  vec3 d = normalize(local(world) - o);
  if (d.z <= 0.0) discard;   // seen from inside the headset: not coming in
  // **A pill**: across, a stadium -- the points within `r` of a segment
  // `half` long either side of its middle -- open at the front, closed at the
  // back. The front opening is that shape, its edge as coverage.
  vec2 mid = vec2(0.0, (boxLow.y + boxHigh.y) * 0.5);
  float r = (boxHigh.y - boxLow.y) * 0.5;
  float half_ = max((boxHigh.x - boxLow.x) * 0.5 - r, 0.0);
  float tIn = (boxLow.z - o.z) / d.z;
  vec2 q = (o + d * tIn).xy - mid;
  float rim = length(vec2(max(abs(q.x) - half_, 0.0), q.y)) - r;
  float opening = cover(rim);
  if (opening <= 0.0) discard;
  // Out through its side: the stadium is a box and two discs, and the ray
  // leaves their union -- convex -- when it leaves the last of them.
  vec2 o2 = o.xy - mid, d2 = d.xy;
  float side = -1e9;
  {
    vec2 lo = vec2(-half_, -r), hi = vec2(half_, r);
    vec2 inv = 1.0 / (abs(d2) + 1e-9) * sign(d2 + 1e-12);
    vec2 t1 = (lo - o2) * inv, t2 = (hi - o2) * inv;
    float tNear = max(min(t1.x, t2.x), min(t1.y, t2.y));
    float tFar = min(max(t1.x, t2.x), max(t1.y, t2.y));
    if (tFar >= tNear) side = max(side, tFar);
  }
  for (int k = 0; k < 2; ++k) {
    vec2 oc = o2 - vec2(k == 0 ? -half_ : half_, 0.0);
    float a = dot(d2, d2), b = dot(oc, d2), c = dot(oc, oc) - r * r;
    float disc = b * b - a * c;
    if (disc >= 0.0 && a > 1e-12) side = max(side, (-b + sqrt(disc)) / a);
  }
  if (dot(d2, d2) < 1e-12) side = 1e9;   // straight in: only the back
  float tBack = (boxHigh.z - o.z) / d.z;
  float out_ = min(side, tBack);
  vec3 p = o + d * out_;
  // The inside: very light grey, the back a shade lighter, deeper a little
  // darker.
  float depth = clamp((p.z - boxLow.z) / (boxHigh.z - boxLow.z), 0.0, 1.0);
  vec3 colour = vec3(tBack <= side ? 0.90 : 0.84) * (1.0 - 0.12 * depth);
  // The eyes, the farther first.
  float t0, t1;
  vec4 a = eye(o, d, eye0, gaze0, t0);
  vec4 b = eye(o, d, eye1, gaze1, t1);
  if (t0 > t1) { vec4 s = a; a = b; b = s; }
  colour = mix(colour, b.rgb, b.a);
  colour = mix(colour, a.rgb, a.a);
  finalColor = vec4(colour, opening);
}
)";

// **The screen without its background**: the canvas drawn over black and over
// white. Over black, a pixel is its colour already multiplied by how much it
// covers; over white, what it lets through shows as the difference -- so the
// two together give each pixel's colour and coverage exactly, text's soft edges
// and windows' shadows included, whatever blending drew them.
const char* kMatteFragment = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;    // over black
uniform sampler2D overWhite;
out vec4 finalColor;
void main() {
  vec3 black = texture(texture0, fragTexCoord).rgb;
  vec3 white = texture(overWhite, fragTexCoord).rgb;
  float covers = clamp(1.0 - dot(white - black, vec3(1.0 / 3.0)), 0.0, 1.0);
  finalColor = vec4(black, covers) * fragColor.a;   // premultiplied
}
)";

// How the virtual is drawn over the real.
// The eyes where yours are (the head is between them), and the headset round
// them: the obscuring pill, open at the front, the eyes at its back.
constexpr float  kEyeApart = 0.031f;     // each eye from the middle
constexpr float  kEyeUp = 0.044f;
constexpr float  kEyeRadius = 0.018f;    // each eye a ball this big
constexpr float  kHeadsetFront = 0.0371f; // the headset's front, ahead of the eyes
constexpr float  kHeadsetBack = 0.0081f;   // its back, behind the eyes' middles
constexpr float  kHeadsetHalfWide = 0.064125f;
constexpr float  kHeadsetHalfTall = 0.02875f;
constexpr float  kHeadsetUp = 0.034f;      // its middle: 1 cm below the eyes
constexpr float  kRestingLid = 0.12f;
constexpr double kBlinkLength = 0.16;
// The eyes move to something nearer the way the head faces only once it has
// been this much nearer for this long: otherwise, between two things nearly
// as near, they would flick back and forth.
constexpr float  kSwitchMargin = 0.07f;   // radians, about four degrees
constexpr double kSwitchAfter = 0.25;
constexpr float  kBeamHalfWidth = 0.0015f;

Vector3    At(const float p[3]) { return {p[0], p[1], p[2]}; }
Quaternion Facing(const xr::Pose& pose) {
  return {pose.orientation[0], pose.orientation[1], pose.orientation[2], pose.orientation[3]};
}
Vector3 Turn(const xr::Pose& pose, Vector3 v) { return Vector3RotateByQuaternion(v, Facing(pose)); }

// Where a point of the window, in pixels, is on the screen in the room.
Vector3 OnScreen(const xr::Body& body, Vector2 pixel, int width, int height) {
  const float x = (pixel.x / static_cast<float>(width) - 0.5f) * body.screenSize[0];
  const float y = (0.5f - pixel.y / static_cast<float>(height)) * body.screenSize[1];
  return Vector3Add(At(body.screen.position),
                    Vector3Add(Vector3Scale(Turn(body.screen, {1.0f, 0.0f, 0.0f}), x),
                               Vector3Scale(Turn(body.screen, {0.0f, 1.0f, 0.0f}), y)));
}

// Where the right controller's laser meets the screen's plane, and whether that
// is on the screen. False if there is none -- a hand has no laser -- or it
// points away.
bool Laser(const xr::Body& body, Vector3* from, Vector3* to, bool* onScreen) {
  const xr::Reach& right = body.hands[1];
  if (right.kind != 2) return false;
  *from = At(right.tip.position);
  const Vector3 along = Vector3Normalize(Turn(right.tip, {0.0f, 0.0f, -1.0f}));
  const Vector3 centre = At(body.screen.position);
  const Vector3 normal = Turn(body.screen, {0.0f, 0.0f, 1.0f});
  const float   facing = Vector3DotProduct(along, normal);
  *to = Vector3Add(*from, Vector3Scale(along, 2.0f));
  *onScreen = false;
  if (facing < -1e-4f) {
    const float t = Vector3DotProduct(Vector3Subtract(centre, *from), normal) / facing;
    if (t > 0.0f && t < 4.0f) {
      *to = Vector3Add(*from, Vector3Scale(along, t));
      const Vector3 local = Vector3Subtract(*to, centre);
      const float   x = Vector3DotProduct(local, Turn(body.screen, {1.0f, 0.0f, 0.0f}));
      const float   y = Vector3DotProduct(local, Turn(body.screen, {0.0f, 1.0f, 0.0f}));
      *onScreen = std::fabs(x) <= body.screenSize[0] * 0.5f && std::fabs(y) <= body.screenSize[1] * 0.5f;
    }
  }
  return true;
}

// The middle of each eye on the headset's front.
Vector3 EyeCentre(const xr::Body& body, int which) {
  const float side = which == 0 ? -kEyeApart : kEyeApart;
  return Vector3Add(At(body.headPose.position),
                    Turn(body.headPose, {side, kEyeUp, 0.0f}));
}

}  // namespace

bool Editor::OpenMixed() {
  mixed_ = false;
  if (camera_.empty()) return false;
  std::ifstream in(std::filesystem::path(folder_) / "vrcamera.txt", std::ios::binary);
  std::string   line;
  if (!in || !std::getline(in, line)) return false;
  std::istringstream fields(line);
  double             aspect = 0.0;
  fields >> aspect;
  std::string rest;
  std::getline(fields, rest);
  if (aspect <= 0.0 || !calibrate::Read(rest, &match_)) return false;
  matchAspect_ = aspect;
  // The window the screen showed: the first frame in VR's.
  for (int i = 0; i < recording_.FrameCount(); ++i) {
    const recording::View& view = recording_.FrameRecord(i).view;
    if (view.body.head && view.width > 0 && view.height > 0) {
      screenWidth_ = view.width;
      screenHeight_ = view.height;
      break;
    }
  }
  if (screenWidth_ <= 0 || screenHeight_ <= 0) return false;
  // The picture's lag: this recording's own, once nudged; else the last one
  // nudged to -- the same camera runs about as far behind every time; else a
  // webcam's: this laptop's ran 110 and 130 ms behind the head, measured.
  constexpr double kWebcamLag = 0.12;
  lag_ = kWebcamLag;
  std::ifstream lag(std::filesystem::path(folder_) / "phonelag.txt", std::ios::binary);
  if (lag) {
    lag >> lag_;
  } else if (const std::string usual = settings::Value("cameralag"); !usual.empty()) {
    lag_ = std::clamp(std::atof(usual.c_str()), -1.0, 2.0);
  }

  matteShader_ = LoadShaderFromMemory(kEyeVertex, kMatteFragment);
  matteWhiteLoc_ = GetShaderLocation(matteShader_, "overWhite");
  eyeShader_ = LoadShaderFromMemory(kEyeBallVertex, kEyeFragment);
  // A blink every two to six seconds -- the same ones every time it is played.
  std::mt19937                           random(20261116u);
  std::uniform_real_distribution<double> gap(2.0, 6.0);
  blinks_.clear();
  for (double t = gap(random); t < recording_.Duration() + 6.0; t += gap(random)) blinks_.push_back(t);
  gazeTime_ = -1.0;
  mixed_ = true;
  return true;
}

void Editor::CloseMixed() {
  ReleaseTarget(&screen_);
  ReleaseTarget(&screenWhite_);
  if (matteShader_.id != 0) UnloadShader(matteShader_);
  matteShader_ = {};
  if (eyeShader_.id != 0) UnloadShader(eyeShader_);
  eyeShader_ = {};
}

void Editor::NudgeLag(double by) {
  if (!mixed_) return;
  lag_ = std::clamp(lag_ + by, -1.0, 2.0);
  std::ofstream out(std::filesystem::path(folder_) / "phonelag.txt", std::ios::binary);
  out << lag_ << "\n";
  settings::Remember("cameralag", std::to_string(lag_));
  char text[96];
  std::snprintf(text, sizeof(text), "The phone's picture: %.0f ms behind", lag_ * 1000.0);
  note_ = text;
  noteUntil_ = GetTime() + 3.0;
  faceAsked_ = -1.0;   // asked for again, from where it now is
}

void Editor::LookAround(const xr::Body& body, double source, App& app) {
  const Vector3 head = At(body.headPose.position);
  const Vector3 facing = Turn(body.headPose, {0.0f, 0.0f, -1.0f});
  struct Seen {
    std::string what;
    Vector3     at;
  };
  std::vector<Seen> seen;
  double camera[3];
  match_.Position(camera);
  seen.push_back({"camera", {static_cast<float>(camera[0]), static_cast<float>(camera[1]),
                             static_cast<float>(camera[2])}});
  Vector3 from{}, to{};
  bool    onScreen = false;
  if (Laser(body, &from, &to, &onScreen) && onScreen) seen.push_back({"laser", to});
  std::vector<Vector2> boxes;
  bool                 caret = false;
  Vector2              caretAt{};
  app.LookTargets(&boxes, &caret, &caretAt);
  if (caret) seen.push_back({"caret", OnScreen(body, caretAt, screenWidth_, screenHeight_)});
  for (std::size_t i = 0; i < boxes.size(); ++i) {
    const Vector2 b = boxes[i];
    if (b.x < 0.0f || b.y < 0.0f || b.x > static_cast<float>(screenWidth_) ||
        b.y > static_cast<float>(screenHeight_)) {
      continue;
    }
    seen.push_back({"box" + std::to_string(i), OnScreen(body, b, screenWidth_, screenHeight_)});
  }
  const auto away = [&](const Seen& s) {
    const Vector3 to = Vector3Normalize(Vector3Subtract(s.at, head));
    return std::acos(std::clamp(Vector3DotProduct(facing, to), -1.0f, 1.0f));
  };
  const Seen* best = &seen.front();
  for (const Seen& s : seen) {
    if (away(s) < away(*best)) best = &s;
  }

  // A jump in the recording -- a scrub, a cut -- starts the eyes afresh.
  const bool  jumped = gazeTime_ < 0.0 || source < gazeTime_ || source - gazeTime_ > 0.5;
  const float dt = jumped ? 0.0f : static_cast<float>(source - gazeTime_);
  gazeTime_ = source;
  const Seen* now = nullptr;
  for (const Seen& s : seen) {
    if (s.what == gazeOn_) now = &s;
  }
  if (now == nullptr || jumped) {
    gazeOn_ = best->what;
    gazeRival_.clear();
    now = best;
  } else if (best->what != gazeOn_ && away(*best) + kSwitchMargin < away(*now)) {
    if (gazeRival_ != best->what) {
      gazeRival_ = best->what;
      rivalSince_ = source;
    } else if (source - rivalSince_ >= kSwitchAfter) {
      gazeOn_ = best->what;
      gazeRival_.clear();
      now = best;
    }
  } else {
    gazeRival_.clear();
  }
  gaze_[0] = now->at.x;
  gaze_[1] = now->at.y;
  gaze_[2] = now->at.z;

  // Each pupil towards it, quickly, as eyes move.
  const Vector3 right = Turn(body.headPose, {1.0f, 0.0f, 0.0f});
  const Vector3 up = Turn(body.headPose, {0.0f, 1.0f, 0.0f});
  const float   follow = jumped ? 1.0f : 1.0f - std::exp(-dt / 0.045f);
  for (int i = 0; i < 2; ++i) {
    const Vector3 to = Vector3Normalize(Vector3Subtract(now->at, EyeCentre(body, i)));
    float         x = Vector3DotProduct(to, right) * 1.7f;
    float         y = Vector3DotProduct(to, up) * 1.7f;
    const float   length = std::sqrt(x * x + y * y);
    if (length > 1.0f) {
      x /= length;
      y /= length;
    }
    pupils_[i][0] += (x - pupils_[i][0]) * follow;
    pupils_[i][1] += (y - pupils_[i][1]) * follow;
  }
}

void Editor::ComposeMixed(App& app, Target& target, bool waitForFace) {
  const edit::Moment moment = edit_.At(playhead_);
  double             source = moment.source;
  if (moment.crossing) {
    const edit::Piece& before = edit_.Pieces()[static_cast<std::size_t>(moment.piece - 1)];
    const edit::Piece& after = edit_.Pieces()[static_cast<std::size_t>(moment.piece)];
    source = moment.through < 0.5 ? before.to : after.from;
  }
  xr::Body  body;
  const int frame = recording_.FrameAt(source);
  if (recording_.FrameCount() > 0) {
    body = smoother_.View(recording_.FrameRecord(std::max(frame, 0)).view, std::max(frame, 0),
                          SmoothingAt(source))
               .body;
  }

  // The screen: the canvas as the headset showed it, at the window's size --
  // twice, over black and over white, for its background to be taken away.
  for (Target* screen : {&screen_, &screenWhite_}) {
    EnsureTarget(screen, screenWidth_, screenHeight_);
    RenderTexture2D canvas = screen->resolved;
    if (screen->msaa.framebuffer != 0) canvas.id = screen->msaa.framebuffer;
    app.SetBackdrop(screen == &screen_ ? BLACK : WHITE, /*grid=*/false);
    // A volume stands in the room, in front of its window: drawn there, from
    // the phone, and not on the screen as well.
    app.SetSolidsStanding(body.head);
    OuterTarget() = &canvas;
    BeginTextureMode(canvas);
    app.Draw();
    EndTextureMode();
    OuterTarget() = nullptr;
    app.SetSolidsStanding(false);
    if (screen->msaa.framebuffer != 0) glext::Resolve(screen->msaa, screen->resolved.id);
  }
  app.SetBackdrop(kCanvasBg, /*grid=*/true);
  if (body.head) LookAround(body, source, app);

  // The frame: the phone's picture, as wide as the frame lets it be; then what
  // was in the headset, from where the phone was.
  RenderTexture2D into = target.resolved;
  if (target.msaa.framebuffer != 0) into.id = target.msaa.framebuffer;
  OuterTarget() = &into;
  BeginTextureMode(into);
  ClearBackground(BLACK);
  const float fw = static_cast<float>(target.width), fh = static_cast<float>(target.height);
  const float aspect = static_cast<float>(matchAspect_);
  float       vw = fw, vh = fw / aspect;
  if (vh > fh) {
    vh = fh;
    vw = fh * aspect;
  }
  const Rectangle video = {(fw - vw) * 0.5f, (fh - vh) * 0.5f, vw, vh};
  // **Seen from behind the screen, the whole frame is mirrored**: the canvas
  // then reads the right way round, and moves as the laser and the volumes
  // do, since they are mirrored with it. (Turning only the canvas round once
  // made it move against them.) You are mirrored too, as in a mirror.
  bool mirrored = false;
  if (body.head) {
    double where[3];
    match_.Position(where);
    const Vector3 phone = {static_cast<float>(where[0]), static_cast<float>(where[1]),
                           static_cast<float>(where[2])};
    mirrored = Vector3DotProduct(Vector3Subtract(phone, At(body.screen.position)),
                                 Turn(body.screen, {0.0f, 0.0f, 1.0f})) < 0.0f;
  }
  FaceFrame(source + cameraOffset_ + lag_, waitForFace);
  if (faceTexture_.id != 0 && faceStream_ != nullptr && faceStream_->HaveFrame()) {
    const float width = static_cast<float>(faceTexture_.width);
    DrawTexturePro(faceTexture_, {0.0f, 0.0f, mirrored ? -width : width, static_cast<float>(faceTexture_.height)},
                   video, {0.0f, 0.0f}, 0.0f, WHITE);
  }
  if (body.head) DrawMixed(app, body, video, target.width, target.height, mirrored);
  EndTextureMode();
  OuterTarget() = nullptr;
  if (target.msaa.framebuffer != 0) glext::Resolve(target.msaa, target.resolved.id);
}

void Editor::DrawMixed(App& app, const xr::Body& body, Rectangle video, int frameWidth,
                       int frameHeight, bool mirrored) {
  // **The phone as GL wants a camera**: looking down its -z with y up. The
  // match is the other way about on both -- down +z, y down the picture -- so
  // those two rows of its turn and its place change sign.
  const float near = 0.05f, far = 50.0f;
  float       projection[16] = {};
  projection[0] = static_cast<float>(2.0 * match_.fx);
  projection[5] = static_cast<float>(2.0 * match_.fy);
  projection[8] = static_cast<float>(1.0 - 2.0 * match_.cx);
  projection[9] = static_cast<float>(2.0 * match_.cy - 1.0);
  projection[10] = -(far + near) / (far - near);
  projection[11] = -1.0f;
  projection[14] = -2.0f * far * near / (far - near);
  // Mirrored: x in the picture the other way, about the picture's middle,
  // which the viewport is.
  if (mirrored) {
    projection[0] = -projection[0];
    projection[8] = -projection[8];
  }
  float        view[16] = {};
  const double sign[3] = {1.0, -1.0, -1.0};
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) view[c * 4 + r] = static_cast<float>(sign[r] * match_.rotation[r * 3 + c]);
    view[12 + r] = static_cast<float>(sign[r] * match_.translation[r]);
  }
  view[15] = 1.0f;
  double where[3];
  match_.Position(where);
  const Vector3 camera = {static_cast<float>(where[0]), static_cast<float>(where[1]),
                          static_cast<float>(where[2])};

  rlDrawRenderBatchActive();
  rlViewport(static_cast<int>(video.x), frameHeight - static_cast<int>(video.y + video.height),
             static_cast<int>(video.width), static_cast<int>(video.height));
  rlMatrixMode(RL_PROJECTION);
  rlPushMatrix();
  rlLoadIdentity();
  rlMultMatrixf(projection);
  rlMatrixMode(RL_MODELVIEW);
  rlLoadIdentity();
  rlMultMatrixf(view);
  rlDisableBackfaceCulling();

  const Vector3 centre = At(body.screen.position);
  const Vector3 across = Turn(body.screen, {1.0f, 0.0f, 0.0f});
  const Vector3 up = Turn(body.screen, {0.0f, 1.0f, 0.0f});
  const Vector3 normal = Turn(body.screen, {0.0f, 0.0f, 1.0f});
  const float   hw = body.screenSize[0] * 0.5f, hh = body.screenSize[1] * 0.5f;
  const auto corner = [&](float x, float y) {
    return Vector3Add(centre, Vector3Add(Vector3Scale(across, x * hw), Vector3Scale(up, y * hh)));
  };
  const auto drawScreen = [&] {
    // As it stood: seen from behind, mirror writing -- which the frame's own
    // mirroring turns round.
    const float   left = 0.0f, right = 1.0f;
    const Vector3 a = corner(-1.0f, -1.0f), b = corner(1.0f, -1.0f), c = corner(1.0f, 1.0f),
                  d = corner(-1.0f, 1.0f);
    BeginShaderMode(matteShader_);
    BeginBlendMode(BLEND_ALPHA_PREMULTIPLY);
    rlSetTexture(screen_.resolved.texture.id);
    // After anything that might flush the batch: a flush lets go of the
    // textures beyond the first.
    SetShaderValueTexture(matteShader_, matteWhiteLoc_, screenWhite_.resolved.texture);
    rlBegin(RL_QUADS);
    rlColor4ub(255, 255, 255, 255);
    rlTexCoord2f(left, 0.0f);
    rlVertex3f(a.x, a.y, a.z);
    rlTexCoord2f(right, 0.0f);
    rlVertex3f(b.x, b.y, b.z);
    rlTexCoord2f(right, 1.0f);
    rlVertex3f(c.x, c.y, c.z);
    rlTexCoord2f(left, 1.0f);
    rlVertex3f(d.x, d.y, d.z);
    rlEnd();
    rlSetTexture(0);
    rlDrawRenderBatchActive();
    EndBlendMode();
    EndShaderMode();
  };
  Vector3   from{}, to{};
  bool      onScreen = false;
  const bool laser = Laser(body, &from, &to, &onScreen);
  const auto drawLaser = [&] {
    const Vector3 middle = Vector3Scale(Vector3Add(from, to), 0.5f);
    const Vector3 side = Vector3Scale(
        Vector3Normalize(Vector3CrossProduct(Vector3Subtract(to, from), Vector3Subtract(camera, middle))),
        kBeamHalfWidth);
    const Color beam = {190, 230, 255, 215};
    DrawTriangle3D(Vector3Subtract(from, side), Vector3Add(from, side), Vector3Add(to, side), beam);
    DrawTriangle3D(Vector3Subtract(from, side), Vector3Add(to, side), Vector3Subtract(to, side), beam);
    if (onScreen) DrawSphereEx(to, 0.006f, 10, 10, WHITE);
  };
  const Vector3 head = At(body.headPose.position);
  const Vector3 facing = Turn(body.headPose, {0.0f, 0.0f, -1.0f});
  const bool    eyesShow = eyeShader_.id != 0 &&
                        Vector3DotProduct(facing, Vector3Subtract(camera, head)) > 0.0f;
  const auto drawEyes = [&] {
    // Lids a little lowered, as eyes at rest are, and a blink now and then.
    float lid = kRestingLid;
    for (const double start : blinks_) {
      const double into = gazeTime_ - start;
      if (into >= 0.0 && into < kBlinkLength) {
        lid = std::max(lid, static_cast<float>(std::sin(3.14159265 * into / kBlinkLength)));
      }
    }
    // The headset's axes: x right, y up, z back.
    const Vector3 right = Turn(body.headPose, {1.0f, 0.0f, 0.0f});
    const Vector3 upward = Turn(body.headPose, {0.0f, 1.0f, 0.0f});
    const Vector3 back = Turn(body.headPose, {0.0f, 0.0f, 1.0f});
    const auto    at = [&](const char* name) { return GetShaderLocation(eyeShader_, name); };
    const auto    three = [&](const char* name, Vector3 v) {
      const float value[3] = {v.x, v.y, v.z};
      SetShaderValue(eyeShader_, at(name), value, SHADER_UNIFORM_VEC3);
    };
    BeginShaderMode(eyeShader_);
    three("viewer", camera);
    three("origin", head);
    three("axisX", right);
    three("axisY", upward);
    three("axisZ", back);
    three("boxLow", {-kHeadsetHalfWide, kHeadsetUp - kHeadsetHalfTall, -kHeadsetFront});
    three("boxHigh", {kHeadsetHalfWide, kHeadsetUp + kHeadsetHalfTall, kHeadsetBack});
    for (int i = 0; i < 2; ++i) {
      three(i == 0 ? "eye0" : "eye1", {i == 0 ? -kEyeApart : kEyeApart, kEyeUp, 0.0f});
      // Where it looks: ahead, turned towards what it looks at as far as the
      // pupil has got (pupils_, -1 to 1 across and up).
      three(i == 0 ? "gaze0" : "gaze1",
            Vector3Normalize({pupils_[i][0] * 0.55f, pupils_[i][1] * 0.55f, -1.0f}));
    }
    const float radius = kEyeRadius;
    SetShaderValue(eyeShader_, at("radius"), &radius, SHADER_UNIFORM_FLOAT);
    SetShaderValue(eyeShader_, at("lid"), &lid, SHADER_UNIFORM_FLOAT);
    // Its open front, in the room.
    const auto corner = [&](float x, float y) {
      return Vector3Add(head, Vector3Add(Vector3Add(Vector3Scale(right, x), Vector3Scale(upward, kHeadsetUp + y)),
                                         Vector3Scale(back, -kHeadsetFront)));
    };
    const Vector3 a = corner(-kHeadsetHalfWide, -kHeadsetHalfTall), b = corner(kHeadsetHalfWide, -kHeadsetHalfTall),
                  d = corner(kHeadsetHalfWide, kHeadsetHalfTall), e = corner(-kHeadsetHalfWide, kHeadsetHalfTall);
    rlBegin(RL_QUADS);
    rlColor4ub(255, 255, 255, 255);
    rlVertex3f(a.x, a.y, a.z);
    rlVertex3f(b.x, b.y, b.z);
    rlVertex3f(d.x, d.y, d.z);
    rlVertex3f(e.x, e.y, e.z);
    rlEnd();
    rlDrawRenderBatchActive();
    EndShaderMode();
  };

  // **The volumes, standing in front of their windows** (solid.h), seen from
  // the phone: each its own box's cloud along the phone's rays, over the part of
  // the picture its corners cover, and its twelve edges.
  std::vector<xr::Solid> solids;
  app.Solids(&solids);
  std::vector<solid::Standing> standing(solids.size());
  for (std::size_t k = 0; k < solids.size(); ++k) {
    standing[k] = solid::Stand(solids[k], body.screen, body.screenSize[0], body.screenSize[1],
                               screenWidth_, screenHeight_);
  }
  const auto drawSolid = [&](std::size_t k) {
    const solid::Standing& at = standing[k];
    const double*          r = match_.rotation;
    // Where the corners land in the picture, in fractions of it, down being
    // down; all of it if one is beside or behind the phone.
    double u0 = 1.0, u1 = 0.0, v0 = 1.0, v1 = 0.0;
    bool   whole = false;
    for (int c = 0; c < 8 && !whole; ++c) {
      float p[3];
      solid::Corner(at, c, p);
      double cam[3];
      for (int i = 0; i < 3; ++i) {
        cam[i] = r[i * 3] * p[0] + r[i * 3 + 1] * p[1] + r[i * 3 + 2] * p[2] + match_.translation[i];
      }
      if (cam[2] < 0.01) { whole = true; break; }
      const double u = match_.fx * cam[0] / cam[2] + match_.cx;
      const double v = match_.fy * cam[1] / cam[2] + match_.cy;
      u0 = std::min(u0, u);
      u1 = std::max(u1, u);
      v0 = std::min(v0, v);
      v1 = std::max(v1, v);
    }
    if (whole) { u0 = 0.0; u1 = 1.0; v0 = 0.0; v1 = 1.0; }
    u0 = std::clamp(u0, 0.0, 1.0);
    u1 = std::clamp(u1, 0.0, 1.0);
    v0 = std::clamp(v0, 0.0, 1.0);
    v1 = std::clamp(v1, 0.0, 1.0);
    // In the frame's pixels, and back, so the film lands on whole pixels --
    // mirrored, the picture's u is one less the frame's.
    const auto across = [&](double u) { return mirrored ? 1.0 - u : u; };
    const double x0 = std::floor(video.x + std::min(across(u0), across(u1)) * video.width);
    const double x1 = std::ceil(video.x + std::max(across(u0), across(u1)) * video.width);
    const double y0 = std::floor(video.y + v0 * video.height), y1 = std::ceil(video.y + v1 * video.height);
    if (x1 <= x0 || y1 <= y0) return;
    u0 = mirrored ? 1.0 - (x1 - video.x) / video.width : (x0 - video.x) / video.width;
    u1 = mirrored ? 1.0 - (x0 - video.x) / video.width : (x1 - video.x) / video.width;
    v0 = (y0 - video.y) / video.height;
    v1 = (y1 - video.y) / video.height;
    // The phone's rays through the rectangle's right edge, top edge and
    // middle, in its own axes (down +z, y down the picture), then the room's.
    // Mirrored, the frame's right edge is the picture's left.
    const double right[3] = {(mirrored ? -1.0 : 1.0) * (u1 - u0) * 0.5 / match_.fx, 0.0, 0.0};
    const double up[3] = {0.0, -(v1 - v0) * 0.5 / match_.fy, 0.0};
    const double ahead[3] = {((u0 + u1) * 0.5 - match_.cx) / match_.fx,
                             ((v0 + v1) * 0.5 - match_.cy) / match_.fy, 1.0};
    const auto toRoom = [&](const double v[3], float out[3]) {
      for (int i = 0; i < 3; ++i) {
        out[i] = static_cast<float>(r[i] * v[0] + r[3 + i] * v[1] + r[6 + i] * v[2]);
      }
    };
    float roomRight[3], roomUp[3], roomAhead[3];
    toRoom(right, roomRight);
    toRoom(up, roomUp);
    toRoom(ahead, roomAhead);
    const float eye[3] = {camera.x, camera.y, camera.z};
    xr::SolidView view;
    view.solid = static_cast<int>(k);
    view.x = static_cast<int>(x0);
    view.y = static_cast<int>(y0);
    view.width = static_cast<int>(x1 - x0);
    view.height = static_cast<int>(y1 - y0);
    solid::ToCube(at, eye, roomRight, roomUp, roomAhead, &view);
    app.DrawSolids(frameWidth, frameHeight, {view});
    // Back to the phone's part of the frame for what comes after.
    rlViewport(static_cast<int>(video.x), frameHeight - static_cast<int>(video.y + video.height),
               static_cast<int>(video.width), static_cast<int>(video.height));
    for (const auto& edge : solid::kEdges) {
      float a[3], b[3];
      solid::Corner(at, edge[0], a);
      solid::Corner(at, edge[1], b);
      DrawLine3D({a[0], a[1], a[2]}, {b[0], b[1], b[2]}, {0, 0, 0, 128});
    }
    rlDrawRenderBatchActive();
  };

  // Far to near from the phone, so nearer things are drawn over farther ones.
  struct Thing {
    float       distance;
    int         kind;   // 0 the screen, 1 the laser, 2 the eyes, 3 a volume
    std::size_t which = 0;
  };
  std::vector<Thing> things = {{Vector3Distance(camera, centre), 0}};
  if (laser) things.push_back({Vector3Distance(camera, Vector3Scale(Vector3Add(from, to), 0.5f)), 1});
  if (eyesShow) things.push_back({Vector3Distance(camera, head), 2});
  for (std::size_t k = 0; k < standing.size(); ++k) {
    if (!standing[k].stands) continue;
    const Vector3 middle = {standing[k].centre[0], standing[k].centre[1], standing[k].centre[2]};
    things.push_back({Vector3Distance(camera, middle), 3, k});
  }
  std::sort(things.begin(), things.end(),
            [](const Thing& a, const Thing& b) { return a.distance > b.distance; });
  for (const Thing& thing : things) {
    if (thing.kind == 0) drawScreen();
    if (thing.kind == 1) drawLaser();
    if (thing.kind == 2) drawEyes();
    if (thing.kind == 3) drawSolid(thing.which);
  }

  rlDrawRenderBatchActive();
  rlEnableBackfaceCulling();
  rlMatrixMode(RL_PROJECTION);
  rlPopMatrix();
  rlMatrixMode(RL_MODELVIEW);
  rlLoadIdentity();
  rlViewport(0, 0, static_cast<int>(rlGetFramebufferWidth()), static_cast<int>(rlGetFramebufferHeight()));
}

}  // namespace sb
