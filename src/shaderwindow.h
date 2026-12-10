// The window a shader is seen in.
//
// Pictures: the window a *colour-valued* function of the plane is seen in.
//
// **A box draws because it defines a function**, and how many variables that
// function takes decides which kind of window it gets: one is a curve on a
// plot, two is this, three is a volume. They are separate kinds because each
// has a different camera, and a display window is largely its camera -- this
// one has none at all, because a colour has nowhere to go but the pixel it is
// at and there is nothing to turn.
//
// A *real*-valued function of the plane goes next door to `surfacedw`, where
// the answer has a third direction to use.
//
// One pixel for every input, coloured by what comes out: the colour itself for
// a vec3, hue and lightness for a complex number. There is one of these per box
// rather than per function, and it shows whichever the box is being read
// inside.
//
// It is a window like the others: a rim to carry it by, the grid to land on,
// and the drop target to throw it away on. What it is *not* is a control -- it
// shows what the box makes, and closing it only means you stop seeing that.
#pragma once

#include <algorithm>

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "blocks.h"
#include "dock.h"
#include "fontstore.h"
#include "grip.h"
#include "remembered.h"
#include "raylib.h"
#include "types/RealFunctionViz.h"
#include "types/RealViz.h"
#include "viewport.h"

namespace sb {

struct ShaderView {
  // How big it is when it is not docked, as a multiple of where every window of
  // its kind starts. Its grip sets it (grip.h).
  float size = 1.0f;
  CodeBlock* block = nullptr;
  bool       docked = true;
  Vector2    worldPos{};
  // The patch of the input plane on show. Its own scale, like every other
  // window's -- the wheel over it zooms the picture rather than the canvas.
  Vector2    centre{0.0f, 0.0f};
  float      span = 4.0f;
  bool       selected = false;
  Vector2    dragFrom{};
};

class ShaderPanel : public Flanking, public Resizable {
 public:
  using Blocks = std::vector<std::unique_ptr<CodeBlock>>;

  // The kinds before this one in the flanking order, so it knows how many slots
  // beside a box are already taken. See dock.h.
  void SetBefore(std::vector<const Flanking*> before) { before_ = std::move(before); }
  int  FlankCount(const CodeBlock* block) const override;

  bool Sync(const Blocks& blocks);
  void Forget(const CodeBlock* block);

  bool HandleInput(const Viewport& viewport, FontStore& fonts);
  // The picture, and on it the function's argument where it is being read: a
  // point of the plane, drawn by `Viz(vec2, "Plane")` and dragged by it.
  void Draw(const Viewport& viewport, FontStore& fonts, VizStore& vizes) const;
  void ReleaseGpu();

  Rectangle DockedBounds(const CodeBlock* block, const Viewport& viewport,
                         FontStore& fonts) const;

  // A picture is a function of the plane, read at a point of it -- its
  // argument, `p` in `vec3 ripple(vec2 p)` -- which is a dot on it. Pointing at
  // the dot reports it like any other variable, and it lights up where it is
  // written inside the function.
  void ActiveVariables(const Viewport& viewport, FontStore& fonts,
                       std::vector<ActiveValue>* out) const;
  // A path's samples, the corners of its polyline (the viz draws them): where
  // one is on screen, and which is under a point -- so pointing at one pairs it
  // with its input on the number line, as every fed function's ends are paired.
  bool SampleMarker(const CodeBlock* block, int sample, bool output, const Viewport& viewport,
                    FontStore& fonts, Vector2* out) const;
  bool SampleUnder(Vector2 point, const Viewport& viewport, FontStore& fonts,
                   const CodeBlock** block, int* sample) const;

  bool Dragging() const { return dragging_ || pointDragging_; }
  // True while a window is actually being carried, which is what brings up the
  // drop target. A press that has not moved yet is not carrying anything.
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
  const std::vector<ShaderView>& Views() const { return views_; }
  void Clear() { views_.clear(); gone_.Clear(); dragging_ = false; }
  void Adopt(std::vector<ShaderView> views) { views_ = std::move(views); }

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
  // The argument of the function a view shows, if it is a point of the plane.
  const mathprogram::Variable* PointOf(const ShaderView& view) const;
  // Where a point of a view's plane is on screen.
  static Vector2 ScreenOf(const ShaderView& view, Rectangle rect, const float* at);
  // The samples a view's path has on screen: whether it shows a fed path, and
  // where sample `k` is.
  static bool ShowsFedPath(const ShaderView& view);
  static bool PathSampleAt(const ShaderView& view, Rectangle rect, int k, Vector2* out);

  std::vector<ShaderView>       views_;
  Remembered<ShaderView> gone_;   // taken away for now (remembered.h)
  std::vector<const Flanking*>  before_;

  bool        dragging_ = false;
  std::size_t dragView_ = 0;
  Vector2     dragGrab_{};
  Vector2     dragScreenPos_{};
  bool        dragMoved_ = false;

  // What each picture hands its viz, by box: one view per box. And the picture
  // itself, drawn into a texture first so its vizes can read it -- the argument
  // is a loupe on the pixels under it.
  mutable std::map<const CodeBlock*, VizPane> panes_;
  struct Picture {
    RenderTexture2D target{};
    bool            loaded = false;
  };
  mutable std::map<const CodeBlock*, Picture> pictures_;
  // The argument's dot, held.
  bool        pointDragging_ = false;
  std::size_t pointView_ = 0;
  std::string pointName_;
};

}  // namespace sb
