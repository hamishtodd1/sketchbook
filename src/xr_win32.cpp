// VR on Windows: OpenXR, drawn with the window's own OpenGL context.
//
// What the headset is given each frame, back to front:
//   - the passthrough (XR_FB_passthrough), the room as the headset's cameras
//     see it -- the runtime composites it, and the app never sees a pixel;
//   - the screen, a quad layer holding a copy of the window's frame, standing
//     where Recentre put it;
//   - a projection layer per eye with nothing in it but the smiley where the
//     camera is, the laser, and the dot where it meets the screen --
//     transparent everywhere else.
// The screen is a quad layer rather than something drawn into the eyes so the
// compositor samples it once, at the headset's own resolution: text stays as
// sharp as the headset can show it.
//
// Win32, so no raylib header: <windows.h> and raylib both declare Rectangle,
// CloseWindow and ShowCursor (glext_win32.cpp says the same).
#include "xr.h"

// OpenXR's own idiom is `XrThing thing{XR_TYPE_THING};`, the rest zero -- which
// is exactly what this warning is about.
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <unknwn.h>   // IUnknown, which openxr_platform.h names and the lean header leaves out
#include <GL/gl.h>
#include <GL/glext.h>

#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_OPENGL
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <type_traits>
#include <vector>

namespace sb::xr {
namespace {

// --- a little vector algebra -------------------------------------------------

struct V3 {
  float x = 0.0f, y = 0.0f, z = 0.0f;
};
V3    operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3    operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3    operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3    Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Length(V3 a) { return std::sqrt(Dot(a, a)); }
V3    Normalised(V3 a) {
  const float n = Length(a);
  return n > 1e-6f ? a * (1.0f / n) : V3{0.0f, 0.0f, -1.0f};
}
V3 From(const XrVector3f& v) { return {v.x, v.y, v.z}; }
XrVector3f To(V3 v) { return {v.x, v.y, v.z}; }

// A unit quaternion turning `v`.
V3 Rotate(const XrQuaternionf& q, V3 v) {
  const V3 u{q.x, q.y, q.z};
  const V3 t = Cross(u, v) * 2.0f;
  return v + t * q.w + Cross(u, t);
}
XrQuaternionf Conjugate(const XrQuaternionf& q) { return {-q.x, -q.y, -q.z, q.w}; }

// Column-major, as GL takes it.
struct M4 {
  float m[16] = {};
};
M4 Multiply(const M4& a, const M4& b) {
  M4 r;
  for (int c = 0; c < 4; ++c) {
    for (int row = 0; row < 4; ++row) {
      float s = 0.0f;
      for (int k = 0; k < 4; ++k) s += a.m[k * 4 + row] * b.m[c * 4 + k];
      r.m[c * 4 + row] = s;
    }
  }
  return r;
}
// What OpenXR's field of view means for GL: asymmetric, and its own per eye.
M4 Projection(const XrFovf& fov, float nearZ, float farZ) {
  const float l = std::tan(fov.angleLeft), r = std::tan(fov.angleRight);
  const float u = std::tan(fov.angleUp), d = std::tan(fov.angleDown);
  M4 p;
  p.m[0] = 2.0f / (r - l);
  p.m[5] = 2.0f / (u - d);
  p.m[8] = (r + l) / (r - l);
  p.m[9] = (u + d) / (u - d);
  p.m[10] = -(farZ + nearZ) / (farZ - nearZ);
  p.m[11] = -1.0f;
  p.m[14] = -2.0f * farZ * nearZ / (farZ - nearZ);
  return p;
}
// The room as seen from an eye: the inverse of where the eye is.
M4 ViewOf(const XrPosef& eye) {
  const XrQuaternionf inverse = Conjugate(eye.orientation);
  const V3 x = Rotate(inverse, {1.0f, 0.0f, 0.0f});
  const V3 y = Rotate(inverse, {0.0f, 1.0f, 0.0f});
  const V3 z = Rotate(inverse, {0.0f, 0.0f, 1.0f});
  const V3 t = Rotate(inverse, From(eye.position)) * -1.0f;
  M4 v;
  v.m[0] = x.x; v.m[1] = x.y; v.m[2] = x.z;
  v.m[4] = y.x; v.m[5] = y.y; v.m[6] = y.z;
  v.m[8] = z.x; v.m[9] = z.y; v.m[10] = z.z;
  v.m[12] = t.x; v.m[13] = t.y; v.m[14] = t.z;
  v.m[15] = 1.0f;
  return v;
}

// --- the GL entry points past 1.1 --------------------------------------------

struct Gl {
  PFNGLGENFRAMEBUFFERSPROC          GenFramebuffers = nullptr;
  PFNGLDELETEFRAMEBUFFERSPROC       DeleteFramebuffers = nullptr;
  PFNGLBINDFRAMEBUFFERPROC          BindFramebuffer = nullptr;
  PFNGLFRAMEBUFFERTEXTURE2DPROC     FramebufferTexture2D = nullptr;
  PFNGLBLITFRAMEBUFFERPROC          BlitFramebuffer = nullptr;
  PFNGLCREATESHADERPROC             CreateShader = nullptr;
  PFNGLSHADERSOURCEPROC             ShaderSource = nullptr;
  PFNGLCOMPILESHADERPROC            CompileShader = nullptr;
  PFNGLGETSHADERIVPROC              GetShaderiv = nullptr;
  PFNGLDELETESHADERPROC             DeleteShader = nullptr;
  PFNGLCREATEPROGRAMPROC            CreateProgram = nullptr;
  PFNGLATTACHSHADERPROC             AttachShader = nullptr;
  PFNGLLINKPROGRAMPROC              LinkProgram = nullptr;
  PFNGLGETPROGRAMIVPROC             GetProgramiv = nullptr;
  PFNGLDELETEPROGRAMPROC            DeleteProgram = nullptr;
  PFNGLUSEPROGRAMPROC               UseProgram = nullptr;
  PFNGLGETUNIFORMLOCATIONPROC       GetUniformLocation = nullptr;
  PFNGLUNIFORMMATRIX4FVPROC         UniformMatrix4fv = nullptr;
  PFNGLUNIFORM4FPROC                Uniform4f = nullptr;
  PFNGLUNIFORM1FPROC                Uniform1f = nullptr;
  PFNGLUNIFORM2FPROC                Uniform2f = nullptr;
  PFNGLUNIFORM3FPROC                Uniform3f = nullptr;
  PFNGLGENVERTEXARRAYSPROC          GenVertexArrays = nullptr;
  PFNGLDELETEVERTEXARRAYSPROC       DeleteVertexArrays = nullptr;
  PFNGLBINDVERTEXARRAYPROC          BindVertexArray = nullptr;
  PFNGLGENBUFFERSPROC               GenBuffers = nullptr;
  PFNGLDELETEBUFFERSPROC            DeleteBuffers = nullptr;
  PFNGLBINDBUFFERPROC               BindBuffer = nullptr;
  PFNGLBUFFERDATAPROC               BufferData = nullptr;
  PFNGLVERTEXATTRIBPOINTERPROC      VertexAttribPointer = nullptr;
  PFNGLENABLEVERTEXATTRIBARRAYPROC  EnableVertexAttribArray = nullptr;
  PFNGLBLENDFUNCSEPARATEPROC        BlendFuncSeparate = nullptr;
  PFNGLBLENDEQUATIONSEPARATEPROC    BlendEquationSeparate = nullptr;

  bool Load() {
    const auto get = [](auto* to, const char* name) {
      *to = reinterpret_cast<std::remove_pointer_t<decltype(to)>>(
          reinterpret_cast<void*>(wglGetProcAddress(name)));
      return *to != nullptr;
    };
    return get(&GenFramebuffers, "glGenFramebuffers") &&
           get(&DeleteFramebuffers, "glDeleteFramebuffers") &&
           get(&BindFramebuffer, "glBindFramebuffer") &&
           get(&FramebufferTexture2D, "glFramebufferTexture2D") &&
           get(&BlitFramebuffer, "glBlitFramebuffer") && get(&CreateShader, "glCreateShader") &&
           get(&ShaderSource, "glShaderSource") && get(&CompileShader, "glCompileShader") &&
           get(&GetShaderiv, "glGetShaderiv") && get(&DeleteShader, "glDeleteShader") &&
           get(&CreateProgram, "glCreateProgram") && get(&AttachShader, "glAttachShader") &&
           get(&LinkProgram, "glLinkProgram") && get(&GetProgramiv, "glGetProgramiv") &&
           get(&DeleteProgram, "glDeleteProgram") && get(&UseProgram, "glUseProgram") &&
           get(&GetUniformLocation, "glGetUniformLocation") &&
           get(&UniformMatrix4fv, "glUniformMatrix4fv") && get(&Uniform4f, "glUniform4f") &&
           get(&Uniform1f, "glUniform1f") && get(&Uniform2f, "glUniform2f") &&
           get(&Uniform3f, "glUniform3f") && get(&GenVertexArrays, "glGenVertexArrays") &&
           get(&DeleteVertexArrays, "glDeleteVertexArrays") &&
           get(&BindVertexArray, "glBindVertexArray") && get(&GenBuffers, "glGenBuffers") &&
           get(&DeleteBuffers, "glDeleteBuffers") && get(&BindBuffer, "glBindBuffer") &&
           get(&BufferData, "glBufferData") && get(&VertexAttribPointer, "glVertexAttribPointer") &&
           get(&EnableVertexAttribArray, "glEnableVertexAttribArray") &&
           get(&BlendFuncSeparate, "glBlendFuncSeparate") &&
           get(&BlendEquationSeparate, "glBlendEquationSeparate");
  }
};

// The laser, and the dot where it meets the screen: thin quads facing the eye,
// their edges coverage worked out in the shader, so they are smooth without a
// multisampled target. Colour comes out premultiplied, which is how the layer
// is declared.
const char* kLaserVertex = R"(#version 330
layout(location = 0) in vec3 position;
layout(location = 1) in vec2 local;
uniform mat4 viewProjection;
out vec2 across;
void main() {
  across = local;
  gl_Position = viewProjection * vec4(position, 1.0);
}
)";
const char* kLaserFragment = R"(#version 330
in vec2 across;
uniform vec4 colour;
uniform float disk;   // 1 for the dot, 0 for the beam
out vec4 fragColor;
void main() {
  // The beam's edge is across it; the dot's is round. `across.y` runs along
  // the beam, which fades towards its far end.
  float d = disk > 0.5 ? length(across) : abs(across.x);
  float coverage = clamp((1.0 - d) / max(fwidth(d), 1e-4), 0.0, 1.0);
  float fade = disk > 0.5 ? 1.0 : mix(1.0, 0.35, across.y);
  float a = colour.a * coverage * fade;
  fragColor = vec4(colour.rgb * a, a);
}
)";

