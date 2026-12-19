// Volumes: the window a function of three variables is seen in.
//
// A function of one variable is a curve, of two a surface, of three this. They
// are separate kinds because each has a different camera, and a display window
// is largely its camera.
//
// There is no surface to stand on and no pixel to put the answer at, so what is
// drawn is what the function *is*: a quantity that is everywhere at once, thick
// where there is a lot of it and clear where there is none. Viridis green where
// it is positive and yellow where it is negative, or hue where the answer is
// complex.
//
// **Perspective, where the surface is orthographic.** A surface is a graph and
// must draw the same quantity the same size wherever it stands. A volume is a
// place you are looking *into*, and there the near things being bigger is
// exactly what says they are near -- take it away and a cloud has no depth in
// it at all. So the wheel moves the eye in and out rather than changing the
// scale, which is what the other window with a perspective camera already does.
//
// It starts turned, where a surface starts flat: looked at square a volume is a
// wash with no depth in it, so there is no discovery to save for later.
#pragma once

#include <algorithm>

#include <memory>
#include <vector>

#include "blocks.h"
#include "dock.h"
#include "fontstore.h"
#include "grip.h"
#include "remembered.h"
#include "raylib.h"
#include "surfacedw.h"
#include "turn.h"
#include "types/RealFunctionViz.h"
#include "types/RealViz.h"
#include "viewport.h"

namespace sb {

struct VolumeView {
  // How big it is when it is not docked, as a multiple of where every window of
  // its kind starts. Its grip sets it (grip.h).
  float size = 1.0f;
  CodeBlock* block = nullptr;
  bool       docked = true;
  Vector2    worldPos{};
  // The cube on show; which way it faces (turn.h), the same turn whether it is
  // seen in its window or standing in the room in VR; and how far off the
  // window's eye is, in units of the cube's half-width, straight out of the
  // page. Its middle is the function's argument, a point of space -- `centre`
  // only for a function whose argument is not one.
  Vector2    centre{0.0f, 0.0f};
  float      span = 2.4f;
  turn::Q    turn = turn::FromYawPitch(0.7f, 0.5f);
  // Far enough back that the cube fits corner to corner: at this field of
  // view its diagonal subtends the frame at about four and a half half-widths.
  float      distance = 5.0f;
  bool       selected = false;
  Vector2    dragFrom{};
};

class VolumePanel : public Flanking, public Resizable {
 public:
  using Blocks = std::vector<std::unique_ptr<CodeBlock>>;

  // The kinds before this one in the flanking order, so it knows how many slots
  // beside a box are already taken. See dock.h.
  void SetBefore(std::vector<const Flanking*> before) { before_ = std::move(before); }
  int  FlankCount(const CodeBlock* block) const override;

  bool Sync(const Blocks& blocks);
  void Forget(const CodeBlock* block);

  bool HandleInput(const Viewport& viewport, FontStore& fonts);
  void Draw(const Viewport& viewport, FontStore& fonts) const;

  Rectangle DockedBounds(const CodeBlock* block, const Viewport& viewport,
                         FontStore& fonts) const;

  // **In VR each volume is also a solid**, standing in front of its window.
  // Where they are on screen and which way they face, for the headset; the
  // turn a hand holding one has given it and how far it has moved its cloud
  // (half-edges, in the cube's axes, since it took hold: `taking` on the frame
  // it did); and one drawn by an eye, its rays already in the function's axes
  // (`DrawRays`).
  struct Solid {
    Rectangle window;
    turn::Q   turn;
  };
  void Solids(const Viewport& viewport, FontStore& fonts, std::vector<Solid>* out) const;
  void Hold(std::size_t index, turn::Q turn, const float moved[3], bool taking);
  // While they stand somewhere else -- in a video of the room -- the windows
  // are drawn empty.
  void SetStanding(bool standing) { standing_ = standing; }
  // Where the eyes are, in VR, so a drag turns a volume about a line across the
  // way it is being looked at: in the screen's frame (x right, y up, z out,
  // metres from its middle), with the screen's size in metres and the window's
  // in pixels. Not seen: from straight in front.
  struct Viewer {
    bool  seen = false;
    float head[3] = {0.0f, 0.0f, 0.0f};
    float size[2] = {0.0f, 0.0f};
    int   windowWidth = 0, windowHeight = 0;
  };
  void SetViewer(const Viewer& viewer) { viewer_ = viewer; }
  // `origin` and the rays are in the cube's own coordinates, its corners at
  // plus and minus one: film (fx, fy) over `rect` looks along
  // fx * right + fy * up + ahead.
  void DrawSolid(std::size_t index, Rectangle rect, const float origin[3], const float right[3],
                 const float up[3], const float ahead[3]) const;

