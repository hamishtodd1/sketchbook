# To try

What has been built and only Hamish can check: with the headset on, with the
camera, or just by looking. Claude keeps it: adds what it builds, takes off what
has been tried (what was found goes into `DESIGN.md` or gets fixed), and asks
now and then whether one group fits the time there is.

Grouped by what has to be set up, so the time there is can go on a group that
fits it.

## Desktop only -- five minutes

- **Oriented Pga** (`sketches/Oriented Pga.sketch`, Escape > Open): an
  OrientedPga window, 3D, with a lit raindrop in it standing point up; it
  orbits on the right button. `size` in the raindrop box is a knob.
- **A path in the Plane.** In LieCircleGeometry, `raindrop` now has a Plane
  window beside its box: a polyline in raindrop's colour, with 24 little
  squares at its corners only while you point at it (or at one of its inputs). It is 0.04 across, so wheel in on it (about the middle) to see it.
  Its 24 inputs, 0 to 1, are on the number line under the box, beside `t`'s
  knob. Point at a square: it and its input are boxed and joined, the input is
  wired to `t` and the square to the return line. Ctrl-drag one of the inputs
  off the line: all 24 come out together onto a new line.
- **What a viz box can define.** Hold the pointer still on the edge of a viz
  box (Oriented Pga's `Viz(Una, ...)` box): after half a second a dark card
  beside the pointer lists `shape`, `vert`, `copies`, `frag`, `position`,
  `grab`, `drag` and `example`, with `Una` in their heads. On the
  `DisplayWindow` box: what the declaration takes. On LieCircleGeometry's or
  the vizes sketch's `Viz(RToR, "Plot")`: `frag`, `grab`, `example`. Pressing on
  the rim still moves the box, and the card goes.
- **A declared window's cuboid.** In Oriented Pga add `, true` as the last
  argument of `DisplayWindow(...)`: the window gets Space's walls, floor and
  edges. Make `size` 3 and add `vec4 frag(Una v, vec3 p, vec3 n, vec2 uv) {
  cutOutside(p); return sbLit(p, n); }` to the viz box: the raindrops stop at
  the walls. With 2 instead of 3, the line is an error.
- **Widening in `vert`.** In Oriented Pga's viz box, `Even quat = vN * e2; quat.e += 1.;`
  (no `toEven`) compiles, and the raindrops look as they did with it.
- **Ask Claude from an error.** Make a box fail (`float b = a +* 2.0;`): the
  balloon has an orange spark under its copy button. Click it: a conversation
  opens nearby, already asking what is wrong with that box, and Claude
  answers. (Costs one question, about 8 cents.)
- **Ctrl with Home, End, Up and Down.** In a long box (the vizes sketch's
  Volume viz), Ctrl+Home puts the caret at the very start, Ctrl+End at the very
  end; Ctrl+Up and Ctrl+Down jump seven lines, stopping at the top or bottom.
  With Shift held, each highlights.
- **Alt+Up and Alt+Down move lines.** In a box, put the caret on a line and
  press Alt+Up: the line swaps with the one above, the caret still on it.
  Highlight across two lines and press Alt+Down twice: both move down two, still
  highlighted. Ctrl+Z puts each move back.
- **Left and Right put a highlight down.** Highlight a word (double-click, or
  Shift+arrows), press Right: the caret is at its end, nothing highlighted;
  again with Left: at its start. With Ctrl+D's several highlights, every one
  does the same.
- **Definitions shared between boxes.** In Oriented Pga, the viz box uses
  `e1230` from the box that defines it, with no error. Use `e0` in another box
  too: no error. Then make `e0` lean on a knob (`float k = 1.0;` and
  `Una e0 = k * e4 + e5;`): still no error, and dragging `k` changes what the
  other box shows, without a recompile. Add `e0 = e5;` further down its box: the
  other box now says `e0` is not shared because its box assigns it again. Last,
  in two new boxes write `Una p = q + e1;` and `Una q = p;`: each says the other
  is defined in terms of itself.

## Desktop and the webcam -- about fifteen minutes

- **The sound in time, with the headset's microphone.** With the laptop's
  microphone it is now 80 ms late, which is fine; Virtual Desktop's goes over
  Wi-Fi as well. Choose it, record, and knock the controllers together three
  times, silent between, for Claude to measure. And in `--edit`, does the face
  still feel behind the canvas while playing? (In the file it is not.)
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
- **Placing the camera by holding Ctrl+Shift+3.** While held: the screen,
  lasers and volumes gone, a small ball at your fingertip (or controller tip)
  following it. Let go with it on the webcam: the ball stays there.
- **The screen faces the camera.** Hold Ctrl+Shift+3, let go with the
  controller's tip on the webcam: a countdown from 4 at the top of the screen; put your head where
  you will be, and at 0 the screen comes to you, square on to the line from the
  webcam to your head (tilted, if the webcam is low), the webcam -- the hole --
  in the middle of it. Ctrl+Shift+2 then does
  the same. In a fresh VR session, before the camera is put, Ctrl+Shift+2 is
  upright.
- **The screen parallel to the camera's picture.** With the camera matched,
  Ctrl+Shift+2 (or the countdown after Ctrl+Shift+3): record, and in `--edit`
  the windows' edges should run with the video's edges, the camera still
  behind the middle of the screen.
- **"Record (no calibration!)"** in the Escape menu in VR until the camera is
  put (Ctrl+Shift+3) and matched; then plain "Record".
- **The headset with its front cut off.** In a mixed-reality recording: a very
  light grey open pill where the headset is, its inside seen, the eyes at its
  back where yours are, looking about and blinking. Turn your head side-on to
  the webcam: the pill's wall hides the eyes and the real headset shows. Its
  size and depth right?
- **Scrubbing back in the editor.** Drag the playhead backwards slowly, then
  fast: the webcam picture follows (a few pictures a second) and settles on
  the right moment when you stop.
- **The mixed-reality video mirrored.** Open a recording made with the camera
  matched (`--edit "volume 2026-12-16 215615"`): you are mirrored, the writing
  reads the right way round, and panning moves the writing, the cube and the
  laser together.
- **The eyes and the picture in time**: the picture now starts 120 ms later
  than the room (measured). Do the eyes on the headset move with it? If not,
  `[` / `]` (Shift: a tenth of a second); the note says how many ms, and later
  recordings start there.
- **The face floats in the hole.** With the camera put (Ctrl+Shift+3) and
  behind the screen: a tiny plain ball (6 mm) at the camera, and the face, smaller,
  in the middle of the rectangle just in front of the screen, moving with it as
  you move your head. Easier to look at? The size right?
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
  your hand. Enter keeps it. No cube should stand over the picture now, and the
  words should talk of the trigger and the controller's tip while you hold the
  controllers, of pinching and your fingertip with hands. The picture is
  mirrored.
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