// **The smiley**, where the camera filming you is: a sphere drawn on a quad
// facing the eye, the ray through each pixel met with it here, so it is round
// and lit from every side with no mesh. Its face is painted on in its own
// coordinates -- eyes, eyebrows, a mouth that is a smile or an "o" -- and turns
// to the head. Where the screen stands between the eye and it, it is hidden,
// except through the screen's hole. Every edge is coverage.
const char* kSmileyVertex = R"(#version 330
layout(location = 0) in vec3 position;
uniform mat4 viewProjection;
out vec3 world;
void main() {
  world = position;
  gl_Position = viewProjection * vec4(position, 1.0);
}
)";
const char* kSmileyFragment = R"(#version 330
in vec3 world;
uniform vec3 eye, centre, faceRight, faceUp, faceForward;
uniform float radius, mouthO, browRaise;
uniform vec3 screenCentre, screenRight, screenUp, screenNormal;
uniform vec2 screenHalf, hole;   // the hole's centre on the screen, in metres
uniform float holeRadius;        // 0 for none
out vec4 fragColor;

// How much of a pixel is inside, from a distance that is negative inside.
float cover(float d) { return clamp(0.5 - d / max(fwidth(d), 1e-6), 0.0, 1.0); }
float ellipse(vec2 p, vec2 c, vec2 r) { return (length((p - c) / r) - 1.0) * min(r.x, r.y); }
float segment(vec2 p, vec2 a, vec2 b) {
  vec2 pa = p - a, ba = b - a;
  return length(pa - ba * clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0));
}

void main() {
  vec3 dir = normalize(world - eye);
  vec3 oc = eye - centre;
  float b = dot(oc, dir);
  float closest = sqrt(max(dot(oc, oc) - b * b, 0.0));
  float inside = cover(closest - radius);
  float t = -b - sqrt(max(radius * radius - closest * closest, 0.0));
  vec3 p = eye + dir * t;
  vec3 n = normalize(p - centre);
  vec2 f = vec2(dot(n, faceRight), dot(n, faceUp));
  float front = clamp(dot(n, faceForward) * 8.0, 0.0, 1.0);

  vec3 light = normalize(faceUp * 0.7 + faceForward * 0.9 + faceRight * 0.3);
  vec3 colour = vec3(1.0, 0.78, 0.12) * (0.4 + 0.6 * max(dot(n, light), 0.0));

  // Eyes, with a glint; eyebrows that lift; a smile or an "o".
  float eyes = min(ellipse(f, vec2(-0.28, 0.17), vec2(0.075, 0.13)),
                   ellipse(f, vec2(0.28, 0.17), vec2(0.075, 0.13)));
  float glint = min(length(f - vec2(-0.255, 0.22)), length(f - vec2(0.305, 0.22))) - 0.022;
  float lift = 0.38 + 0.11 * browRaise;
  float brows = min(segment(f, vec2(-0.40, lift), vec2(-0.17, lift + 0.01)),
                    segment(f, vec2(0.40, lift), vec2(0.17, lift + 0.01))) - 0.032;
  vec2 arc = f - vec2(0.0, 0.12);
  float angle = clamp(atan(arc.y, arc.x), -1.5708 - 0.8, -1.5708 + 0.8);
  float smile = length(arc - 0.46 * vec2(cos(angle), sin(angle))) - 0.04;
  float oh = ellipse(f, vec2(0.0, -0.32), vec2(0.10, 0.13));
  float ink = max(cover(eyes), max(cover(brows),
                  mix(cover(smile), cover(oh), mouthO))) * front;
  colour = mix(colour, vec3(0.22, 0.1, 0.04), ink);
  colour = mix(colour, vec3(1.0), cover(glint) * front);

  // Behind the screen, from this eye, it shows only through the hole.
  vec3 seg = p - eye;
  float denom = dot(seg, screenNormal);
  float s = abs(denom) > 1e-6 ? dot(screenCentre - eye, screenNormal) / denom : -1.0;
  vec3 q = eye + seg * s - screenCentre;
  vec2 l = vec2(dot(q, screenRight), dot(q, screenUp));
  vec2 beyond = abs(l) - screenHalf;
  float hidden = cover(max(beyond.x, beyond.y)) * step(0.0, s) * step(s, 1.0);
  if (holeRadius > 0.0) hidden *= 1.0 - cover(length(l - hole) - holeRadius);

  float a = inside * (1.0 - hidden);
  if (a <= 0.0) discard;
  fragColor = vec4(colour * a, a);
}
)";

// How the laser and the screen are sized, in metres.
constexpr float kScreenWidth = 1.2f;
constexpr float kScreenDistance = 1.0f;
constexpr float kScreenDrop = 0.1f;      // below the eyes, as a monitor sits
constexpr float kBeamHalfWidth = 0.0012f;
constexpr float kBeamReach = 2.0f;       // when it meets nothing
constexpr float kDotRadius = 0.006f;
// A pinch is the thumb's tip within this of the index finger's, and it lets go
// beyond the second: two thresholds, so it does not flicker at the boundary.
constexpr float kPinchOn = 0.020f;
constexpr float kPinchOff = 0.035f;
// How quickly the laser follows the finger, in seconds: a finger trembles, and
// a cursor that trembles with it cannot be put on anything small.
constexpr float kSmoothing = 0.045f;
// The smiley: about a phone across.
constexpr float kSmileyRadius = 0.06f;

// Something the smiley does now and then -- its mouth going to an "o", its
// eyebrows going up -- at random, so that talking to it looks like talking to
// somebody. Waits, holds, and eases between.
struct Twitch {
  float  value = 0.0f;
  bool   on = false;
  double next = -1.0;
  void Step(double now, float dt, std::mt19937& random, float waitLo, float waitHi,
            float holdLo, float holdHi) {
    const auto between = [&](float lo, float hi) {
      return std::uniform_real_distribution<float>(lo, hi)(random);
    };
    if (next < 0.0) next = now + between(waitLo, waitHi);
    if (now >= next) {
      on = !on;
      next = now + (on ? between(holdLo, holdHi) : between(waitLo, waitHi));
    }
    const float step = dt / 0.14f;   // a seventh of a second either way
    value = std::clamp(value + (on ? step : -step), 0.0f, 1.0f);
  }
  float Eased() const { return value * value * (3.0f - 2.0f * value); }
};

struct Eye {
  XrSwapchain                             swapchain = XR_NULL_HANDLE;
  std::vector<XrSwapchainImageOpenGLKHR>  images;
  int                                     width = 0, height = 0;
};

}  // namespace

struct Session::State {
  Gl gl;

  XrInstance  instance = XR_NULL_HANDLE;
  XrSystemId  system = XR_NULL_SYSTEM_ID;
  XrSession   session = XR_NULL_HANDLE;
  // The room: the headset's stage where it has one -- the floor of its
  // boundary, the same from one session to the next, so a place in it is worth
  // keeping -- and otherwise LOCAL, the head where it started. y up.
  XrSpace     room = XR_NULL_HANDLE;
  bool        roomLasts = false;
  XrSpace     head = XR_NULL_HANDLE;   // VIEW
  XrSessionState sessionState = XR_SESSION_STATE_UNKNOWN;
  bool        running = false;
  bool        lost = false;
  int64_t     format = 0;

