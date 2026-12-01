// **Reset view**: a small button just above a window's top-right corner, level
// with its name above the top-left (windowname.h), that puts its view back --
// for most windows as it opened; for a number line, so that everything on it
// is in sight. Shown while the window (or the button) is pointed at, and only
// when there is something to put back. A fixed size on screen, like the name;
// a window too narrow for both side by side goes without.
//
// Drawn the way the name is: a window offers it as it draws, and the app draws
// the last one offered after every window, so a neighbour drawn later cannot
// cover it.
#pragma once

#include "fontstore.h"
#include "raylib.h"
#include "text.h"
#include "theme.h"
#include "windowname.h"

namespace sb::resetview {

constexpr float       kEm = 13.0f;
constexpr float       kPadX = 7.0f;
constexpr float       kGap = 8.0f;   // at least this between it and the name
constexpr const char* kLabel = "Reset view";

// Where it is: above the window's top-right corner, clear of its rim, as tall
// as the name beside it.
inline Rectangle Button(FontStore& fonts, Rectangle rect) {
  const float w = text::Measure(fonts, Face::MainRegular, kLabel, kEm) + kPadX * 2.0f;
  const float h = windowname::TagHeight(fonts);
  return {rect.x + rect.width - w, rect.y - windowname::kAbove - h, w, h};
}

// Whether there is room for it beside the window's name.
inline bool Fits(FontStore& fonts, Rectangle rect, const char* name) {
  return rect.width >= windowname::TagWidth(fonts, name) + kGap + Button(fonts, rect).width;
}

// Whether the pointer is on it -- which keeps it, and the window's name, up
// once the pointer has left the window to reach it.
inline bool Over(FontStore& fonts, Rectangle rect, const char* name, Vector2 pointer, bool moved) {
  return moved && Fits(fonts, rect, name) &&
         CheckCollisionPointRec(pointer, windowname::Reach(Button(fonts, rect), rect));
}

// Whether it was pressed this frame.
inline bool Pressed(FontStore& fonts, Rectangle rect, const char* name, Vector2 pointer, bool moved) {
  return IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && moved && Fits(fonts, rect, name) &&
         CheckCollisionPointRec(pointer, Button(fonts, rect));
}

struct Pending {
  bool      any = false;
  Rectangle rect{};
};

inline Pending& Slot() {
  static Pending pending;
  return pending;
}

// Where it was last drawn, so a press there can be put before everything the
// button is drawn over (App::Update).
inline Rectangle& Last() {
  static Rectangle last{};
  return last;
}

inline bool PressedOnLast(Vector2 pointer) {
  return IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(pointer, Last());
}

// A window being pointed at offers it, if there is something to put back and
// room for it.
inline void Offer(FontStore& fonts, Rectangle rect, const char* name, bool moved) {
  if (moved && Fits(fonts, rect, name)) Slot() = {true, rect};
}

// Drawn after every window, then forgotten until offered again.
inline void Draw(FontStore& fonts, Vector2 pointer) {
  Pending& pending = Slot();
  Last() = {};
  if (!pending.any) return;
  const Rectangle button = Button(fonts, pending.rect);
  Last() = button;
  const bool      over = CheckCollisionPointRec(pointer, button);
  DrawRectangleRounded(button, 0.35f, 8, over ? kAccentHover : kAccent);
  const float line = text::LineHeight(fonts, Face::MainRegular, kEm);
  text::Draw(fonts, Face::MainRegular, kLabel,
             {button.x + kPadX,
              button.y + (button.height - line) * 0.5f + text::Ascent(fonts, Face::MainRegular, kEm)},
             kEm, RAYWHITE);
  pending = {};
}

}  // namespace sb::resetview
