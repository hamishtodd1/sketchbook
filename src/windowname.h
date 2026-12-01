// The name of the display window under the pointer, written above it.
//
// A viz box names the window it is drawn in -- `Viz(Bi, "Space")` -- so the
// name has to be findable from the window too, or writing one is a guess. It
// is the name the viz box uses, exactly, and it appears where a rim does: while
// the window is pointed at or carried.
//
// A window offers its name as it draws, and the app writes the last one offered
// after everything else, so a neighbour drawn later cannot cover it. Only one
// window is under the pointer at a time, so one slot is enough.
#pragma once

#include <string>

#include "fontstore.h"
#include "raylib.h"
#include "text.h"
#include "theme.h"

namespace sb::windowname {

struct Pending {
  bool        any = false;
  Rectangle   rect{};
  std::string name;
};

inline Pending& Slot() {
  static Pending pending;
  return pending;
}

// A dw being pointed at, or carried, says what it is called.
inline void Offer(Rectangle rect, const char* name) { Slot() = {true, rect, name}; }

constexpr float kEm = 15.0f;
constexpr float kPadX = 7.0f;
constexpr float kPadY = 3.0f;
// How far above the window's top the tag's bottom is: clear of its rim.
constexpr float kAbove = kRimThickness + 3.0f;

inline float TagWidth(FontStore& fonts, const std::string& name) {
  return text::Measure(fonts, Face::MainRegular, name, kEm) + kPadX * 2.0f;
}
inline float TagHeight(FontStore& fonts) {
  return text::LineHeight(fonts, Face::MainRegular, kEm) + kPadY * 2.0f;
}

// Something sitting above a window like the name -- Reset view, a colour
// window's dropdown -- together with the strip between it and the window, so
// the pointer going up to it never leaves both.
inline Rectangle Reach(Rectangle above, Rectangle window) {
  return {above.x, above.y, above.width, window.y - above.y};
}

// Written just above the window's top-left corner, clear of its rim, at a fixed
// size on screen like every other piece of chrome. Then forgotten: it is
// offered again next frame if the window is still being pointed at.
inline void Draw(FontStore& fonts) {
  Pending& pending = Slot();
  if (!pending.any) return;
  const float wide = TagWidth(fonts, pending.name);
  const float tall = TagHeight(fonts);
  const Rectangle tag = {pending.rect.x, pending.rect.y - kAbove - tall, wide, tall};
  DrawRectangleRounded(tag, 0.35f, 8, kRimActive);
  text::Draw(fonts, Face::MainRegular, pending.name,
             {tag.x + kPadX, tag.y + kPadY + text::Ascent(fonts, Face::MainRegular, kEm)}, kEm,
             RAYWHITE);
  pending = {};
}

}  // namespace sb::windowname