  Eye eyes[2];
  XrView views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};

  // The screen: a swapchain the window's frame is copied into, and where it
  // stands.
  XrSwapchain                            screen = XR_NULL_HANDLE;
  std::vector<XrSwapchainImageOpenGLKHR> screenImages;
  int                                    screenW = 0, screenH = 0;
  XrPosef  screenPose{{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, -kScreenDistance}};
  float    screenHeight = kScreenWidth * 0.5625f;
  bool     placed = false;
  XrPosef  headPose{{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
  bool     headKnown = false;

  // The frame in flight.
  XrFrameState frame{XR_TYPE_FRAME_STATE};
  bool         frameBegun = false;

  // Passthrough, if the runtime gives it.
  PFN_xrCreatePassthroughFB       createPassthrough = nullptr;
  PFN_xrDestroyPassthroughFB      destroyPassthrough = nullptr;
  PFN_xrCreatePassthroughLayerFB  createPassthroughLayer = nullptr;
  PFN_xrDestroyPassthroughLayerFB destroyPassthroughLayer = nullptr;
  XrPassthroughFB                 passthrough = XR_NULL_HANDLE;
  XrPassthroughLayerFB            passthroughLayer = XR_NULL_HANDLE;
  // Without that, a runtime may show the room wherever the frame is left
  // transparent (Virtual Desktop's way).
  XrEnvironmentBlendMode          blendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
  // **Virtual Desktop shows the room by chroma key**: it offers no passthrough
  // layer and no ALPHA_BLEND, but swaps one colour, magenta unless changed, for
  // the cameras' picture. So behind everything is a magenta quad, held in front
  // of the eyes and far off; the screen and the laser are drawn over it.
  bool                            keyed = false;
  XrSwapchain                     key = XR_NULL_HANDLE;
  std::vector<XrSwapchainImageOpenGLKHR> keyImages;

  // The right hand, if the runtime tracks hands.
  PFN_xrCreateHandTrackerEXT  createHandTracker = nullptr;
  PFN_xrDestroyHandTrackerEXT destroyHandTracker = nullptr;
  PFN_xrLocateHandJointsEXT   locateHandJoints = nullptr;
  XrHandTrackerEXT            hand = XR_NULL_HANDLE;

  // Where the camera filming you is, and the smiley there.
  bool         cameraKnown = false;
  V3           camera;
  V3           fingertip;   // as tracked this frame, for putting the camera there
  bool         fingertipKnown = false;
  // The whole hand as tracked this frame, for a recording.
  XrHandJointLocationEXT joints[XR_HAND_JOINT_COUNT_EXT] = {};
  bool                   handKnown = false;
  int                    handState = -1;   // DIAG-HAND
  std::mt19937 random{std::random_device{}()};
  Twitch       mouth, brows;
  double       lastTime = -1.0;
  // Where the line from the head to the camera crosses the screen, in the
  // screen's own metres, and how big a hole there lets the camera be seen.
  bool  holed = false;
  float holeX = 0.0f, holeY = 0.0f, holeRadius = 0.0f;

  // **Both controllers point**, each with a laser of its own; the right hand's
  // index finger, while it is tracked, is the right one. There is one pointer:
  // whichever had a button pressed last holds it, and the other's laser is
  // drawn fainter. The trigger (or the pinch) is the left button, the side
  // button the right, and both side buttons at once are a pinch-to-zoom.
  XrActionSet controls = XR_NULL_HANDLE;
  XrAction    aimAction = XR_NULL_HANDLE;
  XrAction    triggerAction = XR_NULL_HANDLE;
  XrAction    sideAction = XR_NULL_HANDLE;
  XrPath      handPaths[2] = {XR_NULL_PATH, XR_NULL_PATH};   // left, right
  bool        controlsReady = false;   // every step of making them succeeded
  // Frames the head has been tracked for. The screen is put in front of it
  // only once that has settled: the first poses a runtime gives can be from
  // before it knows where the head is -- the floor, once.
  int         headFrames = 0;

  static constexpr int kLeft = 0, kRight = 1;
  struct Ray {
    XrSpace aimSpace = XR_NULL_HANDLE;
    // **The laser holds still while the trigger is being pulled.** Pulling it
    // jerks the controller, and a knob is a few millimetres across: the click
    // lands where the laser was when the pull began, and the laser goes on
    // following the controller once the press has been made.
    bool holding = false;
    bool wasSteadying = false;
    V3   heldOrigin, heldDirection;
    // The laser, smoothed, and what it met.
    bool laser = false;
    V3   origin, direction{0.0f, 0.0f, -1.0f};
    V3   end;
    bool dot = false;
    bool pinched = false;   // the trigger, or the pinch
    bool side = false;      // the side button
    // Where it meets the screen's plane, in the window's pixels.
    bool  aimed = false, onScreen = false;
    float x = 0.0f, y = 0.0f;
  };
  Ray rays[2];
  int active = kRight;

  // GL.
  GLuint framebuffer = 0;
  GLuint program = 0;
  GLint  viewProjectionAt = -1, colourAt = -1, diskAt = -1;
  GLuint vertexArray = 0, buffer = 0;
  GLuint smiley = 0;
  std::map<std::string, GLint> smileyAt;   // its uniforms, by name

  bool Fail(XrResult result, const char* what, std::string* error) const {
    if (XR_SUCCEEDED(result)) return false;
    char text[XR_MAX_RESULT_STRING_SIZE] = {};
    if (instance != XR_NULL_HANDLE) xrResultToString(instance, result, text);
    if (error != nullptr) *error = std::string(what) + " failed: " + (text[0] ? text : "error");
    return true;
  }

  template <typename Fn>
  bool Get(const char* name, Fn* to) {
    PFN_xrVoidFunction fn = nullptr;
    if (XR_FAILED(xrGetInstanceProcAddr(instance, name, &fn))) return false;
    *to = reinterpret_cast<Fn>(fn);
    return *to != nullptr;
  }

  GLuint Link(const char* vertexSource, const char* fragmentSource) {
    const auto compile = [&](GLenum kind, const char* source) {
      const GLuint shader = gl.CreateShader(kind);
      gl.ShaderSource(shader, 1, &source, nullptr);
      gl.CompileShader(shader);
      GLint ok = 0;
      gl.GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
      if (ok == 0) {
        gl.DeleteShader(shader);
        return GLuint{0};
      }
      return shader;
    };
    const GLuint vertex = compile(GL_VERTEX_SHADER, vertexSource);
    const GLuint fragment = compile(GL_FRAGMENT_SHADER, fragmentSource);
    GLuint       linked = 0;
    if (vertex != 0 && fragment != 0) {
      linked = gl.CreateProgram();
      gl.AttachShader(linked, vertex);
      gl.AttachShader(linked, fragment);
      gl.LinkProgram(linked);
      GLint ok = 0;
      gl.GetProgramiv(linked, GL_LINK_STATUS, &ok);
      if (ok == 0) {
        gl.DeleteProgram(linked);
        linked = 0;
      }
    }
    if (vertex != 0) gl.DeleteShader(vertex);
    if (fragment != 0) gl.DeleteShader(fragment);
    return linked;
  }

  bool MakeSmiley(std::string* error) {
    smiley = Link(kSmileyVertex, kSmileyFragment);
    if (smiley == 0) {
      *error = "the smiley's shader did not build";
      return false;
    }
    for (const char* name : {"viewProjection", "eye", "centre", "faceRight", "faceUp",
                             "faceForward", "radius", "mouthO", "browRaise", "screenCentre",
                             "screenRight", "screenUp", "screenNormal", "screenHalf", "hole",
                             "holeRadius"}) {
      smileyAt[name] = gl.GetUniformLocation(smiley, name);
    }
    return true;
  }

  bool MakeLaser(std::string* error) {
    const auto compile = [&](GLenum kind, const char* source) {
      const GLuint shader = gl.CreateShader(kind);
      gl.ShaderSource(shader, 1, &source, nullptr);
      gl.CompileShader(shader);
      GLint ok = 0;
      gl.GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
      if (ok == 0) {
        gl.DeleteShader(shader);
        return GLuint{0};
      }
      return shader;
    };
    const GLuint vertex = compile(GL_VERTEX_SHADER, kLaserVertex);
    const GLuint fragment = compile(GL_FRAGMENT_SHADER, kLaserFragment);
    if (vertex == 0 || fragment == 0) {
      if (vertex != 0) gl.DeleteShader(vertex);
      if (fragment != 0) gl.DeleteShader(fragment);
      *error = "the laser's shader did not compile";
      return false;
    }
    program = gl.CreateProgram();
    gl.AttachShader(program, vertex);
    gl.AttachShader(program, fragment);
    gl.LinkProgram(program);
    gl.DeleteShader(vertex);
    gl.DeleteShader(fragment);
    GLint linked = 0;
    gl.GetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked == 0) {
      *error = "the laser's shader did not link";
      return false;
    }
    viewProjectionAt = gl.GetUniformLocation(program, "viewProjection");
    colourAt = gl.GetUniformLocation(program, "colour");
    diskAt = gl.GetUniformLocation(program, "disk");
    gl.GenVertexArrays(1, &vertexArray);
    gl.GenBuffers(1, &buffer);
    gl.BindVertexArray(vertexArray);
    gl.BindBuffer(GL_ARRAY_BUFFER, buffer);
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), nullptr);
    gl.EnableVertexAttribArray(1);
    gl.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float),
                           reinterpret_cast<void*>(3 * sizeof(float)));
    gl.BindVertexArray(0);
    gl.BindBuffer(GL_ARRAY_BUFFER, 0);
    gl.GenFramebuffers(1, &framebuffer);
    return true;
  }

  bool MakeSwapchain(int width, int height, XrSwapchain* swapchain,
                     std::vector<XrSwapchainImageOpenGLKHR>* images, std::string* error) {
    XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    info.format = format;
    info.sampleCount = 1;
    info.width = static_cast<uint32_t>(width);
    info.height = static_cast<uint32_t>(height);
    info.faceCount = 1;
    info.arraySize = 1;
    info.mipCount = 1;
    if (Fail(xrCreateSwapchain(session, &info, swapchain), "xrCreateSwapchain", error)) return false;
    uint32_t count = 0;
    xrEnumerateSwapchainImages(*swapchain, 0, &count, nullptr);
    images->assign(count, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR});
    return !Fail(xrEnumerateSwapchainImages(
                     *swapchain, count, &count,
                     reinterpret_cast<XrSwapchainImageBaseHeader*>(images->data())),
                 "xrEnumerateSwapchainImages", error);
  }

  // The image to draw into this frame, attached to our framebuffer for
  // drawing; 0 if there is none.
  GLuint Acquire(XrSwapchain swapchain, const std::vector<XrSwapchainImageOpenGLKHR>& images) {
    uint32_t index = 0;
    if (XR_FAILED(xrAcquireSwapchainImage(swapchain, nullptr, &index))) return 0;
    XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait.timeout = XR_INFINITE_DURATION;
    if (XR_FAILED(xrWaitSwapchainImage(swapchain, &wait)) || index >= images.size()) {
      xrReleaseSwapchainImage(swapchain, nullptr);
      return 0;
    }
    const GLuint texture = images[index].image;
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer);
    gl.FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    return texture;
  }
  void Release(XrSwapchain swapchain) {
    gl.FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    xrReleaseSwapchainImage(swapchain, nullptr);
  }

  // Both controllers' aim, trigger and side button, bound for Touch
  // controllers and for the plainest controller there is (which has no side
  // button). Failing any of it leaves the hand.
  void MakeControls() {
    XrActionSetCreateInfo set{XR_TYPE_ACTION_SET_CREATE_INFO};
    std::strcpy(set.actionSetName, "pointing");
    std::strcpy(set.localizedActionSetName, "Pointing");
    if (XR_FAILED(xrCreateActionSet(instance, &set, &controls))) return;
    const auto path = [&](const char* name) {
      XrPath out = XR_NULL_PATH;
      xrStringToPath(instance, name, &out);
      return out;
    };
    handPaths[kLeft] = path("/user/hand/left");
    handPaths[kRight] = path("/user/hand/right");
    const auto action = [&](const char* name, const char* shown, XrActionType type, XrAction* out) {
      XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
      std::strcpy(info.actionName, name);
      std::strcpy(info.localizedActionName, shown);
      info.actionType = type;
      info.countSubactionPaths = 2;
      info.subactionPaths = handPaths;
      return XR_SUCCEEDED(xrCreateAction(controls, &info, out));
    };
    if (!action("aim", "Aim", XR_ACTION_TYPE_POSE_INPUT, &aimAction) ||
        !action("click", "Click", XR_ACTION_TYPE_FLOAT_INPUT, &triggerAction) ||
        !action("side", "Right button", XR_ACTION_TYPE_FLOAT_INPUT, &sideAction)) {
      return;
    }
    const auto suggest = [&](const char* profile,
                             const std::vector<XrActionSuggestedBinding>& bindings) -> XrResult {
      XrInteractionProfileSuggestedBinding suggested{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
      suggested.interactionProfile = path(profile);
      suggested.countSuggestedBindings = static_cast<uint32_t>(bindings.size());
      suggested.suggestedBindings = bindings.data();
      return xrSuggestInteractionProfileBindings(instance, &suggested);
    };
    const XrResult touch = suggest(
        "/interaction_profiles/oculus/touch_controller",
        {{aimAction, path("/user/hand/left/input/aim/pose")},
         {aimAction, path("/user/hand/right/input/aim/pose")},
         {triggerAction, path("/user/hand/left/input/trigger/value")},
         {triggerAction, path("/user/hand/right/input/trigger/value")},
         {sideAction, path("/user/hand/left/input/squeeze/value")},
         {sideAction, path("/user/hand/right/input/squeeze/value")}});
    const XrResult simple = suggest(
        "/interaction_profiles/khr/simple_controller",
        {{aimAction, path("/user/hand/left/input/aim/pose")},
         {aimAction, path("/user/hand/right/input/aim/pose")},
         {triggerAction, path("/user/hand/left/input/select/click")},
         {triggerAction, path("/user/hand/right/input/select/click")}});
    XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach.countActionSets = 1;
    attach.actionSets = &controls;
    const XrResult attached = xrAttachSessionActionSets(session, &attach);
    bool spaced = XR_SUCCEEDED(attached);
    for (int side = 0; side < 2 && spaced; ++side) {
      XrActionSpaceCreateInfo space{XR_TYPE_ACTION_SPACE_CREATE_INFO};
      space.action = aimAction;
      space.subactionPath = handPaths[side];
      space.poseInActionSpace = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
      spaced = XR_SUCCEEDED(xrCreateActionSpace(session, &space, &rays[side].aimSpace));
    }
    // DIAG-HAND: what the runtime made of it.
    std::fprintf(stderr, "VR: controller bindings %d %d, attached %d, aim spaces %d\n",
                 static_cast<int>(touch), static_cast<int>(simple), static_cast<int>(attached),
                 spaced ? 1 : 0);
    controlsReady = spaced;
  }

  // One hand's value of a trigger or a side button, 0 to 1.
  float Squeezed(XrAction action, int side) {
    XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
    get.action = action;
    get.subactionPath = handPaths[side];
    XrActionStateFloat state{XR_TYPE_ACTION_STATE_FLOAT};
    return XR_SUCCEEDED(xrGetActionStateFloat(session, &get, &state)) && state.isActive
               ? state.currentState
               : 0.0f;
  }

  // Where a controller points, and whether its trigger and side button are
  // in. False when it is not tracked.
  bool Controller(int side, V3* from, V3* along, bool* pressed, bool* steadying, bool* sided) {
    const Ray& ray = rays[side];
    XrSpaceLocation where{XR_TYPE_SPACE_LOCATION};
    if (ray.aimSpace == XR_NULL_HANDLE ||
        XR_FAILED(xrLocateSpace(ray.aimSpace, room, frame.predictedDisplayTime, &where)) ||
        (where.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) == 0 ||
        (where.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) == 0) {
      return false;
    }
    *from = From(where.pose.position);
    *along = Rotate(where.pose.orientation, {0.0f, 0.0f, -1.0f});
    // Two thresholds, as the pinch has, so they do not chatter; and a pull
    // begun.
    const float trigger = Squeezed(triggerAction, side);
    const float grip = Squeezed(sideAction, side);
    *pressed = ray.pinched ? trigger > 0.35f : trigger > 0.65f;
    *steadying = trigger > 0.08f;
    *sided = ray.side ? grip > 0.35f : grip > 0.65f;
    return true;
  }

  void Place() {
    // In front of the face, level: facing back along the way the head faces,
    // turned only about the vertical, so a head tilted while re-centring does
    // not tilt the screen.
    const V3 position = From(headPose.position);
    V3 forward = Rotate(headPose.orientation, {0.0f, 0.0f, -1.0f});
    forward.y = 0.0f;
    if (Length(forward) < 1e-3f) forward = {0.0f, 0.0f, -1.0f};
    forward = Normalised(forward);
    const V3 centre = position + forward * kScreenDistance + V3{0.0f, -kScreenDrop, 0.0f};
    // The quad shows its front along +z, which must face the viewer: -forward.
    const float yaw = std::atan2(-forward.x, -forward.z);
    screenPose.position = To(centre);
    screenPose.orientation = {0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f)};
    placed = true;
  }

  void Track(int width, int height, Pointer* pointer) {
    *pointer = {};
    bool synced = false;
    if (controlsReady) {
      const XrActiveActionSet activeSet{controls, XR_NULL_PATH};
      XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
      sync.countActiveActionSets = 1;
      sync.activeActionSets = &activeSet;
      synced = XR_SUCCEEDED(xrSyncActions(session, &sync));
    }
    const int before = active;
    for (int side = 0; side < 2; ++side) {
      Ray& ray = rays[side];
      V3   from, along;
      bool pressed = false, steadying = false, sided = false;
      const bool wasPinched = ray.pinched;
      const bool wasSided = ray.side;
      const bool found =
          (side == kRight && TrackHand(&from, &along, &pressed)) ||
          (synced && Controller(side, &from, &along, &pressed, &steadying, &sided));
      if (!found) {
        const XrSpace space = ray.aimSpace;
        ray = Ray{};
        ray.aimSpace = space;
        continue;
      }
      if (!steadying) {
        ray.holding = false;
      } else if (!ray.wasSteadying && ray.laser) {
        ray.heldOrigin = ray.origin;
        ray.heldDirection = ray.direction;
        ray.holding = true;
      }
      if (ray.holding && wasPinched && pressed) ray.holding = false;   // pressed a frame ago: let it move
      ray.wasSteadying = steadying;
      Aim(side, width, height, from, along, pressed, sided);
      // A button pressed takes the pointer.
      if ((pressed && !wasPinched) || (sided && !wasSided)) active = side;
    }
    // And one that has gone out of sight leaves it to the other.
    if (!rays[active].laser && rays[1 - active].laser) active = 1 - active;

    const Ray& held = rays[active];
    const Ray& other = rays[1 - active];
    pointer->aimed = held.aimed;
    pointer->onScreen = held.onScreen;
    pointer->x = held.x;
    pointer->y = held.y;
    pointer->pinched = held.pinched;
    pointer->side = held.side;
    pointer->switched = active != before;
    pointer->pair = held.side && other.side && held.aimed && other.aimed;
    pointer->otherX = other.x;
    pointer->otherY = other.y;
  }

  // The right hand: the laser out of the index finger, along it, and the
  // pinch. False when it is not tracked.
  bool TrackHand(V3* from, V3* along, bool* pressed) {
    fingertipKnown = false;
    handKnown = false;
    if (hand == XR_NULL_HANDLE) return false;
    XrHandJointLocationsEXT located{XR_TYPE_HAND_JOINT_LOCATIONS_EXT};
    located.jointCount = XR_HAND_JOINT_COUNT_EXT;
    located.jointLocations = joints;
    XrHandJointsLocateInfoEXT info{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
    info.baseSpace = room;
    info.time = frame.predictedDisplayTime;
    const auto valid = [&](int j) {
      return (joints[j].locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) != 0;
    };
    // Said when it changes, so a hand that never arrives can be told from one
    // the runtime will not locate. DIAG-HAND
    const XrResult found = locateHandJoints(hand, &info, &located);
    const int      state = XR_FAILED(found) ? 0 : !located.isActive ? 1
                           : (!valid(XR_HAND_JOINT_INDEX_TIP_EXT) || !valid(XR_HAND_JOINT_THUMB_TIP_EXT)) ? 2 : 3;
    if (state != handState) {
      static const char* const said[] = {"not located", "not active", "joints not valid", "tracked"};
      std::fprintf(stderr, "VR: right hand %s (%d)\n", said[state], static_cast<int>(found));
      handState = state;
    }
    if (XR_FAILED(found) || !located.isActive ||
        !valid(XR_HAND_JOINT_INDEX_TIP_EXT) || !valid(XR_HAND_JOINT_INDEX_PROXIMAL_EXT) ||
        !valid(XR_HAND_JOINT_THUMB_TIP_EXT)) {
      return false;
    }
    const V3 tip = From(joints[XR_HAND_JOINT_INDEX_TIP_EXT].pose.position);
    const V3 knuckle = From(joints[XR_HAND_JOINT_INDEX_PROXIMAL_EXT].pose.position);
    fingertip = tip;
    fingertipKnown = true;
    handKnown = true;
    const V3 thumb = From(joints[XR_HAND_JOINT_THUMB_TIP_EXT].pose.position);
    *from = tip;
    *along = Normalised(tip - knuckle);   // from the knuckle through the tip
    const float gap = Length(thumb - tip);
    *pressed = rays[kRight].pinched ? gap < kPinchOff : gap < kPinchOn;
    return true;
  }

  // One laser from `from` along `aim`, smoothed, and where it meets the screen.
  void Aim(int side, int width, int height, V3 from, V3 aim, bool pressed, bool sided) {
    Ray& ray = rays[side];
    // With the right controller, its tip is the fingertip there is: what the
    // camera is put at, and what matching the camera marks.
    if (side == kRight && !fingertipKnown) {
      fingertip = from;
      fingertipKnown = true;
    }
    const V3 tip = from;
    const float period = frame.predictedDisplayPeriod > 0
                             ? static_cast<float>(frame.predictedDisplayPeriod) * 1e-9f
                             : 1.0f / 72.0f;
    const float follow = ray.laser ? 1.0f - std::exp(-period / kSmoothing) : 1.0f;
    if (ray.holding) {
      ray.origin = ray.heldOrigin;
      ray.direction = ray.heldDirection;
    } else {
      ray.origin = ray.origin + (tip - ray.origin) * follow;
      ray.direction = Normalised(ray.direction + (aim - ray.direction) * follow);
    }
    ray.laser = true;
    ray.pinched = pressed;
    ray.side = sided;

    // Where it meets the screen's plane, and where on the screen that is.
    const V3 centre = From(screenPose.position);
    const V3 normal = Rotate(screenPose.orientation, {0.0f, 0.0f, 1.0f});
    const float facing = Dot(ray.direction, normal);
    ray.end = ray.origin + ray.direction * kBeamReach;
    ray.dot = false;
    ray.aimed = false;
    ray.onScreen = false;
    if (facing < -1e-4f) {
      const float t = Dot(centre - ray.origin, normal) / facing;
      if (t > 0.0f) {
        const V3 hit = ray.origin + ray.direction * t;
        const V3 local = Rotate(Conjugate(screenPose.orientation), hit - centre);
        const float u = local.x / kScreenWidth + 0.5f;
        const float v = local.y / screenHeight + 0.5f;
        ray.aimed = true;
        ray.onScreen = u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f;
        ray.x = u * static_cast<float>(width);
        ray.y = (1.0f - v) * static_cast<float>(height);
        if (t < kBeamReach * 2.0f) ray.end = hit;
        // A hair in front of the screen, so it is not lost in it.
        ray.dot = ray.onScreen;
        if (ray.dot) ray.end = hit + normal * 0.002f;
      }
    }
  }

  // The screen's own axes, in the room.
  V3 ScreenRight() const { return Rotate(screenPose.orientation, {1.0f, 0.0f, 0.0f}); }
  V3 ScreenUp() const { return Rotate(screenPose.orientation, {0.0f, 1.0f, 0.0f}); }
  V3 ScreenNormal() const { return Rotate(screenPose.orientation, {0.0f, 0.0f, 1.0f}); }

  // **A hole in the screen where the camera is behind it**, so it can be seen
  // through it: where the line from the head to the camera crosses the screen,
  // big enough for the smiley seen from there and for the eyes either side of
  // the head. Only in the headset's copy of the screen; the window, and so the
  // recording, never has it.
  void FindHole() {
    holed = false;
    if (!cameraKnown || !headKnown) return;
    const V3 head = From(headPose.position);
    const V3 normal = ScreenNormal();
    const float across = Dot(camera - head, normal);
    if (std::fabs(across) < 1e-5f) return;
    const float s = Dot(From(screenPose.position) - head, normal) / across;
    if (s <= 0.0f || s >= 1.0f) return;   // the camera is not behind the screen
    const V3 at = head + (camera - head) * s - From(screenPose.position);
    holeX = Dot(at, ScreenRight());
    holeY = Dot(at, ScreenUp());
    holeRadius = kSmileyRadius * s + 0.035f * (1.0f - s) + 0.01f;
    holed = std::fabs(holeX) < kScreenWidth * 0.5f + holeRadius &&
            std::fabs(holeY) < screenHeight * 0.5f + holeRadius;
  }

  // The hole cut out of the screen's image: its colour and its alpha both
  // taken away, smoothly at the edge, since the image is premultiplied.
  void CutHole(int width, int height) {
    // The window's alpha is whatever its blending left; the screen is opaque.
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    if (!holed) return;
    const float x = (holeX / kScreenWidth + 0.5f) * static_cast<float>(width);
    const float y = (holeY / screenHeight + 0.5f) * static_cast<float>(height);
    const float r = holeRadius / kScreenWidth * static_cast<float>(width);
    M4 pixels;   // the image's pixels to GL's -1..1
    pixels.m[0] = 2.0f / static_cast<float>(width);
    pixels.m[5] = 2.0f / static_cast<float>(height);
    pixels.m[10] = -1.0f;
    pixels.m[12] = -1.0f;
    pixels.m[13] = -1.0f;
    pixels.m[15] = 1.0f;
    const float vertices[] = {x - r, y - r, 0.0f, -1.0f, -1.0f, x + r, y - r, 0.0f, 1.0f, -1.0f,
                              x + r, y + r, 0.0f, 1.0f,  1.0f,  x - r, y - r, 0.0f, -1.0f, -1.0f,
                              x + r, y + r, 0.0f, 1.0f,  1.0f,  x - r, y + r, 0.0f, -1.0f, 1.0f};
    glViewport(0, 0, width, height);
    glEnable(GL_BLEND);
    gl.BlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    gl.BlendFuncSeparate(GL_ZERO, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
    gl.UseProgram(program);
    gl.UniformMatrix4fv(viewProjectionAt, 1, GL_FALSE, pixels.m);
    gl.Uniform1f(diskAt, 1.0f);
    gl.Uniform4f(colourAt, 0.0f, 0.0f, 0.0f, 1.0f);
    gl.BindVertexArray(vertexArray);
    gl.BindBuffer(GL_ARRAY_BUFFER, buffer);
    gl.BufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, 6);
  }

  // One eye's smiley.
  void DrawSmiley(const XrView& view) {
    if (!cameraKnown || !headKnown) return;
    const M4 viewProjection = Multiply(Projection(view.fov, 0.02f, 50.0f), ViewOf(view.pose));
    // Facing the head, upright.
    const V3 forward = Normalised(From(headPose.position) - camera);
    V3 up = V3{0.0f, 1.0f, 0.0f} - forward * forward.y;
    up = Length(up) > 1e-3f ? Normalised(up) : V3{0.0f, 0.0f, 1.0f};
    const V3 right = Cross(up, forward);
    // A quad facing the eye, a little bigger than the sphere: seen from near,
    // a sphere's outline is wider than its radius.
    const float big = kSmileyRadius * 1.35f;
    const V3 r = Rotate(view.pose.orientation, {1.0f, 0.0f, 0.0f}) * big;
    const V3 u = Rotate(view.pose.orientation, {0.0f, 1.0f, 0.0f}) * big;
    std::vector<float> vertices;
    for (const V3 corner : {camera - r - u, camera + r - u, camera + r + u, camera - r - u,
                            camera + r + u, camera - r + u}) {
      vertices.insert(vertices.end(), {corner.x, corner.y, corner.z, 0.0f, 0.0f});
    }
    const auto at = [&](const char* name) { return smileyAt[name]; };
    const auto three = [&](const char* name, V3 v) { gl.Uniform3f(at(name), v.x, v.y, v.z); };
    gl.UseProgram(smiley);
    gl.UniformMatrix4fv(at("viewProjection"), 1, GL_FALSE, viewProjection.m);
    three("eye", From(view.pose.position));
    three("centre", camera);
    three("faceRight", right);
    three("faceUp", up);
    three("faceForward", forward);
    gl.Uniform1f(at("radius"), kSmileyRadius);
    gl.Uniform1f(at("mouthO"), mouth.Eased());
    gl.Uniform1f(at("browRaise"), brows.Eased());
    three("screenCentre", From(screenPose.position));
    three("screenRight", ScreenRight());
    three("screenUp", ScreenUp());
    three("screenNormal", ScreenNormal());
    gl.Uniform2f(at("screenHalf"), kScreenWidth * 0.5f, screenHeight * 0.5f);
    gl.Uniform2f(at("hole"), holeX, holeY);
    gl.Uniform1f(at("holeRadius"), holed ? holeRadius : 0.0f);
    gl.BindVertexArray(vertexArray);
    gl.BindBuffer(GL_ARRAY_BUFFER, buffer);
    gl.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(float)),
                  vertices.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, 6);
  }

  // One eye's view of a laser: the beam, then the dot. The one not holding the
  // pointer is fainter.
  void DrawLaser(const XrView& view, const Ray& ray, bool faint) {
    if (!ray.laser) return;
    const V3& origin = ray.origin;
    const V3& end = ray.end;
    const bool dot = ray.dot;
    const float strength = faint ? 0.4f : 1.0f;
    const M4 viewProjection = Multiply(Projection(view.fov, 0.02f, 50.0f), ViewOf(view.pose));
    const V3 eye = From(view.pose.position);
    std::vector<float> vertices;
    const auto vertex = [&](V3 p, float a, float b) {
      vertices.insert(vertices.end(), {p.x, p.y, p.z, a, b});
    };
    // The beam turns its face to the eye about its own length.
    const V3 middle = (origin + end) * 0.5f;
    const V3 side = Normalised(Cross(end - origin, eye - middle)) * kBeamHalfWidth;
    vertex(origin - side, -1.0f, 0.0f);
    vertex(origin + side, 1.0f, 0.0f);
    vertex(end + side, 1.0f, 1.0f);
    vertex(origin - side, -1.0f, 0.0f);
    vertex(end + side, 1.0f, 1.0f);
    vertex(end - side, -1.0f, 1.0f);
    // The dot faces the eye outright.
    const float radius = ray.pinched || ray.side ? kDotRadius * 1.4f : kDotRadius;
    const V3 right = Rotate(view.pose.orientation, {1.0f, 0.0f, 0.0f}) * radius;
    const V3 up = Rotate(view.pose.orientation, {0.0f, 1.0f, 0.0f}) * radius;
    if (dot) {
      vertex(end - right - up, -1.0f, -1.0f);
      vertex(end + right - up, 1.0f, -1.0f);
      vertex(end + right + up, 1.0f, 1.0f);
      vertex(end - right - up, -1.0f, -1.0f);
      vertex(end + right + up, 1.0f, 1.0f);
      vertex(end - right + up, -1.0f, 1.0f);
    }
    gl.UseProgram(program);
    gl.UniformMatrix4fv(viewProjectionAt, 1, GL_FALSE, viewProjection.m);
    gl.BindVertexArray(vertexArray);
    gl.BindBuffer(GL_ARRAY_BUFFER, buffer);
    gl.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(float)),
                  vertices.data(), GL_STREAM_DRAW);
    gl.Uniform1f(diskAt, 0.0f);
    // The shader premultiplies; fainter is less alpha.
    const auto colour = [&](float r, float g, float b, float a) {
      gl.Uniform4f(colourAt, r, g, b, a * strength);
    };
    colour(0.75f, 0.9f, 1.0f, 0.85f);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    if (dot) {
      gl.Uniform1f(diskAt, 1.0f);
      // Gold for the left button, blue for the right.
      if (ray.pinched) colour(1.0f, 0.85f, 0.3f, 1.0f);
      else if (ray.side) colour(0.45f, 0.75f, 1.0f, 1.0f);
      else colour(1.0f, 1.0f, 1.0f, 0.95f);
      glDrawArrays(GL_TRIANGLES, 6, 6);
    }
  }
};

