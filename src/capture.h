// The camera and the microphone, recorded beside a session (recording.h).
//
// ffmpeg does it, as it does everything with video here: a child process reads
// the devices and writes `camera.mkv` into the recording's folder -- the picture
// as H.264, the sound as AAC, in a container that survives being stopped
// abruptly. Nothing is shown while recording (DESIGN.md: the face is not shown
// live).
//
// **Keeping time.** Every packet is stamped with the wall clock as it arrives
// (`use_wallclock_as_timestamps`), so ffmpeg's log says, as its input's `start`,
// the wall-clock time the file's first moment was; the session records the wall
// clock at its own beginning. The difference lines the two up.
//
// Which devices: the ones named `camera` and `microphone` in settings.txt, or
// else the first of each kind DirectShow lists. Raylib-free.
#pragma once

#include <string>
#include <vector>

#include "process.h"

namespace sb::capture {

struct Devices {
  std::string camera;       // empty: none
  std::string microphone;
};

// What there is to record with. Asks ffmpeg to list the devices, which opens
// none of them.
Devices Find();

// **Every camera and microphone there is, for choosing between** (the menu's).
// Listing takes ffmpeg half a second, so it is done in the background: `Relist`
// asks, and `Listed` says what came back once it has. A choice is kept in
// settings.txt as `camera` / `microphone`; `Chosen` is what a recording would
// use -- the choice, or else the first listed -- empty for none; and `Next` is
// the one after it, round to none and back to the first.
void        Relist();
bool        Listed(std::vector<std::string>* cameras, std::vector<std::string>* microphones);
std::string Chosen(const std::string& kind, const std::vector<std::string>& listed);
std::string Next(const std::string& kind, const std::vector<std::string>& listed);

// The camera a recording would use, as ffmpeg's input arguments -- the test
// picture under SKETCHBOOK_TEST_CAPTURE, so a test turns no real camera on.
// Empty if there is none. What matching the camera to the room watches.
std::string CameraInput();

// The wall clock now, in seconds since 1970, as the capture's stamps are.
double WallClock();

class Capture {
 public:
  // Starts recording into `folder`. False, saying why, if there is nothing to
  // record with or ffmpeg would not start -- and then the session is recorded
  // without.
  bool Start(const std::string& folder, std::string* error);
  // Asks ffmpeg to finish the file properly, and waits for it.
  void Stop();
  bool Running() const { return feed_.Running(); }
  // Still recording: false if it never started or ffmpeg has given up (a camera
  // another program holds, say).
  bool Alive() const { return feed_.Alive(); }

 private:
  proc::Feed feed_;
};

// Where the camera's file is in a recording's folder, and the wall-clock time
// its first moment was, read from what ffmpeg said. False if there is no
// camera recording, or its log does not say.
std::string CameraFile(const std::string& folder);
bool        CameraStart(const std::string& folder, double* wallClock);

}  // namespace sb::capture
