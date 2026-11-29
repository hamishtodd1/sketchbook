# sketchbook

An infinite pan/zoom canvas for **exploring mathematics through programming**.
C++20 on raylib. Boxes hold GLSL and read as LaTeX; values get knobs; functions
and values are drawn by vizes in display windows.

Three documents, and which one wins:

- **`DESIGN.md`** -- what the program is and every decision about how it behaves,
  with the reasons. Written for Hamish to read. **It wins**: if the code or
  another document disagrees with it, the other one is wrong, or it is a question.
- **`TECHNICAL.md`** -- how those decisions are kept in the code: mechanisms, file
  names, measurements, and lessons learnt the hard way. **Read the section for an
  area before changing that area.**
- **`README.md`** -- building, and the inputs, for someone using the program.

## Build and run

```sh
cmake --preset mingw          # or --preset default for MSVC
cmake --build --preset mingw
./build/sketchbook.exe
```

Building while the app is open works (the running exe is moved aside). Dev
flags: `--screenshot <file.png> --frames <n> --width <w> --height <h>`,
`--open <file>`, `--vr`, `--verbose`, `--assemble <file>`, `--describe`, `--converse "..."`,
`--animate_text_transition "<code>" ["<code or $latex$>"]`, `--edit <recording>`
(with `--playhead <s>`, `--play`, `--edit-keys`), `--list-devices`; `--dev-keys`
has `record`, `menu`, `match` (the camera-matching screen, without VR), `newbox:`, `drop`, `pan:`, `zoom:factor,seconds`, `volpan:dx,dy` (the first volume panned), `maximize`, `mouse:x,y,down` (the mouse injected from the next frame on, as the VR pointer is), `wait:frames`. **Never record with the real
camera or microphone in a test**: set `SKETCHBOOK_TEST_CAPTURE=1`.
How to test on this machine
without disturbing Hamish's own session is in `TECHNICAL.md`, *Building and
testing* -- read it before launching anything.

## Working agreement

- **Ask questions often.** Hamish is still working out what this program is.
  Questions should be short, concrete, and understandable without re-reading the
  codebase. Mix immediate ("what should the caret do here?") with long-range
  ("should a value ever be shared between two equations?").
- **Expect churn.** Things will be changed, changed back, and rewritten from
  scratch. Prefer designs that are cheap to throw away over designs that are
  general. Do not build abstraction for a requirement that has not been stated.
- **The goal is a statement, not a feature list.** We are trying to get the
  LaTeX <-> GLSL relationship down to something that can be written in a few
  paragraphs.
- **When a decision is made, record it in `DESIGN.md`** and delete whatever it
  supersedes; put how it is done in `TECHNICAL.md`. One place for each thing:
  a fact stated in two places drifts.
- **If a request contradicts `DESIGN.md`, say so before implementing it.** A
  contradiction left standing is how the vizes drifted (`DESIGN.md` §9).
- **`TODO.md` is what is decided on in outline and not built yet**; an item goes
  when it is built or dropped.
- **`TESTING.md` is what Hamish still has to try**, grouped by what it needs set
  up (desktop, webcam, headset). Add to it whatever is built that only he can
  check; take off what has been tried. While it has anything in it, end every
  second reply or so with one short question naming a group and its time ("Got
  five minutes for the desktop checks?") -- his time and setup vary, so it is
  his call which, if any.
- **`prompt/system.md` tells Claude-in-the-app how the language works and how
  the app is used.** When the language, the windows, or how anything is driven
  (a control, a key, the menu, VR, recording) changes, change it too, or the
  Claude in the app is told something false -- or nothing, and cannot answer
  "how do I...?".

## Hard rules

Each is argued for in `DESIGN.md` and explained in `TECHNICAL.md`.

- **A value never recompiles.** Every number a variable is given is a uniform;
  dragging, playing, typing a number and undoing any of them compile nothing.
- **Cost is proportional to what is on screen**, and nothing is redone whose
  inputs have not changed. The frame budget is 8.3 ms. Measure before optimising.
- **Deleting leaves nothing behind**: GPU objects released by hand, pointers into
  blocks cleared first, everything that grows bounded, child processes stopped.
- **Every edge is smooth**: render targets multisampled, shader edges as coverage.
- **raylib stays extractable**: new logic in raylib-free files, no raylib types in
  domain headers, drawing through the existing helpers.
- **How a type is drawn is a viz**, written in a vizes sketch (`vizes/`) or on the
  canvas -- not new C++ in a dw.
- **The page and the shader never disagree** about what a line means.
- **A renamed spelling is renamed, not aliased**; the sketches are rewritten.
