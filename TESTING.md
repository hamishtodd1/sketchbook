# To try

What has been built and only Hamish can check: with the headset on, with the
camera, or just by looking. Claude keeps it: adds what it builds, takes off what
has been tried (what was found goes into `DESIGN.md` or gets fixed), and asks
now and then whether one group fits the time there is.

Grouped by what has to be set up, so the time there is can go on a group that
fits it.

## Desktop only -- about ten minutes

- **The window comes back as it was.** First, if it opens fullscreen, Escape >
  Leave fullscreen (fullscreen wins over everything, and yours was on). Then
  maximize it, close, reopen: maximized. Un-maximize, move and resize it,
  close, reopen: there, that size.
- **Closing a new canvas asks for a name.** Escape > New canvas, type something,
  close the window: Save As comes up. Cancel, and it should not be in Recent
  next time; do it again and save, and it should be where you saved it. A new
  canvas left empty closes without asking.
- **A window of your own.** In a box, `DisplayWindow("Circles", 2);`; in another,
  `Viz(float, "Circles");` with a `shape` and a `vert` (a ring of radius `v` is a
  good start); in a third, a couple of `float`s. They should get a Circles
  window with a gradient behind it; right-drag pans it, the wheel zooms about
  the pointer. Then `DisplayWindow("Blocks", 3);` and a viz there: the window
  orbits on the right button and its values are lit. Your LieCircleGeometry
  sketch (in Recent) is the real test.
- **Reset view.** Pan or zoom a Plot, a Plane, a Surface, a volume, a Space
  window and the LieCircleGeometry window, then point at each: Reset view just
  above the top-right corner, level with the name, which puts it back. Untouched,
  or after a reset, no button. Scroll a number line until a knob is off its
  end: the button comes up, and pressing it brings every knob back in sight.
  Pressing it where it overlaps a box above should not put the caret in the box.

- **Panning a volume** -- now also with the caret in its box, which stopped it
  before. In `sketches/volume.sketch`, left-drag inside the volume: the cloud moves with the pointer, the cube's edges stay where they
  are, and a small sphere shows at the middle (and `q` lights up in the box).
  Right-drag turns it as a ball under the pointer: the near side follows the
  pointer whichever way it is dragged. Hover `q` in the box: the sphere shows. Point at it
  once it is panned: Reset view above its top-right corner puts the cloud, the
  turn and the zoom back.
- **The way back.** Pan right off everything: a blue arrow at the window's edge
  should point at the nearest thing, and following it gets you back. Zoom all
  the way out and in: it stops at a tenth and at eight times.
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

## Desktop and the webcam -- about fifteen minutes

- **A recording, start to finish, with the laptop's webcam.** Escape > Record,
  type and talk for twenty seconds, clap once where the webcam can see, Escape >
  Stop recording. Then `sketchbook.exe --edit <the folder in Videos\sketchbook>`:
  the clap should land with what the canvas was doing, and the sound should be
  there.
- **Smoothing a recording.** Record a minute of dragging knobs, carrying a
  window and panning (shakily, on purpose), then open it with `--edit`. On the
  *smoothing* lane under the keys, press high up somewhere in the middle: the
  motions there should go smooth, each starting and ending where it did. Drag
  the point down and they are as recorded again. Render, and check the video
  has it too.

## The headset -- about ten minutes

- **The keys are Ctrl+Shift+2 and Ctrl+Shift+3** now, without Alt.
- **The screen's new place**: 4 cm further away, its top 2 cm above the eyes,
  its bottom where it was.
- **Zoom by the hands' distance.** Both side buttons held, pull the controllers
  apart: the canvas zooms in about where the right laser is; together, out.
  With the laser on a number line, the line's scale changes instead. With
  hands (the tickbox), both middle fingers on their thumbs, about the spot
  straight in from the right hand.
- **The smiley after a recentre.** No smiley when VR starts. Put the camera
  with Ctrl+Shift+3, then recentre with the system button: the smiley should
  stay on the webcam.
- **Back to panning after a zoom.** Hold the right side button and pan, add the
  left side button and zoom, let the left go: panning again. The same on a
  number line: its scroll, then its zoom, then its scroll.
- **The smaller smiley.** 60% of the size it was; the hole is about three
  quarters, since part of it is so each eye sees the whole face. Is it too
  big a hole?
- **Hands at the board.** With hand tracking on in the Quest's settings, put
  the controllers down for a few seconds, till it switches to hands: a grey
  stand-in of each hand should show. Raise a hand to the board:
  from about 3.5 cm the fingers' shadows show, and from 2.5 cm the arrow follows
  the index tip (hover effects should show). Index to thumb clicks, middle to
  thumb is the right button; does the arrow stay put as you pinch? Either hand.
  Too dark, too soft, too late? Then pick the controllers up again: they
  should take over by themselves.
- **A hand sinks into the board**: push a fingertip through it and it should
  disappear behind it.
- **The pinch rod**: a thin white rod from the thumb tip to the nearer of the
  index and middle tips, with an orange tick; bring the tip to the tick and it
  should turn blue and count. Does the tick sit where a pinch feels made?
- **Moving the canvas from anywhere**: the middle-finger pinch, or a
  controller's side button, held well away from the board, then move: the
  canvas pans.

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

- Virtual Desktop's recentring moves the room, and the camera *match* (for
  mixed reality) is not carried with it, as the smiley's spot is: match the
  camera after the last recentre.
- A finger held on a number line (touchscreen) makes a stray value before a
  pull; never tried on a touchscreen.
