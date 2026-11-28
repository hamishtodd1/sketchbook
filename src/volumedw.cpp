#include "volumedw.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "dock.h"
#include "grid.h"
#include "selection.h"
#include "hover.h"
#include "text.h"
#include "theme.h"
#include "windowname.h"

namespace sb {
namespace {

// How near and how far the eye may get, in units of the cube's half-width.
constexpr float kNearest = 1.2f;
constexpr float kFurthest = 18.0f;
// How wide the eye sees, as a tangent. The same number as the shader's, and it
// has to be: the edges are drawn here and the cloud is drawn there, and they
// are the same cube.
constexpr float kWide = 0.422793f;   // tan(0.4)

// **The window's camera**, built here and handed to the shader as a ray
// origin and three ray vectors (`sbVolumeCamera`), so the edges drawn here and
// the cloud drawn there are the same cube -- and so a headset's eye can be
// handed over the same way.
//
// The eye is straight out of the page, `distance` half-widths from the cube's
// middle; the turn carries the function's axes into the page's. So in the
// function's axes the eye's right, up and back are the turn's three rows.
struct Eye {
  Vector3 at{};
  Vector3 fwd{};
  Vector3 rt{};
  Vector3 up{};
};

float Dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Eye EyeFor(const VolumeView& view, Vector3 centre, float half) {
  float row[3][3];
  turn::Rows(view.turn, row);
  Eye eye;
  eye.rt = {row[0][0], row[0][1], row[0][2]};
  eye.up = {row[1][0], row[1][1], row[1][2]};
  eye.fwd = {-row[2][0], -row[2][1], -row[2][2]};
  const float away = view.distance * half;
  eye.at = {centre.x - eye.fwd.x * away, centre.y - eye.fwd.y * away, centre.z - eye.fwd.z * away};
  return eye;
}

// Where a point of the space lands on screen, and how far in front of the eye
// it is. Behind the eye it has no place on screen at all, which is why the
// depth comes back with it.
Vector2 Project(const Eye& eye, Vector3 p, Rectangle rect, float* depth) {
  const Vector3 v = {p.x - eye.at.x, p.y - eye.at.y, p.z - eye.at.z};
  *depth = Dot(v, eye.fwd);
  const float safe = std::max(*depth, 1e-4f) * kWide;
  const float sx = Dot(v, eye.rt) / safe;
  const float sy = Dot(v, eye.up) / safe;
  return {rect.x + (sx * 0.5f + 0.5f) * rect.width,
          rect.y + (0.5f - sy * 0.5f) * rect.height};
}

// The twelve edges, as pairs of corners of the unit cube.
constexpr int kEdges[12][2] = {{0, 1}, {1, 3}, {3, 2}, {2, 0}, {4, 5}, {5, 7},
                               {7, 6}, {6, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};

// The cube the volume is drawn in, as twelve lines on screen (fewer when some
// are behind the eye).
//
// The walls are where the function stops being drawn, and without them a cloud
// floats in nothing with no way to tell how big it is or which way it has been
// turned. Drawn here rather than marched in the shader because an edge is a
// line and lines are what this side is good at -- and because a ray that has to
// notice it passed near an edge is a much worse way of saying it. The eye moves
// with the middle, so panning the cloud leaves them where they are: they say
// which way it faces, not where it is.
std::vector<std::pair<Vector2, Vector2>> Edges(const VolumeView& view, Vector3 hub, Rectangle rect) {
  const float half = std::max(view.span, 1e-4f) * 0.5f;
  const Eye   eye = EyeFor(view, hub, half);
  std::vector<std::pair<Vector2, Vector2>> out;

  Vector3 corner[8];
  for (int i = 0; i < 8; ++i) {
    corner[i] = {hub.x + ((i & 1) ? half : -half), hub.y + ((i & 2) ? half : -half),
                 hub.z + ((i & 4) ? half : -half)};
  }

  for (const auto& edge : kEdges) {
    float   da = 0.0f, db = 0.0f;
    Vector3 a = corner[edge[0]];
    Vector3 b = corner[edge[1]];
    Project(eye, a, rect, &da);
    Project(eye, b, rect, &db);
    // Both ends behind the eye: the edge is not on screen at all. One end
    // behind: bring it up to the eye plane rather than letting the projection
    // fling it across the window.
    constexpr float kNear = 1e-3f;
    if (da < kNear && db < kNear) continue;
    if (da < kNear || db < kNear) {
      const float cut = (kNear - da) / (db - da);
      const Vector3 mid = {a.x + (b.x - a.x) * cut, a.y + (b.y - a.y) * cut,
                           a.z + (b.z - a.z) * cut};
      (da < kNear ? a : b) = mid;
    }
    float ignored = 0.0f;
    out.emplace_back(Project(eye, a, rect, &ignored), Project(eye, b, rect, &ignored));
  }
  return out;
}

float DistanceToSegment(Vector2 p, Vector2 a, Vector2 b) {
  const float dx = b.x - a.x, dy = b.y - a.y;
  const float t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / std::max(dx * dx + dy * dy, 1e-6f),
                             0.0f, 1.0f);
  return std::hypot(p.x - (a.x + dx * t), p.y - (a.y + dy * t));
}

// The marker's size, as a fraction of the cube's half-width.
constexpr float kSphere = 0.08f;
// How near a cube edge the pointer brings up the recentre button, in pixels,
// and for how long it stays after.
constexpr float  kEdgeReach = 7.0f;
constexpr double kRecentreLinger = 1.5;

Rectangle RecentreButton(Rectangle rect, float zoom) {
  const float w = 70.0f * zoom, h = 20.0f * zoom, inset = 6.0f * zoom;
  return {rect.x + rect.width - w - inset, rect.y + inset, w, h};
}

}  // namespace

const mathprogram::Variable* VolumePanel::PointOf(const VolumeView& view) const {
  if (view.block == nullptr) return nullptr;
  const int which = view.block->VolumeFunction();
  const std::vector<mathprogram::Function>& functions = view.block->Functions();
  if (which < 0 || which >= static_cast<int>(functions.size())) return nullptr;
  const mathprogram::Function& fn = functions[static_cast<std::size_t>(which)];
  for (const mathprogram::Variable& variable : view.block->Variables()) {
    if (variable.kind == mathprogram::Kind::Point && variable.argument &&
        variable.declaredLine == fn.firstLine && variable.components.size() == 3) {
      return &variable;
    }
  }
  return nullptr;
}

Vector3 VolumePanel::CentreOf(const VolumeView& view) const {
  // The literal's numbers, which are what the shader has: the variable's own
  // are read back from it a frame late, and would drag a pan back.
  if (const mathprogram::Variable* point = PointOf(view);
      point != nullptr && !point->literals.empty() && point->literals.front().components.size() == 3) {
    const std::vector<float>& c = point->literals.front().components;
    return {c[0], c[1], c[2]};
  }
  return {view.centre.x, view.centre.y, 0.0f};
}

// The marker sits at the cube's middle, which is the window's middle.
bool VolumePanel::SphereHovered(std::size_t index, Rectangle rect, float zoom) const {
  const VolumeView& view = views_[index];
  if (PointOf(view) == nullptr) return false;
  const Vector2 at = hover::Pointer();
  if (!CheckCollisionPointRec(at, rect)) return false;
  // Its radius on screen, as seen from the eye at the middle's distance.
  const float reach = std::max(kSphere / (view.distance * kWide) * rect.width * 0.5f, 6.0f * zoom);
  return std::hypot(at.x - (rect.x + rect.width * 0.5f), at.y - (rect.y + rect.height * 0.5f)) <= reach;
}

void VolumePanel::Pan(std::size_t index, Vector2 delta, const Viewport& viewport, FontStore& fonts) {
  if (index >= views_.size() || (delta.x == 0.0f && delta.y == 0.0f)) return;
  VolumeView&                  view = views_[index];
  const mathprogram::Variable* point = PointOf(view);
  if (point == nullptr) return;
  // From where the pan began, by all the pointer has moved since: nothing read
  // back late can undo a step of it.
  panMoved_.x += delta.x;
  panMoved_.y += delta.y;
  delta = panMoved_;
  const Rectangle rect = RectFor(index, viewport, fonts);
  const float     half = std::max(view.span, 1e-4f) * 0.5f;
  const Vector3   centre = panFrom_;
  const Eye       eye = EyeFor(view, centre, half);
  const float     perPixel = 2.0f * view.distance * half * kWide / std::max(rect.width, 1.0f);
  const float     across = -delta.x * perPixel, upward = delta.y * perPixel;
  view.block->SetComponentValues(point->name, {centre.x + eye.rt.x * across + eye.up.x * upward,
                                               centre.y + eye.rt.y * across + eye.up.y * upward,
                                               centre.z + eye.rt.z * across + eye.up.z * upward});
}

void VolumePanel::DevPan(Vector2 delta, const Viewport& viewport, FontStore& fonts) {
  if (views_.empty()) return;
  panning_ = true;
  panView_ = 0;
  panFrom_ = CentreOf(views_[0]);
  panMoved_ = {};
  Pan(0, delta, viewport, fonts);
}

void VolumePanel::Recentre(std::size_t index) {
  if (index >= views_.size()) return;
  VolumeView& view = views_[index];
  if (const mathprogram::Variable* point = PointOf(view); point != nullptr) {
    view.block->SetComponentValues(point->name, {0.0f, 0.0f, 0.0f});
  }
  view.centre = {0.0f, 0.0f};
  view.turn = VolumeView{}.turn;
  view.distance = VolumeView{}.distance;
}

void VolumePanel::ActiveVariables(const Viewport& viewport, FontStore& fonts,
                                  std::vector<ActiveValue>* out) const {
  if (out == nullptr) return;
  for (std::size_t i = 0; i < views_.size(); ++i) {
    const VolumeView& view = views_[i];
    const mathprogram::Variable* point = PointOf(view);
    if (point == nullptr) continue;
    const Rectangle rect = RectFor(i, viewport, fonts);
    const bool      held = panning_ && panView_ == i;
    if (!held && !SphereHovered(i, rect, viewport.Zoom())) continue;
    ActiveValue value{view.block, point->name, {rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f},
                      /*wired=*/false, held};
    const mathprogram::Function& fn =
        view.block->Functions()[static_cast<std::size_t>(view.block->VolumeFunction())];
    value.firstLine = fn.firstLine;
    value.lastLine = fn.lastLine;
    out->push_back(value);
    return;
  }
}

bool VolumePanel::MarkerFor(const CodeBlock* block, const std::string& name,
                            const Viewport& viewport, FontStore& fonts, Vector2* at) const {
  for (std::size_t i = 0; i < views_.size(); ++i) {
    if (views_[i].block != block) continue;
    const mathprogram::Variable* point = PointOf(views_[i]);
    if (point == nullptr || point->name != name) continue;
    const Rectangle rect = RectFor(i, viewport, fonts);
    *at = {rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f};
    return true;
  }
  return false;
}

bool VolumePanel::Sync(const Blocks& blocks) {
  const std::size_t before = views_.size();

  // What goes is kept, to come back as it was if its box gets it back
  // (remembered.h) -- a build that failed takes every window away for a moment.
  const auto gone = [](const VolumeView& view) {
    return view.block == nullptr || !view.block->HasShader() ||
           !view.block->HasVolume() ||
           view.block->DrawnHidden(CodeBlock::kVolume);
  };
  for (const VolumeView& view : views_) {
    if (view.block != nullptr && gone(view)) gone_.Keep(view);
  }
  views_.erase(std::remove_if(views_.begin(), views_.end(), gone), views_.end());

  for (const std::unique_ptr<CodeBlock>& block : blocks) {
    if (!block->HasShader() || !block->HasVolume() ||
        block->DrawnHidden(CodeBlock::kVolume)) {
      continue;
    }
    bool present = false;
    for (const VolumeView& view : views_) {
      if (view.block == block.get()) { present = true; break; }
    }
    if (present) continue;

    VolumeView view;
    const CodeBlock* mine = block.get();
    if (!gone_.Take([mine](const VolumeView& kept) { return kept.block == mine; }, &view)) {
      view.block = block.get();
    }
    views_.push_back(view);
  }
  return views_.size() != before;
}

void VolumePanel::Forget(const CodeBlock* block) {
  views_.erase(std::remove_if(views_.begin(), views_.end(),
                              [block](const VolumeView& view) { return view.block == block; }),
               views_.end());
  gone_.Drop([block](const VolumeView& view) { return view.block == block; });
  dragging_ = false;
  orbiting_ = false;
  panning_ = false;
}

int VolumePanel::FlankCount(const CodeBlock* block) const {
  int many = 0;
  for (const VolumeView& view : views_) {
    if (view.docked && view.block == block) ++many;
  }
  return many;
}

Rectangle VolumePanel::RectFor(std::size_t index, const Viewport& viewport,
                             FontStore& fonts) const {
  const float zoom = viewport.Zoom();
  const VolumeView& view = views_[index];
  const float side = kFlankSide * zoom * view.size;

  if (dragging_ && dragMoved_ && index == dragView_) {
    return {dragScreenPos_.x, dragScreenPos_.y, side, side};
  }
  if (!view.docked || view.block == nullptr) {
    const Vector2 topLeft = viewport.ToScreen(view.worldPos);
    return {topLeft.x, topLeft.y, side, side};
  }

  int slot = FlankBase(before_, view.block);
  for (std::size_t i = 0; i < index; ++i) {
    if (views_[i].docked && views_[i].block == view.block) ++slot;
  }
  return FlankRect(view.block->Measure(viewport, fonts).rect, slot, zoom);
}

Rectangle VolumePanel::DockedBounds(const CodeBlock* block, const Viewport& viewport,
                                    FontStore& fonts) const {
  Rectangle bounds{0.0f, 0.0f, 0.0f, 0.0f};
  bool      any = false;
  for (std::size_t i = 0; i < views_.size(); ++i) {
    if (!views_[i].docked || views_[i].block != block) continue;
    if (dragging_ && dragMoved_ && i == dragView_) continue;
    const Rectangle rect = RectFor(i, viewport, fonts);
    if (!any) {
      bounds = rect;
      any = true;
      continue;
    }
    const float right = std::max(bounds.x + bounds.width, rect.x + rect.width);
    const float bottom = std::max(bounds.y + bounds.height, rect.y + rect.height);
    bounds.x = std::min(bounds.x, rect.x);
    bounds.y = std::min(bounds.y, rect.y);
    bounds.width = right - bounds.x;
    bounds.height = bottom - bounds.y;
  }
  return bounds;
}

bool VolumePanel::HandleInput(const Viewport& viewport, FontStore& fonts) {
  if (views_.empty()) return false;
  const Vector2 pointer = GetMousePosition();

  // **Panning the cloud**, in the plane you are looking at: the cube's middle
  // moves the other way, so the cloud follows the pointer -- as far in the
  // function's units as the pointer went at the middle's depth.
  if (panning_) {
    if (panView_ >= views_.size() || IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
      panning_ = false;
      return true;
    }
    Pan(panView_, GetMouseDelta(), viewport, fonts);
    return true;
  }

  if (orbiting_) {
    if (orbitView_ >= views_.size() || IsMouseButtonReleased(MOUSE_BUTTON_RIGHT)) {
      orbiting_ = false;
      return true;
    }
    const Vector2 delta = GetMouseDelta();
    const float   moved = std::hypot(delta.x, delta.y);
    if (moved <= 0.0f) return true;
    VolumeView& view = views_[orbitView_];
    // **The side facing you follows the pointer**: each frame it is turned
    // about the line through the cube's middle that lies across the way it is
    // being looked at and at right angles to the pointer's move, by as much as
    // the pointer moved. Looked at from straight in front, that line is in the
    // page; in VR it is across the line from the cube to the eyes. All the way
    // round, unlike a surface: there is no underneath to a volume.
    const Rectangle rect = RectFor(orbitView_, viewport, fonts);
    float           look[3] = {0.0f, 0.0f, 1.0f};   // to the eye, in the window's frame
    if (viewer_.seen && viewer_.windowWidth > 0 && viewer_.windowHeight > 0) {
      const float w = static_cast<float>(viewer_.windowWidth), h = static_cast<float>(viewer_.windowHeight);
      const float at[3] = {((rect.x + rect.width * 0.5f) / w - 0.5f) * viewer_.size[0],
                           (0.5f - (rect.y + rect.height * 0.5f) / h) * viewer_.size[1],
                           rect.width / w * viewer_.size[0] * 0.5f + 0.02f};
      float       to[3] = {viewer_.head[0] - at[0], viewer_.head[1] - at[1], viewer_.head[2] - at[2]};
      const float n = std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
      if (n > 1e-4f) {
        for (int k = 0; k < 3; ++k) look[k] = to[k] / n;
      }
    }
    // The move, in the window's frame (y up), laid in the plane across the look.
    float       drag[3] = {delta.x, -delta.y, 0.0f};
    const float along = drag[0] * look[0] + drag[1] * look[1] + drag[2] * look[2];
    for (int k = 0; k < 3; ++k) drag[k] -= look[k] * along;
    float axis[3] = {look[1] * drag[2] - look[2] * drag[1], look[2] * drag[0] - look[0] * drag[2],
                     look[0] * drag[1] - look[1] * drag[0]};
    const float length = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    if (length < 1e-6f) return true;
    for (float& a : axis) a /= length;
    view.turn = turn::Normalised(turn::Multiply(turn::About(axis, moved * 0.008f), view.turn));
    return true;
  }

  if (dragging_) {
    if (dragView_ >= views_.size()) { dragging_ = false; return false; }
    const Vector2 delta = GetMouseDelta();
    if (delta.x != 0.0f || delta.y != 0.0f) dragMoved_ = true;
    dragScreenPos_ = {pointer.x - dragGrab_.x, pointer.y - dragGrab_.y};

    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
      if (dragMoved_ && OverDropTarget(pointer)) {
        views_[dragView_].block->HideDrawn(CodeBlock::kVolume);
        views_.erase(views_.begin() + static_cast<std::ptrdiff_t>(dragView_));
      } else if (dragMoved_) {
        views_[dragView_].docked = false;
        views_[dragView_].worldPos =
            SnapToGrid(viewport.ToWorld(dragScreenPos_), viewport.Zoom());
      }
      dragging_ = false;
    }
    return true;
  }

