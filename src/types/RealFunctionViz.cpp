#include "types/RealFunctionViz.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "glext.h"
#include "grid.h"
#include "rlgl.h"
#include "selection.h"
#include "types/examples.h"
#include "tex/tex.h"
#include "text.h"
#include "carry.h"
#include "hover.h"
#include "theme.h"
#include "resetview.h"
#include "windowname.h"

namespace sb {
namespace {

// World units, like everything else on the canvas.
constexpr float kPlotSide = 347.0f;
constexpr float kGap = 12.0f;
constexpr float kTickEm = 11.0f;
// The square of pixels round the pointer a curve has to change to be picked.
// How near a press has to be to a curve to take hold of it, in pixels at the
// plot's own size.
constexpr float kPickReach = 10.0f;

constexpr float kMinSpan = 1e-3f;
constexpr float kMaxSpan = 1e6f;

// How much of the window the curves fill after a merge.
constexpr float kFramedFill = 0.7f;

// A 1-2-5 ladder, so tick labels stay round numbers at every zoom.
float NiceStep(float span, float targetCount) {
  const float rough = span / std::max(targetCount, 1.0f);
  const float magnitude = std::pow(10.0f, std::floor(std::log10(std::max(rough, 1e-30f))));
  const float normalised = rough / magnitude;
  float step = 1.0f;
  if (normalised > 5.0f) step = 10.0f;
  else if (normalised > 2.0f) step = 5.0f;
  else if (normalised > 1.0f) step = 2.0f;
  return step * magnitude;
}

std::string FormatTick(float value, float step) {
  int decimals = static_cast<int>(std::ceil(-std::log10(static_cast<double>(step))));
  decimals = std::clamp(decimals, 0, 6);
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, static_cast<double>(value));
  std::string out = buffer;
  if (out == "-0") out = "0";
  return out;
}

// Whether a plot's pan or scale is not as it opened, so Reset view has
// something to put back.
bool ViewMoved(const Plot& plot) {
  const Plot fresh{};
  return plot.centre.x != fresh.centre.x || plot.centre.y != fresh.centre.y || plot.span != fresh.span;
}

}  // namespace

// -------------------------------------------------------------------- the plot
const mathprogram::Variable* PlotPanel::Resolve(const CurveRef& ref) const {
  if (ref.block == nullptr) return nullptr;
  return ref.block->FindVariable(ref.name);
}

void PlotPanel::Forget(const CodeBlock* block) {
  for (Plot& plot : plots_) {
    plot.refs.erase(std::remove_if(plot.refs.begin(), plot.refs.end(),
                                   [block](const CurveRef& ref) { return ref.block == block; }),
                    plot.refs.end());
    if (plot.dock == block) plot.dock = plot.refs.empty() ? nullptr : plot.refs.front().block;
  }
  // Nothing kept may name a box that is going.
  gone_.Drop([block](const Plot& kept) {
    if (kept.dock == block) return true;
    for (const CurveRef& ref : kept.refs) if (ref.block == block) return true;
    return false;
  });
  plots_.erase(std::remove_if(plots_.begin(), plots_.end(),
                              [](const Plot& plot) { return plot.refs.empty(); }),
               plots_.end());
  drag_ = Drag::None;
}