// --- GL state, given back as it was found -------------------------------------
//
// raylib remembers some of what it set (its blend mode, for one) and does not
// set it again, so whatever is changed here has to be put back exactly.
namespace {
struct SavedGl {
  GLint drawFramebuffer = 0, readFramebuffer = 0, viewport[4] = {}, program = 0;
  GLint vertexArray = 0, arrayBuffer = 0;
  GLint blendSrcRgb = 0, blendDstRgb = 0, blendSrcAlpha = 0, blendDstAlpha = 0;
  GLint blendEqRgb = 0, blendEqAlpha = 0;
  GLfloat clear[4] = {};
  GLboolean mask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
  GLboolean blend = GL_FALSE, depth = GL_FALSE, cull = GL_FALSE, scissor = GL_FALSE,
            srgb = GL_FALSE;

  void Save() {
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertexArray);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &arrayBuffer);
    glGetIntegerv(GL_BLEND_SRC_RGB, &blendSrcRgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &blendDstRgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &blendSrcAlpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &blendDstAlpha);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &blendEqRgb);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &blendEqAlpha);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
    glGetBooleanv(GL_COLOR_WRITEMASK, mask);
    blend = glIsEnabled(GL_BLEND);
    depth = glIsEnabled(GL_DEPTH_TEST);
    cull = glIsEnabled(GL_CULL_FACE);
    scissor = glIsEnabled(GL_SCISSOR_TEST);
    srgb = glIsEnabled(GL_FRAMEBUFFER_SRGB);
  }
  void Restore(const Gl& gl) const {
    const auto set = [](GLenum what, GLboolean on) { on ? glEnable(what) : glDisable(what); };
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    gl.UseProgram(static_cast<GLuint>(program));
    gl.BindVertexArray(static_cast<GLuint>(vertexArray));
    gl.BindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(arrayBuffer));
    gl.BlendFuncSeparate(static_cast<GLenum>(blendSrcRgb), static_cast<GLenum>(blendDstRgb),
                         static_cast<GLenum>(blendSrcAlpha), static_cast<GLenum>(blendDstAlpha));
    gl.BlendEquationSeparate(static_cast<GLenum>(blendEqRgb), static_cast<GLenum>(blendEqAlpha));
    glClearColor(clear[0], clear[1], clear[2], clear[3]);
    glColorMask(mask[0], mask[1], mask[2], mask[3]);
    set(GL_BLEND, blend);
    set(GL_DEPTH_TEST, depth);
    set(GL_CULL_FACE, cull);
    set(GL_SCISSOR_TEST, scissor);
    set(GL_FRAMEBUFFER_SRGB, srgb);
  }
};
}  // namespace