  for (std::size_t i = 0; i < views_.size(); ++i) {
    const Rectangle rect = RectFor(i, viewport, fonts);
    const bool      onRim = PointOnRim(rect, pointer);
    if (!CheckCollisionPointRec(pointer, rect) && !onRim) continue;

    if (!onRim) {
      // The wheel moves the eye rather than the scale. Under a perspective
      // camera those are two different things, and moving is the one that says
      // something: going in takes you *into* the cloud.
      const float wheel = GetMouseWheelMove();
      if (wheel != 0.0f) {
        views_[i].distance =
            std::clamp(views_[i].distance * std::pow(0.85f, wheel), kNearest, kFurthest);
        return true;
      }
      if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
        orbiting_ = true;
        orbitView_ = i;
        return true;
      }
      // Near an edge of the cube, the button that puts it all back comes up,
      // and stays while it is being reached for.
      const double    now = GetTime();
      const Rectangle button = RecentreButton(rect, viewport.Zoom());
      const bool      shown = recentreView_ == i && now < recentreUntil_;
      bool            nearEdge = shown && CheckCollisionPointRec(pointer, button);
      for (const auto& [a, b] : Edges(views_[i], CentreOf(views_[i]), rect)) {
        nearEdge = nearEdge || DistanceToSegment(pointer, a, b) <= kEdgeReach * std::max(viewport.Zoom(), 0.5f);
      }
      if (nearEdge) {
        recentreView_ = i;
        recentreUntil_ = now + kRecentreLinger;
      }
      if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && shown && CheckCollisionPointRec(pointer, button)) {
        Recentre(i);
        return true;
      }
      if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && PointOf(views_[i]) != nullptr) {
        panning_ = true;
        panView_ = i;
        panFrom_ = CentreOf(views_[i]);
        panMoved_ = {};
        return true;
      }
    }
    if (!IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) return true;   // hovering claims it
    if (!onRim) return true;

    dragging_ = true;
    dragView_ = i;
    dragMoved_ = false;
    dragGrab_ = {pointer.x - rect.x, pointer.y - rect.y};
    return true;
  }
  return false;
}