bool PlotPanel::Sync(const Blocks& blocks) {
  const std::size_t before = plots_.size();
  // A plot left with nothing is kept as it was, to come back as it was if its
  // curves do (remembered.h) -- a build that failed takes them away for a moment.
  std::vector<std::vector<CurveRef>> held;
  for (const Plot& plot : plots_) held.push_back(plot.refs);

  for (Plot& plot : plots_) {
    plot.refs.erase(std::remove_if(plot.refs.begin(), plot.refs.end(),
                                   [this](const CurveRef& ref) {
                                     const mathprogram::Variable* variable = Resolve(ref);
                                     return variable == nullptr ||
                                            variable->kind != mathprogram::Kind::Function;
                                   }),
                    plot.refs.end());
  }
  for (std::size_t i = 0; i < plots_.size(); ++i) {
    if (!plots_[i].refs.empty() || held[i].empty()) continue;
    Plot kept = plots_[i];
    kept.refs = held[i];
    gone_.Keep(std::move(kept));
  }
  plots_.erase(std::remove_if(plots_.begin(), plots_.end(),
                              [](const Plot& plot) { return plot.refs.empty(); }),
               plots_.end());
  for (Plot& plot : plots_) {
    if (plot.dock == nullptr) plot.dock = plot.refs.front().block;
  }

  for (const std::unique_ptr<CodeBlock>& block : blocks) {
    for (const mathprogram::Variable& variable : block->Variables()) {
      if (variable.kind != mathprogram::Kind::Function) continue;
      // A plot thrown away stays thrown away.
      if (block->IsHidden(variable.name)) continue;

      bool present = false;
      for (const Plot& plot : plots_) {
        for (const CurveRef& ref : plot.refs) {
          if (ref.block == block.get() && ref.name == variable.name) { present = true; break; }
        }
        if (present) break;
      }
      if (present) continue;

      Plot              plot;
      const CodeBlock*  mine = block.get();
      const std::string name = variable.name;
      if (gone_.Take(
              [mine, &name](const Plot& kept) {
                for (const CurveRef& ref : kept.refs) {
                  if (ref.block == mine && ref.name == name) return true;
                }
                return false;
              },
              &plot)) {
        // Back as it was, with whichever of its curves are back too.
        plot.refs.erase(std::remove_if(plot.refs.begin(), plot.refs.end(),
                                       [this](const CurveRef& ref) {
                                     const mathprogram::Variable* variable = Resolve(ref);
                                     return variable == nullptr ||
                                            variable->kind != mathprogram::Kind::Function;
                                   }),
                        plot.refs.end());
        if (plot.refs.empty()) plot.refs.push_back({block.get(), name});
        if (plot.dock == nullptr) plot.dock = block.get();
      } else {
        plot.refs.push_back({block.get(), variable.name});
        plot.dock = block.get();
      }
      plots_.push_back(plot);
    }
  }
  return plots_.size() != before;
}

Rectangle PlotPanel::RectFor(std::size_t index, const Viewport& viewport,
                             FontStore& fonts) const {
  const float zoom = viewport.Zoom();
  const Plot& plot = plots_[index];
  // Square, and the same size docked or not. Unlike a number line it does not
  // widen to its box: both axes are drawn at one scale, so a wide window would
  // just be a lot of empty output range with the curve squeezed up the middle.
  const float width = kPlotSide * zoom * (plot.docked ? 1.0f : plot.size);

  if (drag_ == Drag::Move && dragMoved_ && index == dragPlot_) {
    return {dragScreenPos_.x, dragScreenPos_.y, width, width};
  }

  if (!plot.docked || plot.dock == nullptr) {
    const Vector2 topLeft = viewport.ToScreen(plot.worldPos);
    return {topLeft.x, topLeft.y, width, width};
  }

  // Under the box, and under whatever number lines that box already has.
  int slot = 0;
  for (std::size_t i = 0; i < index; ++i) {
    if (plots_[i].docked && plots_[i].dock == plot.dock) ++slot;
  }
  const Vector2 anchor = plot.dock->DockAnchor(viewport, fonts);
  float top = anchor.y;
  if (numberlines_ != nullptr) {
    const Rectangle lines = numberlines_->DockedBounds(plot.dock, viewport, fonts);
    if (lines.height > 0.0f) top = lines.y + lines.height;
  }
  const float y = top + (kGap + static_cast<float>(slot) * (kPlotSide + kGap)) * zoom;
  return {anchor.x, y, width, kPlotSide * zoom};
}


// ------------------------------------------------------------------ selection
void PlotPanel::Rects(const Viewport& viewport, FontStore& fonts,
                      std::vector<Rectangle>* out) const {
  AppendRects(plots_, out, [&](std::size_t i) { return RectFor(i, viewport, fonts); });
}

void PlotPanel::SelectWithin(const std::vector<Vector2>& lasso, const Viewport& viewport,
                             FontStore& fonts) {
  SelectCaught(plots_, lasso, [&](std::size_t i) { return RectFor(i, viewport, fonts); });
}

void PlotPanel::ClearSelection() { ClearSelected(plots_); }

