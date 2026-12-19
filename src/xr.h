// VR: the canvas as a screen standing in the room, seen over the headset's
// passthrough, and a laser from the right index finger that is the pointer.
//
// Desktop VR only -- a headset on a cable to this machine, through whatever
// OpenXR runtime its software registers (Meta Quest Link's, for a Quest). The
// window goes on showing the canvas as it always has; VR is a second place the
// same frame is shown, and a second way of pointing at it. The keyboard is the
// keyboard.
//
// No raylib here: it is drawn with the window's own OpenGL context, and the
// app hands it the window's size and takes back where the pointer is.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sb::xr {

// A place and a facing in the room: metres, then a unit quaternion (x y z w).
struct Pose {
  float position[3] = {0.0f, 0.0f, 0.0f};
  float orientation[4] = {0.0f, 0.0f, 0.0f, 1.0f};
};

// **What of a hand or a controller the pointing used** this frame -- and no
// more: never enough to draw a hand, which a recording is never to show.
struct Reach {
  int  kind = 0;          // 0 not tracked, 1 a hand, 2 a controller
  Pose tip;               // a hand's index fingertip; a controller's aim (its laser leaves along -z)
  Pose middle;            // a hand's middle fingertip
  bool pinched = false;   // the index finger on the thumb, or the trigger
  bool side = false;      // the middle finger on the thumb, or the side button
};

// Where you are this frame, for a recording to keep: the head (between the
// eyes, looking down its -z), each hand's reach (left, right), and where the
// screen stands. All in the room.
struct Body {
  bool  head = false;
  Pose  headPose;
  Reach hands[2];
  Pose  screen;
  float screenSize[2] = {0.0f, 0.0f};   // metres
};

// Where the hand holding the pointer says it is this frame, in the window's
// pixels: the right's laser, or the left's tip on the board. Whichever had a
// button pressed last holds the pointer.
struct Pointer {
  bool  aimed = false;      // it points at the screen's plane
  bool  onScreen = false;   // ...inside the screen
  float x = 0.0f, y = 0.0f;
  bool  pinched = false;    // its trigger, or thumb on index finger: the left button, held
  bool  side = false;       // its side button: the right button, held
  bool  switched = false;   // the other hand took the pointer this frame
  // Where the other hand points, if it does.
  bool  otherAimed = false;
  float otherX = 0.0f, otherY = 0.0f;
  // Both side buttons held, or both middle fingers on their thumbs: a zoom, by
  // how far apart the hands are (`spread`, metres), about where the right
  // points (`zoomX`, `zoomY`: its laser on the board, or straight in from it).
  bool  zoom = false;
  float zoomX = 0.0f, zoomY = 0.0f;
  float spread = 0.0f;
  // A solid a hand has hold of -- its index in what `SetSolids` was given, or
  // -1 -- the turn the hand has given it, and how far the hand has moved its
  // cloud since taking hold, in the cube's coordinates (half-edges): the
  // cloud's middle goes there from where it was. Holding one is not a click.
  int   grabbed = -1;
  float turn[4] = {0.0f, 0.0f, 0.0f, 1.0f};
  float moved[3] = {0.0f, 0.0f, 0.0f};
};

// **A volume standing in the room**: a cube in front of its window on the
// screen, its edge the window's width, its back a hair off the screen.
struct Solid {
  float x = 0.0f, y = 0.0f;   // its window's middle, in the window's pixels
  float side = 0.0f;          // its window's width: the cube's edge. 0 stands nowhere
  // Which way it faces, in the screen's frame -- x right, y up, z out towards
  // whoever is in front of it (turn.h's x y z w).
  float turn[4] = {0.0f, 0.0f, 0.0f, 1.0f};
};