  // **The argument is the cube's middle**: panning the cloud moves it. A sphere
  // marks it while the window is pointed at, the argument is pointed at in the
  // box, or the cloud is panned: filled by the viz with the colour the function
  // has there, outlined here in the variable's. Lit from the box; lighting the
  // box.
  void SetLit(std::vector<ActiveValue> lit) { lit_ = std::move(lit); }
  void ActiveVariables(const Viewport& viewport, FontStore& fonts,
                       std::vector<ActiveValue>* out) const;
  bool MarkerFor(const CodeBlock* block, const std::string& name, const Viewport& viewport,
                 FontStore& fonts, Vector2* at) const;

  bool Orbiting() const { return orbiting_ || panning_; }
  // Dev: the first one panned by `delta` pixels, and left showing its marker
  // as if still held.
  void DevPan(Vector2 delta, const Viewport& viewport, FontStore& fonts);
  bool Dragging() const { return dragging_; }
  bool Carrying() const { return dragging_ && dragMoved_; }

  // --- selection ----------------------------------------------------------
  // As every other window: the lasso catches by the middle, a selected one
  // wears its rim, and the whole selection moves and goes as one. The bodies
  // are the shared ones in selection.h; what differs is what closing one means.
  void SelectWithin(const std::vector<Vector2>& lasso, const Viewport& viewport,
                    FontStore& fonts);
  // Where each of its windows is on screen.
  void Rects(const Viewport& viewport, FontStore& fonts, std::vector<Rectangle>* out) const;
  void ClearSelection();
  bool AnySelected() const;
  bool SelectedRimAt(Vector2 point, const Viewport& viewport, FontStore& fonts) const;
  void BeginSelectionDrag();
  void MoveSelection(Vector2 worldDelta);
  void DeleteSelection();
  void DrawSelectionRims(const Viewport& viewport, FontStore& fonts) const;

  // --- persistence --------------------------------------------------------
  const std::vector<VolumeView>& Views() const { return views_; }
  void Clear() {
    views_.clear();
    gone_.Clear();
    dragging_ = false;
    orbiting_ = false;
    panning_ = false;
  }
  void Adopt(std::vector<VolumeView> views) { views_ = std::move(views); }

  // The grip (grip.h).
  int       GripCount() const override { return static_cast<int>(views_.size()); }
  bool      WindowDocked(int index) const override { return views_[static_cast<std::size_t>(index)].docked; }
  Vector2   WindowWorldPos(int index) const override { return views_[static_cast<std::size_t>(index)].worldPos; }
  void      SetWindowWorldPos(int index, Vector2 at) override { views_[static_cast<std::size_t>(index)].worldPos = at; }
  Rectangle GripWindow(int index, const Viewport& viewport, FontStore& fonts) const override {
    return RectFor(static_cast<std::size_t>(index), viewport, fonts);
  }
  void Loosen(int index, const Viewport& viewport, FontStore& fonts) override {
    LoosenWindow(views_[static_cast<std::size_t>(index)], GripWindow(index, viewport, fonts),
                 viewport);
  }
  float WindowSize(int index) const override { return views_[static_cast<std::size_t>(index)].size; }
  void  SetWindowSize(int index, float size) override {
    views_[static_cast<std::size_t>(index)].size = std::clamp(size, kMinWindowSize, kMaxWindowSize);
  }

 private:
  Rectangle RectFor(std::size_t index, const Viewport& viewport, FontStore& fonts) const;
  // The function's argument, if it is a point of space; and the cube's middle.
  const mathprogram::Variable* PointOf(const VolumeView& view) const;
  Vector3 CentreOf(const VolumeView& view) const;
  // Whether its argument, turn or zoom is not as it opened, so Reset view has
  // something to put back.
  bool ViewMoved(const VolumeView& view) const;
  // Whether the window is pointed at, which is pointing at its argument: a
  // left-drag anywhere in it pans the cloud. And the button that puts it all back.
  bool Pointed(std::size_t index, Rectangle rect) const;
  void Recentre(std::size_t index);
  // The cube's middle moved by a pointer's `delta`, in the plane facing the eye.
  void Pan(std::size_t index, Vector2 delta, const Viewport& viewport, FontStore& fonts);

  std::vector<VolumeView>      views_;
  Remembered<VolumeView> gone_;   // taken away for now (remembered.h)
  std::vector<const Flanking*> before_;

  bool        dragging_ = false;
  std::size_t dragView_ = 0;
  Vector2     dragGrab_{};
  Vector2     dragScreenPos_{};
  bool        dragMoved_ = false;

  bool        orbiting_ = false;
  std::size_t orbitView_ = 0;
  bool        panning_ = false;
  std::size_t panView_ = 0;
  Vector3     panFrom_{};    // the cube's middle when the pan began
  Vector2     panMoved_{};   // and how far the pointer has gone since
  Vector3     holdFrom_{};   // the cloud's middle when a hand took hold of it
  bool        standing_ = false;
  Viewer      viewer_;
  std::vector<ActiveValue> lit_;
};

}  // namespace sb