// --- the session ----------------------------------------------------------------

Session::Session() = default;
Session::~Session() { Stop(); }

namespace {

bool Running(const wchar_t* exe) {
  const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot == INVALID_HANDLE_VALUE) return false;
  PROCESSENTRY32W entry{};
  entry.dwSize = sizeof(entry);
  bool found = false;
  for (BOOL more = Process32FirstW(snapshot, &entry); more && !found;
       more = Process32NextW(snapshot, &entry)) {
    found = _wcsicmp(entry.szExeFile, exe) == 0;
  }
  CloseHandle(snapshot);
  return found;
}

// **Virtual Desktop, when it is running.** It streams to the headset over
// Wi-Fi and brings its own OpenXR runtime, which works on a laptop whose
// headset software will not take its graphics. Asked for before the loader is
// first used -- it reads which runtime once -- unless XR_RUNTIME_JSON already
// says.
void PreferVirtualDesktop() {
  static bool asked = false;
  if (asked) return;
  asked = true;
  if (std::getenv("XR_RUNTIME_JSON") != nullptr) return;
  const char* manifest = "C:\\Program Files\\Virtual Desktop Streamer\\OpenXR\\virtualdesktop-openxr.json";
  if (GetFileAttributesA(manifest) == INVALID_FILE_ATTRIBUTES) return;
  if (!Running(L"VirtualDesktop.Streamer.exe")) return;
  _putenv_s("XR_RUNTIME_JSON", manifest);
}

}  // namespace