// One eye's view of one solid, for drawing it: the part of the eye's image it
// covers, and, in the cube's own coordinates (its corners at plus and minus
// one), the eye and the rays through that part -- film (fx, fy), each -1 to 1
// across it, looks along fx * right + fy * up + ahead.
struct SolidView {
  int   solid = -1;
  int   x = 0, y = 0, width = 0, height = 0;   // pixels, from the image's top left
  float origin[3] = {};
  float right[3] = {};
  float up[3] = {};
  float ahead[3] = {};
};
// Draws the solids an eye sees into its image, which is bound: `width` by
// `height`, cleared, premultiplied.
using DrawSolids =
    std::function<void(int width, int height, const std::vector<SolidView>& views)>;

class Session {
 public:
  Session();
  ~Session();
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;

  // With the window made and its GL context current. False, and why, if there
  // is no runtime, no headset, or it will not draw with OpenGL. `notes` gets
  // what it could not have -- passthrough, hand tracking -- which it does
  // without rather than failing.
  bool Start(std::string* error, std::string* notes);
  // Gives everything back, on the GPU and to the runtime.
  void Stop();
  // Showing in the headset: started, and the runtime has said to begin. Until
  // then, and whenever the headset is taken off, there is nothing to wait for.
  bool Running() const;
  // The runtime has ended it -- the headset's software quit, or the cable came
  // out. The app stops it.
  bool Lost() const;

  // Once a frame, before input is read: waits for the headset's moment to
  // draw, and says where the laser points on a window `width` by `height`.
  // False when the headset is not showing anything this frame.
  bool BeginFrame(int width, int height, Pointer* pointer);
  // The solids standing in front of the screen, before `BeginFrame` (which
  // finds a hand in one), in the same pixels; and the canvas's colour, which
  // their windows on the headset's screen are filled with -- the solid stands
  // in front of its window rather than in front of a picture of itself.
  void SetSolids(const std::vector<Solid>& solids, const float background[3]);
  // Once a frame, after the window's frame is drawn and before it is swapped:
  // that frame as the screen, the solids (`draw` is handed each eye), the
  // laser, and all handed to the headset. `width` and `height` are the
  // framebuffer's.
  void EndFrame(int width, int height, const DrawSolids& draw);

  // Puts the screen in front of wherever the head is facing, upright -- or,
  // with the camera known, its middle on the line from the head to it, facing
  // the camera: square on to that line, or, matched, parallel to its picture.
  void Recentre();

  // **Where the camera filming you is** -- for now, where the right index
  // fingertip (or the right controller's tip) is when you touch the phone with
  // it. While placing, the screen, the lasers and what stands in front of the
  // screen are gone, and a small ball is at the tip, following it. Then
  // PlaceCamera puts the camera where the tip was last seen: a smiley stands
  // there, and the screen has a hole wherever it is behind it. False if the
  // tip was not seen.
  void PlacingCamera(bool on);
  bool PlaceCamera();
  // In the room's metres. False until it is known.
  bool Camera(float position[3]) const;
  void SetCamera(const float position[3]);
  // Which way the matched camera faces: room to camera, row-major, looking
  // down its +z with y down its picture (calibrate.h). A screen put facing it
  // is then parallel to its picture, so the picture's edges and the screen's
  // agree.
  void SetCameraTurn(const double rotation[9]);
  // Whether the room is the same from one session to the next (the headset's
  // stage), so a place in it is worth keeping.
  bool RoomLasts() const;
  // Where the head is, in the screen's frame (x right, y up, z out of it,
  // metres from its middle), and the screen's size in metres.
  bool HeadOnScreen(float at[3], float size[2]) const;
  // Whether the headset's recentring moved the room since this was last asked,
  // carrying the camera to a new place in it -- once.
  bool TakeRoomMoved();

  // This frame's head, hand and screen. Nothing but `head == false` until the
  // headset has said.
  void Snapshot(Body* body) const;
  // The right index fingertip, as tracked this frame; false if it is not.
  bool Fingertip(float position[3]) const;

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace sb::xr
