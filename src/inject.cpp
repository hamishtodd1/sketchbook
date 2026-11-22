#include "inject.h"

#include "raylib.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

namespace sb::inject {
namespace {

bool held = false;

GLFWwindow* Window() { return static_cast<GLFWwindow*>(GetWindowHandle()); }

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

void Button(bool down) {
  if (down == held) return;
  GLFWwindow* window = Window();
  if (window == nullptr) return;
  const GLFWmousebuttonfun raylibs = glfwSetMouseButtonCallback(window, nullptr);
  glfwSetMouseButtonCallback(window, raylibs);
  if (raylibs == nullptr) return;
  raylibs(window, GLFW_MOUSE_BUTTON_LEFT, down ? GLFW_PRESS : GLFW_RELEASE, 0);
  held = down;
}

bool Held() { return held; }

}  // namespace sb::inject