bool Session::Start(std::string* error, std::string* notes) {
  Stop();
  PreferVirtualDesktop();
  state_ = std::make_unique<State>();
  State& s = *state_;
  if (!s.gl.Load()) {
    *error = "this OpenGL has no framebuffer objects";
    state_.reset();
    return false;
  }

  // What the runtime offers. OpenGL it must; the rest it may.
  uint32_t count = 0;
  if (XR_FAILED(xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr))) {
    *error = "no OpenXR runtime (is the headset's PC software installed and running?)";
    state_.reset();
    return false;
  }
  std::vector<XrExtensionProperties> offered(count, {XR_TYPE_EXTENSION_PROPERTIES});
  xrEnumerateInstanceExtensionProperties(nullptr, count, &count, offered.data());
  const auto offers = [&](const char* name) {
    return std::any_of(offered.begin(), offered.end(), [&](const XrExtensionProperties& p) {
      return std::strcmp(p.extensionName, name) == 0;
    });
  };
  if (!offers(XR_KHR_OPENGL_ENABLE_EXTENSION_NAME)) {
    *error = "the OpenXR runtime cannot draw with OpenGL";
    state_.reset();
    return false;
  }
  std::vector<const char*> wanted = {XR_KHR_OPENGL_ENABLE_EXTENSION_NAME};
  const bool handsOffered = offers(XR_EXT_HAND_TRACKING_EXTENSION_NAME);
  const bool passthroughOffered = offers(XR_FB_PASSTHROUGH_EXTENSION_NAME);
  if (handsOffered) wanted.push_back(XR_EXT_HAND_TRACKING_EXTENSION_NAME);
  if (passthroughOffered) wanted.push_back(XR_FB_PASSTHROUGH_EXTENSION_NAME);

  XrInstanceCreateInfo create{XR_TYPE_INSTANCE_CREATE_INFO};
  std::strcpy(create.applicationInfo.applicationName, "Sketchbook");
  create.applicationInfo.applicationVersion = 1;
  std::strcpy(create.applicationInfo.engineName, "Sketchbook");
  create.applicationInfo.apiVersion = XR_API_VERSION_1_0;
  create.enabledExtensionCount = static_cast<uint32_t>(wanted.size());
  create.enabledExtensionNames = wanted.data();
  if (s.Fail(xrCreateInstance(&create, &s.instance), "xrCreateInstance", error)) {
    state_.reset();
    return false;
  }

  XrSystemGetInfo systemInfo{XR_TYPE_SYSTEM_GET_INFO};
  systemInfo.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
  if (const XrResult got = xrGetSystem(s.instance, &systemInfo, &s.system); XR_FAILED(got)) {
    if (got == XR_ERROR_FORM_FACTOR_UNAVAILABLE) {
      *error = "no headset (is it connected, and Link on?)";
    } else {
      s.Fail(got, "xrGetSystem", error);
    }
    Stop();
    return false;
  }

  XrSystemHandTrackingPropertiesEXT handProperties{XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT};
  XrSystemPassthroughPropertiesFB passthroughProperties{XR_TYPE_SYSTEM_PASSTHROUGH_PROPERTIES_FB};
  XrSystemProperties properties{XR_TYPE_SYSTEM_PROPERTIES};
  const void** next = const_cast<const void**>(&properties.next);
  if (handsOffered) {
    *next = &handProperties;
    next = const_cast<const void**>(&handProperties.next);
  }
  if (passthroughOffered) *next = &passthroughProperties;
  xrGetSystemProperties(s.instance, s.system, &properties);
  // Offered is enough: a runtime may say it has no hands while controllers are in use.
  const bool hands = handsOffered;
  const bool seeThrough = passthroughOffered && passthroughProperties.supportsPassthrough;

  // The runtime has to be asked what OpenGL it needs before a session, even
  // though the answer changes nothing here: the window's context is what it is.
  PFN_xrGetOpenGLGraphicsRequirementsKHR requirements = nullptr;
  XrGraphicsRequirementsOpenGLKHR needs{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR};
  if (!s.Get("xrGetOpenGLGraphicsRequirementsKHR", &requirements) ||
      s.Fail(requirements(s.instance, s.system, &needs), "the OpenGL requirements", error)) {
    if (error->empty()) *error = "the runtime would not say what OpenGL it needs";
    Stop();
    return false;
  }

  XrGraphicsBindingOpenGLWin32KHR binding{XR_TYPE_GRAPHICS_BINDING_OPENGL_WIN32_KHR};
  binding.hDC = wglGetCurrentDC();
  binding.hGLRC = wglGetCurrentContext();
  XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO};
  sessionInfo.next = &binding;
  sessionInfo.systemId = s.system;
  if (s.Fail(xrCreateSession(s.instance, &sessionInfo, &s.session), "xrCreateSession", error)) {
    Stop();
    return false;
  }

  uint32_t spaceCount = 0;
  xrEnumerateReferenceSpaces(s.session, 0, &spaceCount, nullptr);
  std::vector<XrReferenceSpaceType> spaces(spaceCount);
  xrEnumerateReferenceSpaces(s.session, spaceCount, &spaceCount, spaces.data());
  s.roomLasts = std::find(spaces.begin(), spaces.end(), XR_REFERENCE_SPACE_TYPE_STAGE) != spaces.end();
  XrReferenceSpaceCreateInfo spaceInfo{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
  spaceInfo.poseInReferenceSpace = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
  spaceInfo.referenceSpaceType =
      s.roomLasts ? XR_REFERENCE_SPACE_TYPE_STAGE : XR_REFERENCE_SPACE_TYPE_LOCAL;
  if (XR_FAILED(xrCreateReferenceSpace(s.session, &spaceInfo, &s.room)) && s.roomLasts) {
    s.roomLasts = false;
    spaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    xrCreateReferenceSpace(s.session, &spaceInfo, &s.room);
  }
  spaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
  xrCreateReferenceSpace(s.session, &spaceInfo, &s.head);

  // Colour as the window shows it: an sRGB image, filled with the window's
  // bytes untouched, is shown as they were.
  uint32_t formats = 0;
  xrEnumerateSwapchainFormats(s.session, 0, &formats, nullptr);
  std::vector<int64_t> available(formats);
  xrEnumerateSwapchainFormats(s.session, formats, &formats, available.data());
  if (available.empty()) {
    *error = "the runtime offers no image formats";
    Stop();
    return false;
  }
  s.format = available.front();
  for (const int64_t candidate : {static_cast<int64_t>(GL_SRGB8_ALPHA8), static_cast<int64_t>(GL_RGBA8)}) {
    if (std::find(available.begin(), available.end(), candidate) != available.end()) {
      s.format = candidate;
      break;
    }
  }

  uint32_t viewCount = 0;
  xrEnumerateViewConfigurationViews(s.instance, s.system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                    0, &viewCount, nullptr);
  std::vector<XrViewConfigurationView> configs(viewCount, {XR_TYPE_VIEW_CONFIGURATION_VIEW});
  xrEnumerateViewConfigurationViews(s.instance, s.system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                    viewCount, &viewCount, configs.data());
  if (viewCount != 2) {
    *error = "the headset is not two eyes";
    Stop();
    return false;
  }
  for (int i = 0; i < 2; ++i) {
    Eye& eye = s.eyes[i];
    eye.width = static_cast<int>(configs[static_cast<std::size_t>(i)].recommendedImageRectWidth);
    eye.height = static_cast<int>(configs[static_cast<std::size_t>(i)].recommendedImageRectHeight);
    if (!s.MakeSwapchain(eye.width, eye.height, &eye.swapchain, &eye.images, error)) {
      Stop();
      return false;
    }
  }
  if (!s.MakeLaser(error) || !s.MakeSmiley(error)) {
    Stop();
    return false;
  }

  if (seeThrough && s.Get("xrCreatePassthroughFB", &s.createPassthrough) &&
      s.Get("xrDestroyPassthroughFB", &s.destroyPassthrough) &&
      s.Get("xrCreatePassthroughLayerFB", &s.createPassthroughLayer) &&
      s.Get("xrDestroyPassthroughLayerFB", &s.destroyPassthroughLayer)) {
    XrPassthroughCreateInfoFB passthroughInfo{XR_TYPE_PASSTHROUGH_CREATE_INFO_FB};
    passthroughInfo.flags = XR_PASSTHROUGH_IS_RUNNING_AT_CREATION_BIT_FB;
    if (XR_SUCCEEDED(s.createPassthrough(s.session, &passthroughInfo, &s.passthrough))) {
      XrPassthroughLayerCreateInfoFB layerInfo{XR_TYPE_PASSTHROUGH_LAYER_CREATE_INFO_FB};
      layerInfo.passthrough = s.passthrough;
      layerInfo.flags = XR_PASSTHROUGH_IS_RUNNING_AT_CREATION_BIT_FB;
      layerInfo.purpose = XR_PASSTHROUGH_LAYER_PURPOSE_RECONSTRUCTION_FB;
      if (XR_FAILED(s.createPassthroughLayer(s.session, &layerInfo, &s.passthroughLayer))) {
        s.passthroughLayer = XR_NULL_HANDLE;
      }
    }
  }
  if (s.passthroughLayer == XR_NULL_HANDLE) {
    uint32_t modes = 0;
    xrEnumerateEnvironmentBlendModes(s.instance, s.system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                     0, &modes, nullptr);
    std::vector<XrEnvironmentBlendMode> offered(modes);
    xrEnumerateEnvironmentBlendModes(s.instance, s.system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                     modes, &modes, offered.data());
    // DIAG-PASSTHROUGH: what the runtime offers, to find the way to the room.
    std::fprintf(stderr, "VR: passthrough extension %d, supported %d, created %d; blend modes",
                 passthroughOffered ? 1 : 0, seeThrough ? 1 : 0,
                 s.passthrough != XR_NULL_HANDLE ? 1 : 0);
    for (const XrEnvironmentBlendMode mode : offered) std::fprintf(stderr, " %d", static_cast<int>(mode));
    std::fprintf(stderr, "\n");
    XrInstanceProperties runtime{XR_TYPE_INSTANCE_PROPERTIES};
    xrGetInstanceProperties(s.instance, &runtime);
    const bool virtualDesktop = std::strstr(runtime.runtimeName, "Virtual") != nullptr ||
                                std::strstr(runtime.runtimeName, "VDXR") != nullptr;
    std::fprintf(stderr, "VR: runtime %s\n", runtime.runtimeName);   // DIAG-PASSTHROUGH
    std::string ignored;
    if (std::find(offered.begin(), offered.end(), XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND) !=
        offered.end()) {
      s.blendMode = XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND;
    } else if (virtualDesktop && s.MakeSwapchain(16, 16, &s.key, &s.keyImages, &ignored)) {
      s.keyed = true;
      *notes += "passthrough unless Virtual Desktop's own is on, keyed on magenta; ";
    } else {
      *notes += "passthrough (Meta Quest Link: Settings > Beta > Passthrough over Meta Quest "
                "Link); ";
    }
  }

  if (hands && s.Get("xrCreateHandTrackerEXT", &s.createHandTracker) &&
      s.Get("xrDestroyHandTrackerEXT", &s.destroyHandTracker) &&
      s.Get("xrLocateHandJointsEXT", &s.locateHandJoints)) {
    XrHandTrackerCreateInfoEXT handInfo{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT};
    handInfo.hand = XR_HAND_RIGHT_EXT;
    handInfo.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
    if (XR_FAILED(s.createHandTracker(s.session, &handInfo, &s.hand))) s.hand = XR_NULL_HANDLE;
  }
  if (s.hand == XR_NULL_HANDLE) {
    *notes += "hand tracking (Meta Quest Link: Settings > Beta > Developer Runtime Features; "
              "Virtual Desktop: forward hand tracking) -- the right controller points instead; ";
  }
  s.MakeControls();
  return true;
}

