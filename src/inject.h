// The pointer, moved and pressed by something other than the mouse: the VR
// laser.
//
// Handed to raylib through the GLFW callbacks the mouse reaches it by, so
// everything that asks raylib where the mouse is or whether it is down hears
// this -- and the real cursor is not moved. Called after raylib has polled the
// frame's events and before anything reads them, so what is handed over is what
// the frame sees.
#pragma once

namespace sb::inject {

// In the window's pixels.
void Pointer(float x, float y);
// The left button. Only a change is passed on, as GLFW passes one on.
void Button(bool down);
// Whether it is holding the button down, so whoever stops using it can let go.
bool Held();

}  // namespace sb::inject
