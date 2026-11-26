# To try

What has been built and only Hamish can check: with the headset on, with the
camera, or just by looking. Claude keeps it: adds what it builds, takes off what
has been tried (what was found goes into `DESIGN.md` or gets fixed), and asks
now and then whether one group fits the time there is.

Grouped by what has to be set up, so the time there is can go on a group that
fits it.

## Desktop only -- about five minutes

- **A derived value's marker does nothing when pressed.** On a number line, press
  `c` in `c := a + b`: nothing should happen, and no new `float` line should appear.
- **A new marker gets a name nobody has.** With another box defining `a`, press a
  bare number line: the new value should be `b` or later, with no "also defined
  in another box" error.
- **The volume turns as before.** `sketches/volume.sketch`: right-drag across
  turns it round its own up, dragging down tips its top towards you, the wheel
  moves in and out. An older canvas's volume should open facing the way it did.
- **Camera and Microphone in the Escape menu.** They should say *Surface Camera
  Front* and *Microphone (Virtual Desktop Audio)*. Pressing one goes on to the
  next, and round through *none*. (The Virtual Desktop microphone is the
  headset's, and may be silent while Virtual Desktop is not running: *Surface
  Stereo Microphones* is the laptop's.)

## Desktop and the webcam -- about ten minutes

- **A recording, start to finish, with the laptop's webcam.** Escape > Record,
  type and talk for twenty seconds, clap once where the webcam can see, Escape >
  Stop recording. Then `sketchbook.exe --edit <the folder in Videos\sketchbook>`:
  the clap should land with what the canvas was doing, and the sound should be
  there.

## The headset -- about ten minutes

- **The keys are Ctrl+Shift+2 and Ctrl+Shift+3** now, without Alt.
- **The screen's new place**: 4 cm further away, its top 2 cm above the eyes,
  its bottom where it was.
- **Zoom on a number line.** Both side buttons with the laser starting on a
  number line: the line's scale changes about its middle, not the canvas's.
- **The smiley after a recentre.** Put the camera with Ctrl+Shift+3, then
  recentre with the system button: the smiley should stay on the webcam.
- **The smaller smiley.** 60% of the size it was; the hole is about three
  quarters, since part of it is so each eye sees the whole face. Is it too
  big a hole?
- *Hands, when you feel like it*: pinching worked but "wasn't great" -- what was
  wrong with it?

## The headset and the webcam: mixed reality -- half an hour

- **Matching the camera to the room**, with the webcam as the camera. Escape >
  Match the camera to the room; pinch (or right trigger) at ten or more places the
  webcam can see -- near and far, high and low; the yellow dots should then sit on
  your hand. Enter keeps it.
- **A recording in VR, seen from the webcam.** Record a short session in the
  headset, turning a volume once. Open it with `--edit`: the webcam's picture
  with the board, the lasers and the eyes on the headset drawn over it from where
  the webcam is; `[` and `]` line the picture up with the canvas. The volume's
  cube should stand in front of its window, seen from the webcam, and turn when
  it was turned.

## Known, and left for now

- Hand tracking is usable but not good.
- Virtual Desktop's recentring moves the room, and the camera *match* (for
  mixed reality) is not carried with it, as the smiley's spot is: match the
  camera after the last recentre.
- A finger held on a number line (touchscreen) makes a stray value before a
  pull; never tried on a touchscreen.