void Session::Stop() {
  if (!state_) return;
  State& s = *state_;
  if (s.frameBegun) EndFrame(0, 0);
  if (s.framebuffer != 0) s.gl.DeleteFramebuffers(1, &s.framebuffer);
  if (s.program != 0) s.gl.DeleteProgram(s.program);
  if (s.smiley != 0) s.gl.DeleteProgram(s.smiley);
  if (s.vertexArray != 0) s.gl.DeleteVertexArrays(1, &s.vertexArray);
  if (s.buffer != 0) s.gl.DeleteBuffers(1, &s.buffer);
  if (s.hand != XR_NULL_HANDLE) s.destroyHandTracker(s.hand);
  for (const State::Ray& ray : s.rays) {
    if (ray.aimSpace != XR_NULL_HANDLE) xrDestroySpace(ray.aimSpace);
  }
  if (s.controls != XR_NULL_HANDLE) xrDestroyActionSet(s.controls);   // and its actions
  if (s.passthroughLayer != XR_NULL_HANDLE) s.destroyPassthroughLayer(s.passthroughLayer);
  if (s.passthrough != XR_NULL_HANDLE) s.destroyPassthrough(s.passthrough);
  for (Eye& eye : s.eyes) {
    if (eye.swapchain != XR_NULL_HANDLE) xrDestroySwapchain(eye.swapchain);
  }
  if (s.screen != XR_NULL_HANDLE) xrDestroySwapchain(s.screen);
  if (s.key != XR_NULL_HANDLE) xrDestroySwapchain(s.key);
  if (s.head != XR_NULL_HANDLE) xrDestroySpace(s.head);
  if (s.room != XR_NULL_HANDLE) xrDestroySpace(s.room);
  if (s.session != XR_NULL_HANDLE) xrDestroySession(s.session);
  if (s.instance != XR_NULL_HANDLE) xrDestroyInstance(s.instance);
  state_.reset();
}