void VolumePanel::Draw(const Viewport& viewport, FontStore& fonts) const {
  const float zoom = viewport.Zoom();
  if (zoom < 0.02f) return;
  const Vector2 pointer = GetMousePosition();

  for (std::size_t i = 0; i < views_.size(); ++i) {
    const VolumeView& view = views_[i];
    if (view.block == nullptr || view.block->Absorbed()) continue;
    const bool carried = dragging_ && dragMoved_ && i == dragView_;
    if (carried && OverDropTarget(pointer)) continue;
    if (standing_ && !carried) continue;

    const Rectangle rect = RectFor(i, viewport, fonts);
    const float half = std::max(view.span, 1e-4f) * 0.5f;
    const Vector3 centre = CentreOf(view);
    const Eye   eye = EyeFor(view, centre, half);
    const float hub[3] = {centre.x, centre.y, centre.z};
    const float at[3] = {eye.at.x, eye.at.y, eye.at.z};
    const float right[3] = {eye.rt.x * kWide, eye.rt.y * kWide, eye.rt.z * kWide};
    const float up[3] = {eye.up.x * kWide, eye.up.y * kWide, eye.up.z * kWide};
    const float ahead[3] = {eye.fwd.x, eye.fwd.y, eye.fwd.z};
    view.block->DrawVolumeInto(rect, hub, view.span, at, right, up, ahead);
    BeginScissorMode(static_cast<int>(rect.x), static_cast<int>(rect.y),
                     static_cast<int>(rect.width), static_cast<int>(rect.height));
    const float thickness = std::max(1.0f, 1.1f * zoom);
    for (const auto& [a, b] : Edges(view, centre, rect)) DrawLineEx(a, b, thickness, Fade(BLACK, 0.5f));

    // The argument, as a small wireframe sphere at the middle: three great
    // circles, in the function's own planes, so it turns with the cube.
    if (const mathprogram::Variable* point = PointOf(view); point != nullptr) {
      bool lit = (panning_ && panView_ == i) || SphereHovered(i, rect, zoom);
      for (const ActiveValue& value : lit_) {
        lit = lit || (value.block == view.block && value.name == point->name);
      }
      if (lit) {
        const Color  tint = view.block->VariableColor(point->name);
        const float  r = kSphere * half;
        const Vector3 axes[3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
        constexpr int kSteps = 32;
        for (int c = 0; c < 3; ++c) {
          const Vector3 u = axes[c], v = axes[(c + 1) % 3];
          Vector2       was{};
          for (int k = 0; k <= kSteps; ++k) {
            const float   t = 6.2831853f * static_cast<float>(k) / kSteps;
            const Vector3 p = {centre.x + r * (std::cos(t) * u.x + std::sin(t) * v.x),
                               centre.y + r * (std::cos(t) * u.y + std::sin(t) * v.y),
                               centre.z + r * (std::cos(t) * u.z + std::sin(t) * v.z)};
            float         depth = 0.0f;
            const Vector2 now = Project(eye, p, rect, &depth);
            if (k > 0) DrawLineEx(was, now, std::max(1.2f, 1.4f * zoom), tint);
            was = now;
          }
        }
      }
    }

    // The button that puts the cloud, the turn and the zoom back.
    if (recentreView_ == i && GetTime() < recentreUntil_ && !(panning_ && panView_ == i)) {
      const Rectangle button = RecentreButton(rect, zoom);
      const bool      over = CheckCollisionPointRec(pointer, button);
      DrawRectangleRounded(button, 0.4f, 8, over ? kAccentHover : Fade(kAccent, 0.85f));
      const float em = 11.0f * zoom;
      if (em >= 5.0f) {
        const char* label = "Recentre";
        const float w = text::Measure(fonts, Face::MainRegular, label, em);
        text::Draw(fonts, Face::MainRegular, label,
                   {button.x + (button.width - w) * 0.5f, button.y + button.height * 0.5f + em * 0.34f},
                   em, RAYWHITE);
      }
    }
    EndScissorMode();
    DrawRectangleLinesEx(rect, std::max(1.0f, 1.0f * zoom), Fade(kCodeFg, 0.25f));
    if (carried || PointOnRim(rect, hover::Pointer())) DrawRim(rect, zoom, carried);
    if (carried || CheckCollisionPointRec(hover::Pointer(), rect) || PointOnRim(rect, hover::Pointer())) {
      windowname::Offer(rect, "Volume");
    }
  }
}

// ------------------------------------------------------------------------ VR
void VolumePanel::Solids(const Viewport& viewport, FontStore& fonts,
                         std::vector<Solid>* out) const {
  out->clear();
  for (std::size_t i = 0; i < views_.size(); ++i) {
    const VolumeView& view = views_[i];
    Solid solid{{0.0f, 0.0f, 0.0f, 0.0f}, view.turn};
    // One not drawn at all stands nowhere. One being carried goes on standing,
    // in front of its window wherever that is being carried to.
    if (view.block != nullptr && !view.block->Absorbed() && viewport.Zoom() >= 0.02f) {
      solid.window = RectFor(i, viewport, fonts);
    }
    out->push_back(solid);
  }
}

void VolumePanel::SetTurn(std::size_t index, turn::Q turn) {
  if (index < views_.size()) views_[index].turn = turn::Normalised(turn);
}

void VolumePanel::DrawSolid(std::size_t index, Rectangle rect, const float origin[3],
                            const float right[3], const float up[3], const float ahead[3]) const {
  if (index >= views_.size()) return;
  const VolumeView& view = views_[index];
  if (view.block == nullptr) return;
  // The cube's own coordinates to the function's: its middle, and a half-width
  // to a unit. A ray's direction only matters up to its length.
  const float   half = std::max(view.span, 1e-4f) * 0.5f;
  const Vector3 centre = CentreOf(view);
  const float   hub[3] = {centre.x, centre.y, centre.z};
  const float   at[3] = {centre.x + origin[0] * half, centre.y + origin[1] * half,
                         centre.z + origin[2] * half};
  view.block->DrawVolumeInto(rect, hub, view.span, at, right, up, ahead);
}

// ------------------------------------------------------------------ selection
void VolumePanel::Rects(const Viewport& viewport, FontStore& fonts,
                        std::vector<Rectangle>* out) const {
  AppendRects(views_, out, [&](std::size_t i) { return RectFor(i, viewport, fonts); });
}

void VolumePanel::SelectWithin(const std::vector<Vector2>& lasso, const Viewport& viewport,
                               FontStore& fonts) {
  SelectCaught(views_, lasso, [&](std::size_t i) { return RectFor(i, viewport, fonts); });
}

void VolumePanel::ClearSelection() { ClearSelected(views_); }

bool VolumePanel::AnySelected() const { return sb::AnySelected(views_); }

bool VolumePanel::SelectedRimAt(Vector2 point, const Viewport& viewport,
                                FontStore& fonts) const {
  return SelectedRim(views_, point, [&](std::size_t i) { return RectFor(i, viewport, fonts); });
}

void VolumePanel::BeginSelectionDrag() { RememberPositions(views_); }

void VolumePanel::MoveSelection(Vector2 worldDelta) { MoveSelected(views_, worldDelta); }

void VolumePanel::DeleteSelection() {
  for (const VolumeView& view : views_) {
    if (view.selected && view.block != nullptr) view.block->HideDrawn(CodeBlock::kVolume);
  }
  EraseSelected(views_);
  dragging_ = false;
}

void VolumePanel::DrawSelectionRims(const Viewport& viewport, FontStore& fonts) const {
  DrawSelectedRims(views_, viewport.Zoom(),
                   [&](std::size_t i) { return RectFor(i, viewport, fonts); });
}

}  // namespace sb
