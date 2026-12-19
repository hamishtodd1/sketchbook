# sketchbook

An infinite pan/zoom canvas for exploring mathematics through programming. A box
holds GLSL and reads as the mathematics it says; a value with no number gets a
knob, a function gets a window to be seen in, and dragging a knob changes
everything that depends on it at display rate. C++20 on
[raylib](https://www.raylib.com/).

![the initial screen](docs/screenshot.png)

`DESIGN.md` says what the program is and why it behaves as it does.
`TECHNICAL.md` says how that is kept in the code.

## Building

raylib is pulled in by CMake at configure time, so the only prerequisites are a
C++20 compiler and CMake 3.20+. The first configure clones and builds raylib and
takes a few minutes; after that it is cached in `build/_deps`.

```sh
cmake --preset mingw        # MSYS2 GCC; use --preset default for MSVC
cmake --build --preset mingw
./build/sketchbook.exe
```

The `mingw` preset points at `C:/msys64` and drives the build with MSYS `make`.
Building while the app is open works: the running copy is moved aside, not
overwritten.

The app opens the canvas you last worked on. To open a particular one, pass it
on the command line (`sketchbook.exe path.sketch`, or `--open path.sketch`) or
drop it on the window. `sketches/demo.sketch` is a deck of six slides with one
of everything on it -- reals and their knobs, functions and their plots, a
shader, an algebra, prose, a picture and a video. Click a slide's rim to go to
it, then use the arrow keys.

## Using it

| Input | Action |
| --- | --- |
| Right-drag (or middle-drag) | Pan |
| Drag one finger | Pan |
| Wheel, trackpad pinch, two-finger pinch | Zoom, from a tenth to eight times -- over a conversation, scroll it; inside a picture, surface, volume or space window, that window's own zoom |
| Drag a window's bottom-right grip | Resize it, keeping its shape (a conversation: width and height apart) |
| Type with nothing selected | Start a new box where you are looking |
| Click a box | Put the caret there; the box turns into code |
| Click away | Put it back; rebuild if the text changed |
| `Ctrl`+`Enter` | Rebuild the box being edited |
| Hover a line | Show it as code, with the value the app chose in blue |
| Drag a knob on a number line | Choose that variable's value; it settles on a notch it passes near (Alt: not) |
| Hover a knob, press play | Swing the value back and forth |
| Press a number line off its markers | Make a new variable there |
| Right-drag a number line | Scroll that axis |
| Right-drag, or two-finger drag, a 3D window | Turn it |
| Left-drag inside a volume | Pan the cloud within its cube: its `vec3` argument is the cube's middle, and moves; a sphere filled with the cloud's colour there marks it while you point at the volume, pan, or point at the argument in the box |
| Hold the pointer on the rim of a viz box, or of a box with `DisplayWindow(...)` | A list of the functions it can define, each with two sentences |
| Hover a window once you have panned, zoomed or turned it | Reset view, above its top-right corner: the view back as it opened (a volume's argument too) |
| Hover a number line with a value off its ends | Reset view, above its top-right corner: fits the line to everything on it |
| Drag across a box's text | Highlight it |
| Double-click a name | Highlight the whole name |
| Drag highlighted text out of the box | That variable gets a number line of its own |
| `Ctrl`+drag a marker, curve or point | Pull it out into a window of its own; a sample of a spread brings the whole spread |
| Hover any window's edge, drag the rim | Move it; drop on another of its kind to merge |
| Drag a window onto the cross | Close it |
| Drag the background | Lasso a selection |
| `Delete` | Throw the selection away |
| `Ctrl`+`C` / `X` / `V` | With a caret, the text; without one, the selected boxes |
| `Ctrl`+`Z` | Undo -- the box's own with a caret, the canvas's without |
| `Ctrl`+`Y` or `Ctrl`+`Shift`+`Z` | Redo -- the box's own with a caret, the canvas's without |
| `Ctrl`+`A` | Select all of the box |
| `Left` / `Right` with something highlighted | Put the highlight down, the caret at its start / end (at every caret) |
| `Ctrl`+`Home` / `Ctrl`+`End` in a box | The caret to the start / end of the box |
| `Ctrl`+`Up` / `Ctrl`+`Down` in a box | The caret up / down seven lines, or to the top / bottom |
| `Alt`+`Up` / `Alt`+`Down` | Move the caret's line, or the highlighted lines, up / down one |
| `Tab` / `Shift`+`Tab`, `Ctrl`+`/` | Indent, outdent, comment the highlighted lines |
| `Ctrl`+`D` | Highlight the name at the caret; again, add the next place it is written, with a caret of its own |
| `Ctrl`+`Shift`+`D` | Skip: let go of the newest highlight and take the next one instead |
| `Alt`+`D` | With several carets: count on from the first highlight (4 4 4 to 4 5 6, a a a to a b c) |
| `Escape` | With several carets, back to the first one |
| `Home` with no caret | Frame what is on screen |
| Panned off everything | A blue arrow at the window's edge points at the nearest thing |
| Click a slide's rim | Go to that slide |
| `left` / `right`, or a two-finger swipe, on a slide | Previous / next slide |
| Drag a picture's other corners | Crop it |
| Drop a file on the window | A picture, a video, or a canvas to open |
| `Ctrl`+`S` / `Ctrl`+`O` | Save / open a canvas |
| Click the orange spark in an error balloon | Open a conversation with Claude that asks what is wrong and how to fix it |
| `Esc` | The menu, in two columns when there is room: canvases (new, recent, save, open, insert) and slides; then a conversation with Claude, recording and its camera and microphone, how boxes read, the API key, fullscreen and VR |

Canvases save themselves as you work. A canvas that never came from a file is
given one under `%APPDATA%/sketchbook/untitled`; `Ctrl`+`S` gives it a name, and
closing the app on it asks for one (cancel, and it is not kept). The
format is plain text, one record per line, so a canvas diffs and merges like
source.

A box whose first line starts with `\text` is prose: it is written in as words,
wraps to a measure set by the bar on its right edge, and has bold, italic and
justification controls above it.

Video needs `ffmpeg` and `ffprobe` on the path.

`--animate_text_transition "float a = 1.;"` opens a window that shows a line of
code turning into its LaTeX and back, three times, then closes. Given two lines,
`--animate_text_transition "float c = a / b;" "$a b^{-1}$"`, it shows one formula
turning into the other; a side in `$...$` is LaTeX as it stands, and anything
else is code, read.

**Record**, in the Escape menu (in VR, "Record (no calibration!)" until the camera has been put with `Ctrl+Shift+3` and matched to the room), records the session into a new folder under
`Videos\sketchbook` (a red light top right says so, once the camera has started;
the same button stops it),
with your camera and microphone beside it. The menu's **Camera** and
**Microphone** rows say which (held still on, a tip says so); pressing one goes on to the next there is, and
round through none. Unchosen, they are the first ffmpeg finds (a laptop's own
webcam, often). The choice is the line `camera <name>` or `microphone <name>`
in `%APPDATA%\sketchbook\settings.txt`.
**VR**, in the Escape menu (or `--vr`), shows the canvas in a headset as a screen
in the room, over passthrough; the window goes on showing it too. A Quest needs
Meta Quest Link, with *Developer Runtime Features* and *Passthrough over Meta
Quest Link* on under Settings > Beta. Or Virtual Desktop, with its passthrough
on, keyed on magenta (the space behind the screen is painted that colour); its
passthrough *hands* option cuts halos round your hands, and is best off. For
hands rather than controllers, hand tracking has to be on in the headset's own
settings: it switches between the two by itself when the controllers are put
down or picked up, and the app uses whichever it is given. Your hands and the
controllers are drawn as grey stand-ins, since the board hides the real ones.

| Input | Action |
| --- | --- |
| Either hand, index or middle fingertip within 2.5 cm of the board | Points straight in from the index tip; the fingers' shadows show on the board, and a fingertip pushed into the board goes behind it |
| Index finger to thumb, at the board | Click; hold to drag. A rod from thumb to the nearer fingertip shows how close the pinch is; its mark is where it counts |
| Middle finger to thumb, anywhere; a side button, anywhere | The right button: move the canvas |
| Point the right controller; its trigger / its side button | The laser, its arrow on the board; left click / right click |
| The left controller's tip on the board; its trigger / side button | Points there; left click / right click. Either tip within a few cm of the board points straight in; touching it makes a ripple, not a click |
| Both side buttons (or both middle fingers to thumbs), then move the hands apart or together | Zoom in or out about where the right points: what the wheel does there, so over a number line, plot or volume, that window's own zoom. Let one go and the other moves the canvas again |
| Hand or controller tip inside a volume's cube, then pinch / trigger and turn or move | Turn the volume, and move its cloud in the cube: the point you took hold of stays at your hand (`sketches/volume.sketch`) |
| `Ctrl+Shift+2`, or the headset's own recentring | Put the screen in front of you again: upright, or, once the camera is known, with the camera behind its middle: square on to the line from it to your head, or, once matched, parallel to the camera's picture |
| Hold `Ctrl+Shift+3`, put your right index fingertip (or controller tip) on the phone filming you, let go | While held, the screen is gone and a small ball follows the tip. Let go: that is where the camera is: a smiley stands there, and the screen has a hole where it is behind it: one rectangle, the same for both eyes, with the face floating in it and a small ball at the camera. Then four seconds, counted down on the screen, to put your head where you will be, and the screen comes to it |
| **Escape menu** > Match the camera to the room | The camera's picture, live: pinch (or pull the trigger) where it can see your hand (or the right controller), hold still, then point at your fingertip (or the controller's tip) in the frozen picture and pinch on it; the words on the screen say which, for what your right hand is. Ten or more, near the phone and far from it; the yellow dots should then sit on your fingertips. `Enter` keeps it, `Backspace` takes the last back, `Escape` leaves |
| The keyboard and the mouse | As always; with no hand at the board, the mouse's arrow is drawn on it |

A recording made in VR with the camera matched is edited as mixed reality: the
phone's picture, with the screen, the right controller's laser and eyes on the
headset drawn over it from where the phone was -- all mirrored when the phone
was behind the screen, so the writing reads the right way round. Your hands are never shown: a
recording keeps only each fingertip's place and whether it was pinching. In the
editor, `[` and `]` move the phone's picture a frame later or earlier (`Shift`:
a tenth of a second); the last you set is where the next recording starts.