bool Session::Running() const { return state_ && state_->running; }
bool Session::Lost() const { return state_ && state_->lost; }

void Session::Recentre() {
  if (state_ && state_->headKnown) state_->Place();
}

bool Session::PlaceCamera() {
  if (!state_ || !state_->fingertipKnown) return false;
  state_->camera = state_->fingertip;
  state_->cameraKnown = true;
  return true;
}

bool Session::Camera(float position[3]) const {
  if (!state_ || !state_->cameraKnown) return false;
  position[0] = state_->camera.x;
  position[1] = state_->camera.y;
  position[2] = state_->camera.z;
  return true;
}

void Session::SetCamera(const float position[3]) {
  if (!state_) return;
  state_->camera = {position[0], position[1], position[2]};
  state_->cameraKnown = true;
}

bool Session::RoomLasts() const { return state_ && state_->roomLasts; }

namespace {
Pose PoseOf(const XrPosef& from) {
  Pose to;
  to.position[0] = from.position.x;
  to.position[1] = from.position.y;
  to.position[2] = from.position.z;
  to.orientation[0] = from.orientation.x;
  to.orientation[1] = from.orientation.y;
  to.orientation[2] = from.orientation.z;
  to.orientation[3] = from.orientation.w;
  return to;
}
}  // namespace

void Session::Snapshot(Body* body) const {
  *body = {};
  if (!state_) return;
  const State& s = *state_;
  body->head = s.headKnown;
  body->headPose = PoseOf(s.headPose);
  body->hand = s.handKnown;
  for (int j = 0; j < kJoints && body->hand; ++j) body->joints[j] = PoseOf(s.joints[j].pose);
  body->screen = PoseOf(s.screenPose);
  body->screenSize[0] = kScreenWidth;
  body->screenSize[1] = s.screenHeight;
}

bool Session::Fingertip(float position[3]) const {
  if (!state_ || !state_->fingertipKnown) return false;
  position[0] = state_->fingertip.x;
  position[1] = state_->fingertip.y;
  position[2] = state_->fingertip.z;
  return true;
}

bool Session::BeginFrame(int width, int height, Pointer* pointer) {
  *pointer = {};
  if (!state_) return false;
  State& s = *state_;

  // What the runtime has to say: mostly that the headset went on or came off.
  XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
  while (xrPollEvent(s.instance, &event) == XR_SUCCESS) {
    if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
      s.sessionState = reinterpret_cast<const XrEventDataSessionStateChanged&>(event).state;
      if (s.sessionState == XR_SESSION_STATE_READY) {
        XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
        begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        s.running = XR_SUCCEEDED(xrBeginSession(s.session, &begin));
      } else if (s.sessionState == XR_SESSION_STATE_STOPPING) {
        xrEndSession(s.session);
        s.running = false;
      } else if (s.sessionState == XR_SESSION_STATE_EXITING ||
                 s.sessionState == XR_SESSION_STATE_LOSS_PENDING) {
        s.running = false;
        s.lost = true;
      }
    } else if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
      s.running = false;
      s.lost = true;
    }
    event = {XR_TYPE_EVENT_DATA_BUFFER};
  }
  if (!s.running) return false;

  XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
  s.frame = {XR_TYPE_FRAME_STATE};
  if (XR_FAILED(xrWaitFrame(s.session, &wait, &s.frame))) return false;
  XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
  if (XR_FAILED(xrBeginFrame(s.session, &begin))) return false;
  s.frameBegun = true;

  XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
  locate.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
  locate.displayTime = s.frame.predictedDisplayTime;
  locate.space = s.room;
  XrViewState viewState{XR_TYPE_VIEW_STATE};
  uint32_t    located = 0;
  s.views[0] = {XR_TYPE_VIEW};
  s.views[1] = {XR_TYPE_VIEW};
  xrLocateViews(s.session, &locate, &viewState, 2, &located, s.views);

  XrSpaceLocation where{XR_TYPE_SPACE_LOCATION};
  if (XR_SUCCEEDED(xrLocateSpace(s.head, s.room, s.frame.predictedDisplayTime, &where)) &&
      (where.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) != 0 &&
      (where.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) != 0) {
    s.headPose = where.pose;
    s.headKnown = true;
    // Half a second in, rather than the first frame: see `headFrames`.
    if (!s.placed && ++s.headFrames >= 45) s.Place();
  }

  if (width > 0 && height > 0) {
    s.screenHeight = kScreenWidth * static_cast<float>(height) / static_cast<float>(width);
  }
  s.Track(width, height, pointer);

  // The smiley's mouth goes to an "o" every few seconds, for a moment, and its
  // eyebrows go up as often -- each on its own clock.
  const double now = static_cast<double>(s.frame.predictedDisplayTime) * 1e-9;
  const float  dt = s.lastTime < 0.0 ? 0.0f : static_cast<float>(std::clamp(now - s.lastTime, 0.0, 0.1));
  s.lastTime = now;
  s.mouth.Step(now, dt, s.random, 2.5f, 8.0f, 0.4f, 1.3f);
  s.brows.Step(now, dt, s.random, 3.5f, 10.0f, 0.5f, 1.2f);
  s.FindHole();
  return s.frame.shouldRender;
}

void Session::EndFrame(int width, int height) {
  if (!state_ || !state_->frameBegun) return;
  State& s = *state_;
  s.frameBegun = false;

  SavedGl saved;
  saved.Save();
  std::vector<XrCompositionLayerBaseHeader*> layers;
  XrCompositionLayerPassthroughFB      passthrough{XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB};
  XrCompositionLayerQuad               backdrop{XR_TYPE_COMPOSITION_LAYER_QUAD};
  XrCompositionLayerQuad               quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
  XrCompositionLayerProjection         projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
  XrCompositionLayerProjectionView     projected[2] = {{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
                                                       {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};

  if (s.frame.shouldRender && width > 0 && height > 0) {
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_FRAMEBUFFER_SRGB);

    if (s.passthroughLayer != XR_NULL_HANDLE) {
      passthrough.layerHandle = s.passthroughLayer;
      layers.push_back(reinterpret_cast<XrCompositionLayerBaseHeader*>(&passthrough));
    }
    // The key colour, filling the view: 50 m off and 400 m across, so no turn
    // of the eyes finds its edge.
    if (s.keyed && s.Acquire(s.key, s.keyImages) != 0) {
      glViewport(0, 0, 16, 16);
      glClearColor(1.0f, 0.0f, 1.0f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT);
      s.Release(s.key);
      backdrop.space = s.head;
      backdrop.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
      backdrop.subImage.swapchain = s.key;
      backdrop.subImage.imageRect = {{0, 0}, {16, 16}};
      backdrop.pose = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, -50.0f}};
      backdrop.size = {400.0f, 400.0f};
      layers.push_back(reinterpret_cast<XrCompositionLayerBaseHeader*>(&backdrop));
    }

    // The window's frame, copied as it is into the screen's image -- and
    // resolved from the window's multisampling on the way.
    if (s.screenW != width || s.screenH != height) {
      if (s.screen != XR_NULL_HANDLE) xrDestroySwapchain(s.screen);
      s.screen = XR_NULL_HANDLE;
      s.screenImages.clear();
      std::string ignored;
      if (s.MakeSwapchain(width, height, &s.screen, &s.screenImages, &ignored)) {
        s.screenW = width;
        s.screenH = height;
      } else {
        s.screenW = s.screenH = 0;
      }
    }
    if (s.placed && s.screen != XR_NULL_HANDLE && s.Acquire(s.screen, s.screenImages) != 0) {
      s.gl.BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
      s.gl.BlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT,
                           GL_NEAREST);
      s.CutHole(width, height);
      s.Release(s.screen);
      quad.space = s.room;
      quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
      quad.subImage.swapchain = s.screen;
      quad.subImage.imageRect = {{0, 0}, {width, height}};
      quad.pose = s.screenPose;
      quad.size = {kScreenWidth, s.screenHeight};
      // Opaque but for the hole, and premultiplied.
      quad.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
      layers.push_back(reinterpret_cast<XrCompositionLayerBaseHeader*>(&quad));
    }

    // Each eye: clear to nothing, and the laser.
    bool drawn = true;
    for (int i = 0; i < 2; ++i) {
      Eye& eye = s.eyes[i];
      if (s.Acquire(eye.swapchain, eye.images) == 0) {
        drawn = false;
        continue;
      }
      glViewport(0, 0, eye.width, eye.height);
      glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
      glClear(GL_COLOR_BUFFER_BIT);
      glDisable(GL_DEPTH_TEST);
      glDisable(GL_CULL_FACE);
      glEnable(GL_BLEND);
      s.gl.BlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
      s.gl.BlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
      s.DrawSmiley(s.views[i]);
      for (int side = 0; side < 2; ++side) {
        s.DrawLaser(s.views[i], s.rays[side], side != s.active);
      }
      s.Release(eye.swapchain);
      projected[i].pose = s.views[i].pose;
      projected[i].fov = s.views[i].fov;
      projected[i].subImage.swapchain = eye.swapchain;
      projected[i].subImage.imageRect = {{0, 0}, {eye.width, eye.height}};
    }
    if (drawn) {
      projection.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
      projection.space = s.room;
      projection.viewCount = 2;
      projection.views = projected;
      layers.push_back(reinterpret_cast<XrCompositionLayerBaseHeader*>(&projection));
    }
  }
  saved.Restore(s.gl);

  XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
  end.displayTime = s.frame.predictedDisplayTime;
  end.environmentBlendMode = s.blendMode;
  end.layerCount = static_cast<uint32_t>(layers.size());
  end.layers = layers.data();
  xrEndFrame(s.session, &end);
}

}  // namespace sb::xr