bool PlotPanel::AnySelected() const { return sb::AnySelected(plots_); }

bool PlotPanel::SelectedRimAt(Vector2 point, const Viewport& viewport, FontStore& fonts) const {
  return SelectedRim(plots_, point, [&](std::size_t i) { return RectFor(i, viewport, fonts); });
}

void PlotPanel::BeginSelectionDrag() { RememberPositions(plots_); }

void PlotPanel::MoveSelection(Vector2 worldDelta) { MoveSelected(plots_, worldDelta); }

void PlotPanel::DeleteSelection() {
  for (const Plot& plot : plots_) {
    if (!plot.selected) continue;
    // A plot only ever showed you something, so there is nothing to save.
    for (const CurveRef& ref : plot.refs) {
      if (ref.block != nullptr) ref.block->Hide(ref.name);
    }
  }
  EraseSelected(plots_);
  drag_ = Drag::None;
}

void PlotPanel::DrawSelectionRims(const Viewport& viewport, FontStore& fonts) const {
  DrawSelectedRims(plots_, viewport.Zoom(),
                   [&](std::size_t i) { return RectFor(i, viewport, fonts); });
}

bool PlotPanel::Shown(const CurveRef& ref) {
  return ref.block == nullptr || ref.block->InScope(ref.name);
}

bool PlotPanel::Shown(const Plot& plot) {
  for (const CurveRef& ref : plot.refs) {
    if (Shown(ref)) return true;
  }
  return false;
}

bool PlotPanel::ValueAt(Vector2 point, const Viewport& viewport, FontStore& fonts,
                        CurveRef* out) const {
  for (std::size_t i = 0; i < plots_.size(); ++i) {
    if (!Shown(plots_[i])) continue;
    if (!CheckCollisionPointRec(point, RectFor(i, viewport, fonts))) continue;
    for (const CurveRef& ref : plots_[i].refs) {
      if (!Shown(ref)) continue;
      if (out != nullptr) *out = ref;
      return true;
    }
  }
  return false;
}

bool PlotPanel::MarkerFor(const CodeBlock* block, const std::string& name,
                          const Viewport& viewport, FontStore& fonts, Vector2* out) const {
  for (std::size_t i = 0; i < plots_.size(); ++i) {
    if (!Shown(plots_[i])) continue;
    for (const CurveRef& ref : plots_[i].refs) {
      if (ref.block != block || ref.name != name || !Shown(ref)) continue;
      // The middle of the plot, as a curve's wire always leaves: a curve is a
      // whole function and has no one place it is.
      const Rectangle rect = RectFor(i, viewport, fonts);
      if (out != nullptr) *out = {rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f};
      return true;
    }
  }
  return false;
}

void PlotPanel::ActiveVariables(const Viewport& viewport, FontStore& fonts,
                                std::vector<ActiveValue>* out) const {
  if (out == nullptr) return;

  // A wire leaves the middle of the plot rather than any one point on a curve:
  // a curve is a whole function and has no single place it is, and the colour
  // already says which of them is meant.
  const auto middle = [&](std::size_t index) {
    const Rectangle rect = RectFor(index, viewport, fonts);
    return Vector2{rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f};
  };

  if (drag_ != Drag::None && dragPlot_ < plots_.size()) {
    for (const CurveRef& ref : plots_[dragPlot_].refs) {
      if (!Shown(ref)) continue;
      out->push_back({ref.block, ref.name, middle(dragPlot_)});
    }
    return;
  }

  const Vector2 pointer = hover::Pointer();
  for (std::size_t i = 0; i < plots_.size(); ++i) {
    if (!Shown(plots_[i])) continue;
    const Rectangle rect = RectFor(i, viewport, fonts);
    if (!CheckCollisionPointRec(pointer, rect) && !PointOnRim(rect, pointer)) continue;
    for (const CurveRef& ref : plots_[i].refs) {
      if (!Shown(ref)) continue;
      out->push_back({ref.block, ref.name, middle(i)});
    }
    return;
  }
}

