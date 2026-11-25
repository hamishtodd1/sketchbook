#include "inject.h"

#include "raylib.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

namespace sb::inject {
namespace {

bool held[2] = {false, false};

// GLFW's window, whose context is the one current. Not raylib's
// GetWindowHandle, which on Windows is the native HWND -- passed to GLFW as its
// own window, the first call crashed.
GLFWwindow* Window() { return glfwGetCurrentContext(); }

}  // namespace

// raylib's own callbacks, found by putting a null one in their place and
// getting theirs back -- and then putting theirs back.
void Pointer(float x, float y) {
  GLFWwindow* window = Window();
  if (window == nullptr) return;
  const GLFWcursorposfun raylibs = glfwSetCursorPosCallback(window, nullptr);
  glfwSetCursorPosCallback(window, raylibs);
  if (raylibs != nullptr) raylibs(window, static_cast<double>(x), static_cast<double>(y));
}

void Button(bool down, Which which) {
  const int index = which == Which::Left ? 0 : 1;
  if (down == held[index]) return;
  GLFWwindow* window = Window();
  if (window == nullptr) return;
  const GLFWmousebuttonfun raylibs = glfwSetMouseButtonCallback(window, nullptr);
  glfwSetMouseButtonCallback(window, raylibs);
  if (raylibs == nullptr) return;
  raylibs(window, which == Which::Left ? GLFW_MOUSE_BUTTON_LEFT : GLFW_MOUSE_BUTTON_RIGHT,
          down ? GLFW_PRESS : GLFW_RELEASE, 0);
  held[index] = down;
}

bool Held(Which which) { return held[which == Which::Left ? 0 : 1]; }

void Scroll(float amount) {
  GLFWwindow* window = Window();
  if (window == nullptr || amount == 0.0f) return;
  const GLFWscrollfun raylibs = glfwSetScrollCallback(window, nullptr);
  glfwSetScrollCallback(window, raylibs);
  if (raylibs != nullptr) raylibs(window, 0.0, static_cast<double>(amount));
}

}  // namespace sb::inject
