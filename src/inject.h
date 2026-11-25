// The pointer, moved and pressed by something other than the mouse: the VR
// lasers.
//
// Handed to raylib through the GLFW callbacks the mouse reaches it by, so
// everything that asks raylib where the mouse is or whether it is down hears
// this -- and the real cursor is not moved. Called after raylib has polled the
// frame's events and before anything reads them, so what is handed over is what
// the frame sees.
#pragma once

namespace sb::inject {

enum class Which { Left, Right };

// In the window's pixels.
void Pointer(float x, float y);
// A button. Only a change is passed on, as GLFW passes one on.
void Button(bool down, Which which = Which::Left);
// Whether it is holding that button down, so whoever stops using it can let go.
bool Held(Which which = Which::Left);
// Turns of the wheel, as the mouse's wheel gives them: 1 is one notch up.
void Scroll(float amount);

}  // namespace sb::inject