`sketchbook.exe --edit <folder>` opens one in the editor (the folder's name alone will do, for one in `Videos\sketchbook`):

| Input | Action |
| --- | --- |
| `Space` | Play / pause |
| Drag on the timeline | Scrub; a press on a piece also selects it |
| `C` | Cut at the playhead |
| `Delete` or `Backspace` | Take the selected piece out and close the gap (ripple delete); on a selected transition, make the cut snap |
| `T` | Take the selected transition away, or put it back |
| Drag a transition's right edge | Make it longer or shorter |
| Drag the face, or a box, on the monitor | Move it there from this moment on (its corner resizes it) |
| `F` | Take the face off, or put it back |
| Right-drag, wheel on the monitor | Move, zoom the camera from this moment on |
| `B` | Give the camera back to the recording |
| Click a diamond under the timeline | Select that key; `Delete` removes it |
| **Settings**, then a tick | Give that switch (the mouse pointer) a timeline |
| Drag on a switch's timeline | Make a block, where it is on; drag a block's edges or middle to change it, `Delete` removes it |
| **Settings** > Add sound..., or drop a sound file on the window | Lay it under the video at the playhead, on a timeline of its own |
| Drag a sound; its edges | Move it; trim it |
| `Up`, `Down` with a sound selected | A decibel louder, quieter |
| `Ctrl`+`Z`, `Ctrl`+`Y` | Undo, redo |
| Wheel / `Shift`+wheel over the timeline | Zoom it about the pointer / slide it |
| `Left`, `Right` (`Shift`: a frame) | A second back or on |
| `Home`, `End` | Either end |
| Press or drag on the *smoothing* lane, under the keys | A point of how much the hands' motion is smoothed there: higher is smoother, the bottom is as recorded; `Delete` removes the chosen point |
| `Ctrl`+`R` | Render the edit to `video.mp4` in the recording's folder (1080p, 60 fps); `Escape` stops it |

The editor shows the video as it will be: the canvas framed 16:9, with your face
in the corner. Where a piece was taken out, half a second of transition (purple)
moves what was there to what comes next; clicking it selects it. A move of the
face, a box or the camera is a key at the playhead (diamonds under the timeline:
camera, face, boxes), reached over the half second before it and held after.
Under the keys, the purple *smoothing* line says how much every motion the
hands made -- knobs dragged, windows carried, the camera, the pointer, a
volume's cloud -- is smoothed at each moment; each keeps its start and its end.
The microphone plays along, cut as the pieces are, and is silent through a
transition; the rendered video has the same sound. Every change is saved at
once, to `edit.txt` in the recording's folder; the recording itself is never
changed.

## Licence

The bundled fonts are OFL; see `assets/fonts/LICENSES.md`. raylib is zlib/libpng.