Rectangle PlotPanel::DockedBounds(const CodeBlock* block, const Viewport& viewport,
                                  FontStore& fonts) const {
  Rectangle bounds{0.0f, 0.0f, 0.0f, 0.0f};
  bool      any = false;
  for (std::size_t i = 0; i < plots_.size(); ++i) {
    if (!plots_[i].docked || plots_[i].dock != block) continue;
    if (drag_ == Drag::Move && dragMoved_ && i == dragPlot_) continue;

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

bool PlotPanel::HandleInput(const Viewport& viewport, FontStore& fonts) {
  if (plots_.empty()) return false;
  const Vector2 pointer = carry::Position();

  // Where a screen point falls in value space: x is output, y is input.
  auto valueAt = [](Rectangle rect, const Plot& plot, Vector2 point) {
    const float unit = rect.height / std::max(plot.span, kMinSpan);
    return Vector2{plot.centre.x + (point.x - (rect.x + rect.width * 0.5f)) / unit,
                   plot.centre.y - (point.y - (rect.y + rect.height * 0.5f)) / unit};
  };

  if (drag_ != Drag::None) {
    if (dragPlot_ >= plots_.size()) { drag_ = Drag::None; return false; }
    Plot& plot = plots_[dragPlot_];
    const Rectangle rect = RectFor(dragPlot_, viewport, fonts);
    const Vector2 delta = GetMouseDelta();
    if (delta.x != 0.0f || delta.y != 0.0f) dragMoved_ = true;

    if (drag_ == Drag::Pan) {
      const float unit = rect.height / std::max(plot.span, kMinSpan);
      plot.centre.x -= delta.x / unit;
      plot.centre.y += delta.y / unit;
    } else if (drag_ == Drag::Move) {
      dragScreenPos_ = {pointer.x - dragGrab_.x, pointer.y - dragGrab_.y};
    }

    if (carry::Released(MOUSE_BUTTON_LEFT)) {
      if (drag_ == Drag::Move && dragMoved_) {
        bool merged = false;
        for (std::size_t i = 0; i < plots_.size(); ++i) {
          if (i == dragPlot_) continue;
          if (!CheckCollisionPointRec(pointer, RectFor(i, viewport, fonts))) continue;

          // Two functions against one set of axes. Nothing about either program
          // changes; this is a way of seeing a sum next to its parts.
          //
          // The host keeps its scale. A merged axis used to open out until
          // everything on it was in view, and it cannot any more: a function is
          // evaluated per pixel on the GPU, so nothing on this side knows what
          // range it covers. Wheel the plot instead.
          Plot& host = plots_[i];
          for (const CurveRef& ref : plots_[dragPlot_].refs) host.refs.push_back(ref);
          plots_.erase(plots_.begin() + static_cast<std::ptrdiff_t>(dragPlot_));
          merged = true;
          break;
        }
        if (!merged && OverDropTarget(pointer)) {
          // A plot only ever showed you something; closing it takes nothing
          // away but the view.
          for (const CurveRef& ref : plots_[dragPlot_].refs) {
            if (ref.block != nullptr) ref.block->Hide(ref.name);
          }
          plots_.erase(plots_.begin() + static_cast<std::ptrdiff_t>(dragPlot_));
          merged = true;
        }
        if (!merged) {
          plots_[dragPlot_].docked = false;
          plots_[dragPlot_].worldPos =
              SnapToGrid(viewport.ToWorld(dragScreenPos_), viewport.Zoom());
        }
      }
      drag_ = Drag::None;
    }
    return true;
  }

  for (std::size_t i = 0; i < plots_.size(); ++i) {
    Plot& plot = plots_[i];
    if (!Shown(plot)) continue;   // not drawn, so not there to be used
    const Rectangle rect = RectFor(i, viewport, fonts);
    if (resetview::Pressed(fonts, rect, "Plot", pointer, ViewMoved(plot))) {
      plot.centre = Plot{}.centre;
      plot.span = Plot{}.span;
      return true;
    }
    const bool onRim = PointOnRim(rect, pointer);
    if (!CheckCollisionPointRec(pointer, rect) && !onRim) continue;

    const float wheel = GetMouseWheelMoveV().y;
    if (wheel != 0.0f) {
      const Vector2 before = valueAt(rect, plot, pointer);
      plot.span = std::clamp(plot.span * std::pow(1.15f, -wheel), kMinSpan, kMaxSpan);
      const Vector2 after = valueAt(rect, plot, pointer);
      plot.centre.x += before.x - after.x;
      plot.centre.y += before.y - after.y;
      return true;
    }

    if (!IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) return true;  // hovering claims it

    if (onRim) {
      drag_ = Drag::Move;
      dragPlot_ = i;
      dragMoved_ = false;
      dragGrab_ = {pointer.x - rect.x, pointer.y - rect.y};
      return true;
    }

    drag_ = Drag::Pan;
    dragPlot_ = i;
    dragMoved_ = false;
    return true;
  }

  return false;
}

void PlotPanel::EnsureCurveSurface() const {
  if (haveCurveSurface_) return;
  // One white pixel stretched over the card: everything about how the curve
  // looks is in the box's own shader, and this only exists so the texture
  // coordinate runs 0..1 across the rectangle being painted.
  Image white = GenImageColor(1, 1, WHITE);
  curveSurface_ = LoadTextureFromImage(white);
  UnloadImage(white);
  haveCurveSurface_ = true;
}

void PlotPanel::ReleaseGpu() {
  if (!haveCurveSurface_) return;
  UnloadTexture(curveSurface_);
  haveCurveSurface_ = false;
}

bool PlotPanel::PlotUnder(Vector2 point, const Viewport& viewport, FontStore& fonts,
                          std::size_t* plot, Rectangle* window, CurveRef* curve) const {
  for (std::size_t i = plots_.size(); i-- > 0;) {
    if (!Shown(plots_[i])) continue;
    const Rectangle rect = RectFor(i, viewport, fonts);
    if (!CheckCollisionPointRec(point, rect) || PointOnRim(rect, point)) continue;
    *plot = i;
    *window = rect;
    int         shown = 0;
    for (const CurveRef& ref : plots_[i].refs) {
      if (Resolve(ref) == nullptr || !Shown(ref)) continue;
      *curve = ref;
      ++shown;
    }
    if (shown != 1) *curve = CurveRef{};
    return shown > 0;
  }
  return false;
}

void PlotPanel::AskCurveAt(std::size_t plot, Vector2 point, const Viewport& viewport,
                           FontStore& fonts) {
  pick_ = Pick::None;
  if (plot >= plots_.size()) return;
  const Plot&     on = plots_[plot];
  const Rectangle rect = RectFor(plot, viewport, fonts);
  const float     unit = rect.height / std::max(on.span, kMinSpan);   // pixels per unit
  // The point in the plot's own space: output across, input up.
  const Vector2 at = {on.centre.x + (point.x - (rect.x + rect.width * 0.5f)) / unit,
                      on.centre.y - (point.y - (rect.y + rect.height * 0.5f)) / unit};
  float nearest = kPickReach * rect.height / kPlotSide;
  for (const CurveRef& ref : on.refs) {
    if (ref.block == nullptr || Resolve(ref) == nullptr || !Shown(ref)) continue;
    const float away = ref.block->GrabAt(ref.name, /*shape=*/1, at, 1.0f / unit);
    if (away >= nearest) continue;
    nearest = away;
    pickRef_ = ref;
    pick_ = Pick::Found;
  }
}

PlotPanel::Pick PlotPanel::CurveAnswer(CurveRef* out) const {
  if (pick_ == Pick::Found && out != nullptr) *out = pickRef_;
  return pick_;
}

bool PlotPanel::BeginPullOut(CodeBlock* block, const std::string& name, Vector2 pointer,
                             const Viewport& viewport) {
  if (block == nullptr || name.empty() || drag_ != Drag::None) return false;
  std::size_t from = plots_.size();
  for (std::size_t i = 0; i < plots_.size() && from == plots_.size(); ++i) {
    for (const CurveRef& ref : plots_[i].refs) {
      if (ref.block == block && ref.name == name) { from = i; break; }
    }
  }
  if (from == plots_.size()) return false;

  Plot made;
  made.refs.push_back({block, name});
  made.centre = plots_[from].centre;
  made.span = plots_[from].span;
  made.docked = false;
  made.dock = block;

  std::vector<CurveRef>& refs = plots_[from].refs;
  refs.erase(std::remove_if(refs.begin(), refs.end(),
                            [&](const CurveRef& ref) { return ref.block == block && ref.name == name; }),
             refs.end());
  if (refs.empty()) plots_.erase(plots_.begin() + static_cast<std::ptrdiff_t>(from));
  plots_.push_back(std::move(made));

  // Carried from its middle, and from here an ordinary carried plot.
  const float side = kPlotSide * viewport.Zoom();
  dragPlot_ = plots_.size() - 1;
  dragGrab_ = {side * 0.5f, side * 0.5f};
  dragScreenPos_ = {pointer.x - dragGrab_.x, pointer.y - dragGrab_.y};
  plots_.back().worldPos = viewport.ToWorld(dragScreenPos_);
  drag_ = Drag::Move;
  dragMoved_ = true;
  return true;
}

void PlotPanel::Draw(const Viewport& viewport, FontStore& fonts) const {
  const float zoom = viewport.Zoom();
  if (zoom < 0.02f) return;

  // The curves in use this frame -- the same set that lights up its name in the
  // code and gets a wire. Those are the ones that blink.
  std::vector<ActiveValue> active;
  ActiveVariables(viewport, fonts, &active);
  active.insert(active.end(), lit_.begin(), lit_.end());
  const auto inUse = [&active](const CurveRef& ref) {
    for (const ActiveValue& value : active) {
      if (value.block == ref.block && value.name == ref.name) return true;
    }
    return false;
  };

  for (std::size_t i = 0; i < plots_.size(); ++i) {
    const Plot& plot = plots_[i];
    const bool carried = (drag_ == Drag::Move && dragMoved_ && i == dragPlot_);
    if (carried && OverDropTarget(carry::Position())) continue;
    if (plot.docked && plot.dock != nullptr && plot.dock->Absorbed()) continue;
    // Nothing on it is being talked about, so there is nothing for it to say.
    if (!Shown(plot)) continue;

    const Rectangle rect = RectFor(i, viewport, fonts);
    const float scale = rect.height / kPlotSide;
    const float unit = rect.height / std::max(plot.span, kMinSpan);   // pixels per unit
    const float midX = rect.x + rect.width * 0.5f;
    const float midY = rect.y + rect.height * 0.5f;

    // Output runs right, input runs up. Screen y grows downwards, so the input
    // term is subtracted: that single minus is the whole convention.
    auto toScreen = [&](float output, float input) {
      return Vector2{midX + (output - plot.centre.x) * unit,
                     midY - (input - plot.centre.y) * unit};
    };

    DrawRectangleRounded(rect, 0.06f, 8, kAxisBg);
    DrawRectangleRoundedLinesEx(rect, 0.06f, 8, 1.0f, kAxisBorder);

    if (carried || PointOnRim(rect, hover::Pointer())) DrawRim(rect, zoom, carried);
    const bool moved = ViewMoved(plot);
    if (carried || CheckCollisionPointRec(hover::Pointer(), rect) || PointOnRim(rect, hover::Pointer()) ||
        resetview::Over(fonts, rect, "Plot", hover::Pointer(), moved)) {
      windowname::Offer(rect, "Plot");
      if (!carried) resetview::Offer(fonts, rect, "Plot", moved);
    }

    // Nothing spills out of the card, so a steep curve does not scribble over
    // the rest of the canvas.
    BeginScissorMode(static_cast<int>(rect.x), static_cast<int>(rect.y),
                     static_cast<int>(rect.width), static_cast<int>(rect.height));

    const float step = NiceStep(plot.span, 6.0f);
    const float thin = std::max(1.0f, 1.0f * scale);

    // Ticks along both axes, at the axis line where there is one and at the
    // edge of the card where the axis has been panned out of view.
    const Vector2 origin = toScreen(0.0f, 0.0f);
    const float axisX = std::clamp(origin.x, rect.x + 1.0f, rect.x + rect.width - 1.0f);
    const float axisY = std::clamp(origin.y, rect.y + 1.0f, rect.y + rect.height - 1.0f);

    const float labelEm = kTickEm * zoom;
    for (int k = -64; k <= 64; ++k) {
      const float value = std::round(plot.centre.x / step) * step + static_cast<float>(k) * step;
      const float x = toScreen(value, 0.0f).x;
      if (x < rect.x || x > rect.x + rect.width) continue;
      if (std::abs(value) < step * 0.01f) continue;
      DrawLineEx({x, axisY - 3.0f * scale}, {x, axisY + 3.0f * scale}, thin, kAxisTick);
      // A label the card would cut in half is worse than no label.
      const bool room = x > rect.x + 14.0f * scale && x < rect.x + rect.width - 14.0f * scale;
      if (labelEm >= 5.0f && room) {
        const std::string label = FormatTick(value, step);
        const float width = text::Measure(fonts, Face::MainRegular, label, labelEm);
        text::Draw(fonts, Face::MainRegular, label, {x - width * 0.5f, axisY + 13.0f * scale},
                   labelEm, kAxisTickLabel);
      }
    }
    for (int k = -64; k <= 64; ++k) {
      const float value = std::round(plot.centre.y / step) * step + static_cast<float>(k) * step;
      const float y = toScreen(0.0f, value).y;
      if (y < rect.y || y > rect.y + rect.height) continue;
      if (std::abs(value) < step * 0.01f) continue;
      DrawLineEx({axisX - 3.0f * scale, y}, {axisX + 3.0f * scale, y}, thin, kAxisTick);
      const bool room = y > rect.y + 14.0f * scale && y < rect.y + rect.height - 6.0f * scale;
      if (labelEm >= 5.0f && room) {
        const std::string label = FormatTick(value, step);
        text::Draw(fonts, Face::MainRegular, label, {axisX + 6.0f * scale, y + labelEm * 0.35f},
                   labelEm, kAxisTickLabel);
      }
    }

    // The two axes themselves.
    DrawLineEx({rect.x, axisY}, {rect.x + rect.width, axisY}, std::max(1.0f, 1.2f * scale),
               kAxisLine);
    DrawLineEx({axisX, rect.y}, {axisX, rect.y + rect.height}, std::max(1.0f, 1.2f * scale),
               kAxisLine);

    // One curve per function on these axes.
    for (std::size_t c = 0; c < plot.refs.size(); ++c) {
      const mathprogram::Variable* variable = Resolve(plot.refs[c]);
      if (variable == nullptr || !Shown(plot.refs[c])) continue;
      const Color tint =
          Blink(plot.refs[c].block->VariableColor(plot.refs[c].name), inUse(plot.refs[c]));
      const float thickness = std::max(1.4f, 2.0f * scale);
      DrawCurve(plot, c, rect, scale, thickness, tint);
    }

    EndScissorMode();
  }
}

void PlotPanel::DrawCurve(const Plot& plot, std::size_t c, Rectangle rect, float scale,
                          float thickness, Color tint) const {
  // A function is GLSL, so the curve is where the shader says the output
  // actually is -- evaluated per pixel rather than joined up between
  // samples. Nothing runs out of curve when the plot is zoomed, and a knob
  // reshapes it without anything being rebuilt.
  const CodeBlock* owner = plot.refs[c].block;
  if (owner != nullptr && owner->HasFieldShader()) {
    const float wide = plot.span * rect.width / rect.height;
    const Vector2 across = {plot.centre.x - wide * 0.5f, plot.centre.x + wide * 0.5f};
    // Input runs *up* the vertical axis here, so the top of the rectangle is
    // the larger input and the shader is told so.
    const Vector2 up = {plot.centre.y + plot.span * 0.5f, plot.centre.y - plot.span * 0.5f};
    // Half the line's width, in the value units the shader compares in.
    const float halfWidth = thickness * 0.5f * wide / std::max(1.0f, rect.width);
    if (owner->BeginField(plot.refs[c].name, /*mode=*/1, across, up, halfWidth)) {
      EnsureCurveSurface();
      DrawTexturePro(curveSurface_, {0.0f, 0.0f, 1.0f, 1.0f}, rect, {0.0f, 0.0f}, 0.0f, tint);
      owner->EndField();
      return;
    }
  }
}

}  // namespace sb
