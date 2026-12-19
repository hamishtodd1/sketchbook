# sketchbook: how it is kept

How the decisions in `DESIGN.md` are kept in the code: mechanisms, file names, and
the things learnt the hard way. Read the part for an area before changing it. If
this file and `DESIGN.md` disagree, `DESIGN.md` wins -- fix this one, or ask.

---

## Building and testing

```sh
cmake --preset mingw          # or --preset default for MSVC
cmake --build --preset mingw
./build/sketchbook.exe
```

raylib is pulled in by CMake at configure time (cached in `build/_deps`). The
`mingw` preset points at `C:/msys64` and drives the build with MSYS `make`.
Assets are copied next to the executable after each build, and the binary falls
back to the source tree (`SKETCHBOOK_SOURCE_ASSET_DIR`); the built-in vizes are
found through `SKETCHBOOK_VIZES_DIR`, the repo's `vizes/`.

**Building while the app is open works.** Windows will not overwrite or delete a
running executable but will rename one, so a step before the link moves the old
`sketchbook.exe` aside (`cmake/MoveAsideRunning.cmake`) and writes the new one
under the usual name. A moved-aside copy is deleted by the first build after
nothing is running it. One build directory; nobody closes anything.

**Dev flags**: `--screenshot <file.png> --frames <n> --width <w> --height <h>`
capture a frame without anyone at the keyboard; `--open <file>` opens a canvas;
`--verbose` turns the log filter off; `--assemble <file>` prints the shader a
box's lines become (or, for a viz box, its three programs); `--rewrite <file>`
prints a file with its operators rewritten; `--overloads` prints the built-in
operator overloads.

**Testing on this machine.**

- Hamish usually has his own `build/sketchbook.exe` open. Never kill it -- only
  the test instances launched with test flags. **Except in VR testing**, when
  he wants it closed (`CloseMainWindow`, so it saves) after each build and
  started again with `--vr`, its stdout and stderr to a log; stderr is
  unbuffered (`main`), so the log can be read while it runs.
- A launch without `--open` opens his most recent canvas, so every interactive
  test opens a **scratch copy**, never a file in `sketches/` directly.
- Back up `%APPDATA%\sketchbook\recent.txt` before `--open` runs and restore it
  after, or the scratch copies leak into his recent list. Delete any untitled
  files a test creates.
- Tests pass `--width`/`--height`, so they never go fullscreen or touch
  `settings.txt`.
- **Drive the app from inside, and capture only its own frame.** `--screenshot`
  reads sketchbook's framebuffer; a copy of the desktop (PowerShell's
  `CopyFromScreen`) captures whatever is on top, and once caught Hamish's other
  windows when the test window lost focus. Synthetic input (`keybd_event`,
  SendKeys) has the same flaw: it goes to whatever has focus. So behaviour is
  driven by dev flags -- `--converse "..."` opens a conversation and says that in
  it -- and read back from the log (`CLAUDE:` lines name every tool used and the
  reply). If desktop input is ever unavoidable, ask first.
- A capture does not auto-save (see *Saving*), so screenshot runs cannot damage a
  canvas.
- A sweep of every sketch in `sketches/` with `--verbose`, grepping for errors,
  is the quickest whole-app check; `demo.sketch` has one of everything.
- **A crash prints where it was** (`crash_win32.cpp`): the fault code and the
  faulting thread's stack, unwound from the fault, as offsets into the exe.
  `nm -C build/sketchbook.exe | sort` turns an offset (plus 0x140000000) into
  the function it is in -- no debug build needed. The log flushes every line, so
  the last thing said before a crash is never lost.

---

## A value never recompiles

**Every number a variable is given is a uniform, at all times**: the one injected
for `float a;`, one typed into a declaration, and one typed into an assignment
further down -- at the top of a box or inside a function. The shader does not
contain the number at all.

- **A variable is a GLSL local (or global); each literal assigned to it is a
  uniform.** `foo` declared on line 2 and assigned on lines 9 and 13 gets `foo_2`,
  `foo_9` and `foo_13` -- named for the box as well, `foo_9_12`, since a function
  from one box is compiled into another (see *Sharing*). The lines read
  `float foo = foo_2;  foo = foo_9;  foo = foo_13;`.
- **Dragging moves the governing literal**: `Variable::GoverningLiteral(line)`,
  the last at or before the reading line.
- **A rebuild that comes out the same is not compiled.** `Program::Rebuild`
  compares the shader it assembled with the one running; if they match -- which
  they do whenever only these numbers changed -- it hands the numbers over as
  uniforms and stops. Undo goes through this too: a step gives a box its old lines
  back (`RestoreLines`) rather than building a new one.
- **A drag writes the number into the text** (`WriteLiteral`, `WriteColorLiteral`)
  as it goes, for a literal that is typed there; an injected one has no text.
- A **colour** is three numbers behind one `vec3` uniform; a **multivector** is
  its members behind one `float[n]` uniform (`Literal::components`,
  `Literal::array`). They are saved as one `val` record per part: `val c.r`,
  `val p.e012`.
- **A compile shows as the busy cursor** (`busy.*`): it runs on the drawing
  thread, so no frame can say so; the system cursor is the one thing still drawn.

The checks: drag a knob and nothing compiles; type a new number into a
declaration and nothing compiles; undo either and nothing compiles. Count shader
loads in a `--verbose` log with and without the gesture.

---

## Performance

What already protects the frame budget, and must not be undone:

- **Font atlases are cached on a size ladder with an LRU** (`fontstore.*`), so
  zooming does not re-rasterise every glyph. **The LRU may not evict anything used
  since the frame began**: a glyph hands its caller a pointer straight into an atlas
  texture, so evicting mid-frame dangles that pointer (letters come out as smudges)
  and rasterises a whole face inside the frame. Over budget with nothing evictable,
  the cache runs large for a frame.
- **The atlas is packed by each glyph's own rectangle**, with a skyline packer in
  `BuildFont`, not by raylib's `LoadFontFromMemory`, which assumes no glyph is
  taller than its nominal size. KaTeX's Size1..Size4 glyphs are several times it;
  one was placed past the end of the bitmap and read past it again -- an access
  violation in `memcpy` on whichever rung the zoom landed on. A glyph that still
  will not fit is made empty.
- **Nothing is measured off an atlas.** Advances and outline boxes come from the
  font's own tables (`hmtx`, `glyf`), exactly proportional to size. raylib's
  advances are whole pixels at the rung rasterised, so a window changed size as
  the canvas zoomed. Check: render a box at several zooms and divide by the zoom.
- **Per-line LaTeX layout is cached** (`CodeBlock::EnsureCache`), rebuilt only when
  that line's text or the em size changes.
- **`CodeBlock::Measure` is memoised.** It is asked a dozen times a frame per box,
  and was half of all the app's CPU (1.0 ms of a 1.9 ms frame on twenty boxes).
  The answer is kept with a `Shape` saying what it answers; a pan only translates
  rows. **A signature is compared whole**, so nothing is forgotten by halves. Which
  algebra a box works in, and whether it is prose, are deliberately not in it:
  both are read off the lines, so the line cache moves when they do -- which also
  lets `EnsureCache` skip asking for the algebra on the common path. (The line
  cache does compare the *canvas's* algebra, since a box with no `Cl` line is
  built in it.)
- **Drawing is culled to the screen**: the grid iterates only dots in view, and
  windows off screen are skipped.
- **Compiles happen on the drawing thread** (it owns the GL context), so no gesture
  may cause one. A video's decoding is the one thing on a thread of its own.

**Measure before optimising.** The syntax highlighter was once suspected and costs
0.02 ms a frame; `tex::DrawLayout` never showed up. Where it stands on the
sketches in `C:\sketches`: 1.6 to 2.5 ms of CPU a frame, worst 4 to 7 ms, against
8.3 ms at 120 Hz. The one spike is a canvas *load* -- 100 to 200 ms, every shader
compiled at once.

---

## Deleting leaves nothing behind

- **A destructor cannot free what is on the GPU**: releasing needs the context, and
  destructors can run after the window has gone. Whoever destroys a box calls
  `CodeBlock::ReleaseGpu` first; `~CodeBlock` complains if they forgot. Loading a
  canvas was quietly leaking every shader on the old one until this was written
  down. The same holds for every panel (`ReleaseGpu`), `VizStore::ReleaseGpu`,
  and every `VizPane`.
- **Every pointer into the blocks stops pointing before the blocks stop
  existing.** The panels hold raw `CodeBlock*` (hence `Forget`), and so do
  `focus_`, `dragBlock_` and the selection drag. The keys that delete stand down
  while a drag is on, since Ctrl+X mid-carry would free the boxes being carried.
  `VizStore` holds them too (its canvas vizes and `Samples` boxes): it is
  `Forget`-ed in `RemoveBlock`, `Clear`-ed with the panels when a canvas is
  read, and `Sync` is the first thing `App::Update` does after the boxes may
  have changed -- before `FeedFunctions` and `ShareAcrossCanvas`, which read it.
  It used to come after them, and opening a canvas from one with a `Samples`
  box crashed in `SetSampleInputs`, copying the freed box's spread.
- **Anything that grows with use has a bound**: undo keeps 200 steps; the atlases
  are an LRU; a video decodes a handful of frames ahead and its thread blocks.
- **A child process stops when its window goes**: closing a video ends its
  `ffmpeg`. Check: open a canvas with a video, throw it away, and no `ffmpeg`
  runs.
- **The disk**: nothing a box does writes a file. The app writes the canvas, the
  recent list, `settings.txt`, and an untitled canvas's own file.

---

## Every edge is smooth

The window is 4x multisampled, so anything drawn as geometry is smooth for
nothing. Two ways of drawing do not get that:

- **Into a render target**: raylib's are single-sampled. The space window draws
  into a multisampled framebuffer resolved into its texture (`glext`'s
  `MakeMultisample` and `Resolve`; raylib can blit one but not make one).
- **In a fragment shader**: an edge a shader decides -- a band it discards outside,
  a ray that hits or misses -- is not geometry and stays a staircase. Such an edge
  is written as *coverage*: how much of the pixel is inside, from `fwidth` or by
  looking again, never yes or no.

Check a new window by magnifying a screenshot with no smoothing.

---

## raylib is not permanent

It is a convenience, not a foundation; keep it extractable.

**raylib-free**: `mathline.*`, `mathprogram.*`, `vizglsl.*`, `compiler.*`, `morph.*`,
`recording.*`, `edit.*`,
`process.*`, `selection.h`, `filedialog.*`, `video.*`, `recent.*`, `settings.*`,
and a type's own file (`types/RealFunction.*`, `types/Clifford.*`,
`types/Color.*`, `types/examples.h`). The Win32 files (`*_win32.cpp`, `glext`,
`busy`, `touch_win32`) *cannot* include it: `<windows.h>` and raylib both declare
`Rectangle`, `CloseWindow` and `ShowCursor`.

**Coupled**: rendering and input -- roughly a hundred raylib calls across
`blocks.cpp`, `app.cpp`, `ui.cpp`, `media.cpp`, the panels, `viz.cpp`,
`viewport.cpp`, `grid.cpp`, `text.cpp`, `tex/tex_layout.cpp` and `fontstore.cpp`,
plus `Vector2`, `Rectangle` and `Color` as vocabulary types in the render layer.
`fontstore.*` is the deepest hook (raylib's atlas packing, and its `fontSize`
being a stbtt pixel height rather than an em).

Rules:

- **New logic goes in a raylib-free file** if it is about mathematics, parsing, or
  talking to the outside world. Check by trying.
- **No raylib types in domain headers.**
- **Funnel drawing through the existing helpers** (`text::Draw`,
  `tex::DrawLayout`, `DrawCard`, `DrawRim`) so the surface to reimplement stays
  small and listed.

---

## Assembling a box into a shader

**A box builds one shader**, with `sbMode` choosing which end to use: 0 its
picture, 1 the report of its values, 2 the functions it draws, 3 the samples it
feeds, 5 a function viz's `grab`. It used to build three from the same lines;
folding them took `realfunction` from 43.8 ms to 4.5 and `glsl` from 20.4 to 8.7.

- **Every drawing of a function returns before the body**, so a field does not pay
  for the box. Before any of them, every variable is set to the value it was
  *given* where declared (the `seed`). That line used to sit below the picture,
  surface and volume branches, which then drew with every variable at nought and
  knobs that did nothing -- so it comes first.
- **The trace is written only when the box is being asked**, guarded, or every
  pixel of every frame would race to write it.
- **The vertex half is ours** (`kVertexShader`), not raylib's default, because
  reporting a value asks about one point rather than the point being drawn, and a
  varying cannot be shadowed by the local that chooses between them.
- **The app supplies the ends; the box is the middle**: the fragment interface,
  one uniform per literal, the box's variables as globals, then `void main() {`
  round the lines. **Line for line** with the box: a line the app handles itself
  (a sigil, a `Cl` line) leaves a blank behind, so a diagnostic lands on its row.
- **A box's variables are globals**, declared in the prologue before the
  functions, because GLSL has nowhere to put a nested function and a hoisted
  function cannot see a local. (`realfunction.sketch` failed silently with
  `undefined variable "a"` until this.) A variable *inside* a function stays a
  local of that function, traced in its traced copy (*Reading values back*). `vec2 q = vec2(0.5);` -- a line with no
  mathematical reading -- is passed through and stays a local.
- **A box's lines appear twice**: hoisted above `main` (functions, padded to one
  line per line) and again inside it. Mapping a driver's line back takes two
  starts (`compiler::ShaderLines`), plus a range for shared code (`sharedAt`); the
  body is tried first. Each start is the count of lines *before* the box, so its
  line n is `start + n` -- the range check was off by one, and only a fallback
  hid it. **A second error outside the box is dropped**: it is the app's own
  lines (end of `main`, the probe) choking on the first mistake, and once read
  as "line 7" of a two-line box.
- **Only Mesa gives a column.** NVIDIA's `0(149) : error C0000: ...` has none,
  so the parser keeps the token the message names (`at token ";"`, or else the
  first quoted thing, `undefined variable "qq"`) and the balloon's red caret
  goes under its first appearance on the line, or under the line's first
  character.
- **`mathprogram` knows nothing about GL.** It assembles and stops in
  `State::Shading`; the host compiles on the GL thread and calls
  `ShaderCompiled`. Driver logs come in two shapes, both parsed in
  `compiler::ParseGlslLog`.
- **A box with no variables and no functions never reaches the compiler.**
- **Closing is remembered per kind** (`CodeBlock::kPicture`, `kSurface`,
  `kVolume`, `kColour`), since a box can define a picture and a surface at once.

**Compile cost is generated algebra**: `pga` about 60 ms and `mum grids` 205 ms,
cold, since a Cl(3,0,1) or Cl(2,2) box is well over 100 KB of GLSL. The driver's
cache saves a recompile of exactly the same source, and of nothing else -- the
whole reason a changed number must never change the source. Measured, a 120 KB
box does not stutter at runtime (`pga` 1.0 ms mean, 2.8 ms worst). The lever, if
it is ever needed: emit only the products a box actually calls.

**`KHR_parallel_shader_compile` is not available here**: the driver advertises
neither the KHR nor the ARB extension in a 4.3 core context (checked against the
extension string, sanity-checked against `GL_ARB_compute_shader`). `glext.*`
detects it and will use it wherever one turns up.

**One language.** The C++ toolchain is gone; nothing launches a compiler.
`process.*` stays for `ffprobe` (`Capture`).

---

## Reading values back

The shader writes **every real's value after every line** into one shader storage
buffer (`traceBuffer_`), in the single invocation that runs the box, and the
*when* is chosen afterwards by reading a different row -- so moving the caret is
free. A multivector or colour is one slot per component. That needs GL 4.3, which
is why the context is 4.3. A slot for a variable **not yet in scope is NaN**, not
zero, since zero is a value. A read is a stall, so it only happens when something
it depends on (a knob, a clock) has moved (`ProbeIfNeeded`).

- **A capture goes only where a statement is finished** (`SpotsIn`): after `;`,
  `{` or `}`, never before an `else`, and **before a `//` comment** on the line
  (`CommentAt`) -- appended after one, it was commented out, and a line like
  `float t = ...; // note` was never traced. After `if (c)` a capture would
  become the body. A line with no capture is read from the last one before it
  (`mainRow_`, `functionRow_`).
- **Inside a function**, each function of one argument with a body runs once at
  its example input, after the body, in pixel 0 of the probe. It runs as **a
  traced copy**, `sbTraced_f`, emitted after the box's functions: the original
  draws the picture at every pixel and is left exactly as written (guarding the
  captures in the original put a branch on every line of every pass of every
  pixel). Its captures are scoped by brace depth (`ScopeEnd`), so a local of a
  loop body is not captured after the loop's `}`. A `return` captures before
  itself, and with no caret a function is read at its last capture
  (`functionEnd_`). The argument is a knob: a uniform passed by that call; a
  `vec2` one is `Kind::Point`, two numbers behind a `vec2`. Other boxes are
  shared the function without it. **A local is named for its function**:
  after the build's main loop a local's `name` becomes `rotate45:s` (the
  second `s` declared in it, `rotate45:s#2`) and its `spelled` is `s`, meant
  from its declaration to the end of its block (`SpelledOn`; an argument, all
  of its function). `localName` works the name out before it exists, for
  finding what a knob was set to. Everything
  that holds a variable -- windows, `val`, `hide`, highlights, the tools -- holds
  `name`; whatever reads the text asks `CodeBlock::SpelledAt` (what `s` on this
  line is) or `WrittenOn` (how this one is written on this line). The trace's
  slots keep the spelling, since they are GLSL. A name under the pointer (`MentionAt`, its
  row's line) is handed to its box before polling (`SetPeek`), and `ApplyTrace`
  reads that one variable at that line -- from the trace already read back, so
  nothing is drawn again.
- **Every pass of a loop** (`LoopLines`, `StatementEnd`): a line run once per
  pass gets a counter, `sbPassN`, and writes each in-scope value's numbers (a
  multivector's or colour's every component), and the counter, into the place
  `sbPassAt` gives it: reservoir sampling, the first
  `sbPassCap` passes in order and after that pass c replacing place j if a hash
  of c, mod c + 1, is j < `sbPassCap`. Hashed so the same passes are kept every
  run; lines of one loop that run equally often keep the same passes. Read back,
  they are sorted by the counter. The places are laid one after another, so
  reading n of them is reading a prefix (`TraceFloats(n)`): the buffer is made
  for 256, and only what the Escape menu's count shows is read back. The counts
  are set to nought before each
  run, so a loop that ran no passes this time shows none. A loop's last line is
  not a pass line: what follows its closing brace, or its one statement, runs
  after it.
- **A value given once is kept once** (`slotOnce_`): a variable written nowhere
  after its declaration (`Writes`) is stored only on its first capture, and a
  later row reads it from there. Each row has two more floats, set when the top
  and when a function ran it (the two write the same rows in different slots),
  since a row's slots no longer say whether it ran. Its passes come from that
  line too, so a value set before a loop has none. **In a loop** (`readFrom_`)
  the once row runs every pass, and a later row might not run with it: so the
  first row of a block opened after it (where its capture runs at another brace
  depth), and the first after a `break`, `continue`, `return` or `discard`
  (`Jumps`), keep it too, and the rows that run whenever that one does read
  from it -- otherwise a row inside an `if` read `t` from the last pass and
  everything else from the last pass that went through the `if`. With an `out` or `inout`
  parameter anywhere, every value is kept on every row. **Lesson**: keeping
  every value on every line made a 60-line function with a loop 2149 writes,
  and a cold compile of mum grids' main box went from about 200 ms to 1.1 s; it
  is now about 300 ms, most of the rest being the traced copy itself. NVIDIA
  caches compiled shaders on disk, so measure with a source it has not seen.
  **Lesson**: a pass's numbers go where `sbPassAt` says, an index worked out at
  run time, and those writes cost the compiler several times what a fixed-index
  write does: a multivector's passes (and the `if` rows above) took mom grids
  dS's main box from about 250 ms to about 305 ms, for 16 + 39 writes. So a
  multivector's or colour's passes are kept only if `Canvas::drawnTypes` (the
  app's `VizStore::DrawnTypes`, every type with a viz in any window) has its
  type; `DrawnKey` puts the answer for each of the box's types in its import
  key, so a viz for a new type rebuilds the boxes that use it.
- **Lesson**: the hoisted half must have a line for every line of the box. A
  free `float k;` at the top added a line to `main` and none to the functions,
  so every function below landed a line early -- diagnostics in them were off by
  one, and the traced copies came out of the wrong lines.

**`rand`**: GLSL has no state between calls but a global, so `rand()` keeps a hash
state moved on by each call, seeded by the pixel; `randChanging()` has a second
state with the frame mixed in, so asking for one never moves the other. When
reporting, every pixel runs the body for a different variable, so all are seeded
alike.

---

## The LaTeX reading

- **A line read in the light of the lines around it**: `mathline::Parse` takes an
  `Inside` saying which function encloses the line, from spans worked out once by
  `mathline::FindFunctions` -- the same spans the hoisting uses, so "where does this
  function end" is one answer. `Inside::closes` is what tells a function's closing
  brace from a loop's.
- **Finding a mention in LaTeX**: `mathline` wraps every identifier in
  `\sbref{k}{…}`, which typesets as its argument; the tag rides through parsing
  and layout onto every item, so the renderer can ask where identifier k landed.
- **The wiring diagram** is drawn from `mathline::Wiring`, a small graph of leaves
  and operator nodes made for it -- not the parser's tree -- so nothing outside the
  parser needs to know about precedence or calls.
- **The precedence lives in both halves**: `glslops` (the shader) and `mathline`
  (the LaTeX). `mathline` was once left on C's precedence, so `a + b | c` ran one
  way and read the other. A new operator goes in both.
- **Choices and conditions** (`NodeKind::Conditional`, `Relational`, `Equality`,
  `And`, `Or`, `Not`): `glslops` never rewrites a comparison, `&&`, `||`, `!`,
  `?` or `:` -- they separate the runs it rewrites -- so in `mathline` they sit
  below `+` with negative precedences, in GLSL's order, and `!` takes a whole
  sum (`!a | b` is ¬(a·b), as the shader has it). A parent precedence of 0 is
  "standing alone" and brackets nothing. A choice emits `egin{cases}`, and in
  the wiring it is one step fed by its two values.
- **The long tilde** (`~(a + b)`): the fonts draw a tilde at several widths (text,
  Size1..Size4, AMS -- half an em to two and a third). The nearest is chosen, and
  its *stroke* is read off the outline (its middle and thickness at a hundred
  points) and redrawn at exactly the wanted width (`FontStore::Stroke`,
  `WideStroke` in `tex_layout.cpp`), rather than stretched -- stretching thins the
  slopes and blunts the ends. Past the widest it also grows taller, as the 0.35
  power of the extra length, up to 1.8x. It is a filled shape, so multisampling
  smooths it. `\widehat` could take the same path in one word, but nothing writes
  one yet.

### The TeX engine (`src/tex/`)

A real implementation of TeX's box-and-glue model for maths mode, not string
substitution:

- Atoms are classified Ord/Op/Bin/Rel/Open/Close/Punct/Inner, with inter-atom
  spacing from TeX's table (TeXbook ch. 18). A binary operator that cannot be
  binary -- a leading minus, one after another -- is reclassified, which is why
  `-x` is tighter than `a - x`.
- Fractions, radicals, scripts and limits use the Computer Modern σ/ξ parameters
  (`texparams` in `fontstore.h`). `\left(`…`\right)` grows a delimiter by choosing
  among Size1..Size4, centred on the maths axis.
- Supported: the symbols in `tex_symbols.cpp`, scripts with limits on big
  operators, `\frac` `\dfrac` `\tfrac` `\binom`, `\sqrt[n]`, `\left`/`\right`,
  `\big`..`\Bigg`, accents, `\overline`, `\underline`, `\text`, `\operatorname`,
  `\math*` alphabets, spacing, style switches, and the matrix and `cases`
  environments.
- Every codepoint/face pairing was checked against the bundled fonts' cmaps.
  `\neq` and `\notin` have no glyph anywhere and are built as `\not` on `=` and
  `\in`, as KaTeX does.
- Parsing is forgiving: an unknown command is drawn as literal text and reported
  through `Layout::error`.
- Known gaps: no blackboard-bold face (`\mathbb` falls back to bold); no italic
  correction before a superscript; the KaTeX Computer Modern has no bold-italic,
  so asking for both gives bold.

### Fonts at any zoom

Nothing is drawn through `BeginMode2D`: the canvas transform is applied on the CPU
(`Viewport::ToScreen`) and the zoom is folded into the *font size*. `FontStore`
keeps atlases on a size ladder (16/24/32/48/64/96/128 px em) and uses the rung
nearest the size being drawn. raylib's `fontSize` is a stbtt pixel *height*
(ascent to descent), not an em, and faces disagree on the ratio, so the store reads
`head`/`hhea` from each TTF and converts the em it wants into the per-face size.

**A layout at a zoom is not in proportion to the zoom**: rules are held to a
pixel, delimiters grow in steps, and a glyph without an outline is measured off
its bitmap. A row is a whole number of dots tall, so a fraction's row sized from
the layout of the moment jumped a dot as the zoom passed, and every row under it
flickered. So a code box's rows and width come from a layout made once per line
at a fixed 64 px em (`LineCache::extentPerEm`, `widthPerEm`), scaled by the zoom.
The layout at the zoom is only drawn.

---

## Text transitions (`morph.*`, `transition.*`)

- **Outlines, not atlases.** An atlas is bitmaps; a morph needs the curves.
  `FontStore::GlyphContours` reads them from the `glyf` table -- the reader
  `Stroke` already had, now also taking composite glyphs (parts moved and
  scaled into place) -- with the quadratics flattened. `tex::ItemContours` gives
  every layout item's outline: glyphs, a rule's rectangle, a line's quad, a wide
  accent's band.
- **Pieces and keys** (`transition.cpp`): code makes one piece per identifier
  (`id:name`) and per other character (`g:<codepoint>`, with `*` as `⋅`, `-` as
  `−`, `/` as `rule`); a layout makes one per `\sbref` mark (keyed by the name
  `mathline` gave it), per run of upright letters (`\sin` is `id:sin`), per
  unmarked italic letter (`id:a`, so LaTeX written as it stands still matches;
  `ab` is two variables), and per other glyph or rule. The k-th of a key
  matches the k-th; everything else fades.
- **Contours pair up inside a piece** (`morph.cpp`): outline with outline, hole
  with hole (holes are what is inside an odd number of others, and are turned to
  run backwards), cheapest first by centroid within the piece's box plus area.
  One left over shrinks to, or grows from, a point where its counterpart would be.
- **A pair is made point-for-point alike** by giving each every corner of both, at
  the same fraction of the way round, so each side is exactly itself at its end
  and nothing slides along an edge in between. Where round they start is chosen
  first: the turn of one against the other, of 64 tried, that puts the shapes
  nearest.
- **Filling** (`OutlineFill`): a shape's points go into a row of an RGBA32F
  texture (x, y, and the index its contour starts at, which is where the last
  point joins back to). A fragment shader over the shape's box counts the
  winding (non-zero) and the distance to the nearest edge, which is the coverage.
  Each shape is its own batch: `row` and `count` are uniforms, and a raylib
  uniform applies to whatever is in the batch when it goes. The cost is pixels of
  the box times edges, and only while a transition runs.
- **The window** (`transition::Run`): code is set at 0.8 of the maths em, sized so
  the wider side fills most of the window. The card's paper turns over the middle
  of the move and the ink is whichever reads on it, because light-on-dark code
  and dark-on-light LaTeX faded together pass through the same grey.

---

## Recording and the editor (`recording.*`, `editor.*`)

- **Recording** is `App::StartRecording`/`StopRecording`, from the menu's Record
  button (and `record` in `--dev-keys`). The recorder is the app's, and keeps a
  frame at the end of `Update`. Start makes the folder and starts the capture,
  and *arms*; `TrackArming` begins the session (`BeginSession`) once the
  capture's log has its input's `start:` -- the devices delivering -- or the
  capture has died, or ten seconds have gone. On this machine the camera took
  2.3 s to open, which a session begun at once spent without a face or sound.
  Stopped while armed, the folder goes. Its folder is `Videos\sketchbook\<canvas> <time>`.
- **Which camera and microphone**: the `camera`/`microphone` settings (`none`
  for none), else the first DirectShow lists. The menu's rows show and step
  through them from `capture::Listed`, which `capture::Relist` fills on a
  background thread whenever the menu opens -- ffmpeg takes 0.6 s to list them
  here, too long to wait for on Escape. On this laptop the first camera is
  `Surface Camera Front` and the first microphone Virtual Desktop's.
- **A recording is a folder** with `session.txt`: a header, the canvas it began
  from (`App::RecordedCanvas`, an undo step's snapshot, each line after `| `),
  then per frame that changed anything an `f` record -- time, camera, window
  size, pointer (world), flags (1: a gesture held, 2: the focused box typed in
  since its build, 4: the mouse button down), the focused box and its
  carets (`CodeBlock::CaretState`) -- with `b` (boxes built that frame) and `d`
  (the lines that changed: everything between the common start and the common
  end of the old and new canvas) after it, and `end <seconds>` last. Flushed
  every 30 frames. Keeping a small canvas costs about 0.06 ms a frame.
- **Builds are recorded, not redone.** `CodeBlock::Builds` counts
  `RequestCompile`s; the frames on which one goes up are the `b` records. Playing,
  `ReadCanvas` builds nothing (`deferBuilds_`), and a box builds when its `b`
  comes round -- otherwise a box being typed from nothing was built at every
  letter, and showed balloons its typist never saw. A jump (scrubbing, a seek)
  builds every box but the one being typed in.
- **Playing a frame** (`App::ShowRecorded`): if only the focused box's text
  differs, it is put back as typing leaves it (`SetTypedLines`: changed, not
  built); otherwise the canvas is read as an undo step reads it, which keeps every
  box whose text is the same. Then the focus, the carets, and the camera, scaled
  by the window's height against the recorded one, so the same stretch of world
  is seen. Hover reads the recorded pointer (`hover::SetReplayed`), and a held
  gesture holds hover off as it did.
- **Passive** (`App::SetPassive`): Update skips the shortcuts, the menu, every
  pointer and key path (`canvasActive` is false), undo and auto-save. Building,
  sharing and the panels' syncing run as ever. `BeginPlayback` also points the
  canvas path at the recorded one, for pictures, without opening or saving it.
- **The editor** keeps the canvas of the frame it last showed and carries it
  forward a few frames at a time while playing; further is a jump, from a
  keyframe of the canvas held every 600 frames.
- **An edit** (`edit.*`, raylib-free) is a list of pieces, each a stretch of the
  recording in source seconds, played end to end; output time maps to source
  time through them (`SourceAt`). Saved whole after every change to `edit.txt`
  (`sbedit 1`, then `piece <from> <to>` lines), written beside and moved over.
  Undo keeps whole piece lists, as canvas undo keeps whole canvases. Crossing a
  join is a jump like any other.
- **The box being typed in, across a jump.** Two more facts are recorded for it:
  whether it has been typed in since it was built (the 2 bit of the `f`
  record's flags), since sharing leaves such a box alone and a playback must
  too; and, found from the `b` records (`Recording::LastBuilt`), what it was last
  built from -- which it is built from again, with the typing since put back over
  it, so it shows the balloon it showed then.
- **Transitions** (`edit::Edit::Transition`, `app_cut.cpp`). A piece's `in` is the
  length of the transition into it, used only where the recording jumps (the
  pieces' ends differ); it is output time of its own, inserted, so `At` answers
  either a source time or "crossing into piece k, this far". Crossing, the editor
  hands the app both ends (`App::CutEnd`: canvas and view, cached per join) and
  the fraction. `ShowCut` measures both ends once per key: each is loaded
  (`LoadPlayed`, no builds), the camera put where it was, and every box's
  position and text as pieces (`CodeBlock::TextPieces`, the rows as `Draw` sets
  them, turned into box-local world units) read off, and every loose window's
  place (`Resizable::WindowWorldPos`), and the pictures' and videos'. The before canvas is also drawn once into
  a picture (`DrawCanvas` into a render target, `OuterTarget` set so the space
  window's own target comes back to it), with each box's footprint on it. Boxes are paired
  by identical text, then by nearest within 800 world units. The after canvas is
  then built and shown; each frame the paired boxes are put part of the way
  (`SetWorldPosition`, which their docked windows follow), their changed knobs
  set part of the way as uniforms, and the camera eased (zoom geometrically). A
  box whose text changed has its text hidden and the morph drawn over it by
  `OutlineFill`; its overlay (balloon, lines) is hidden too. A box that came is
  under a canvas-coloured cover over its footprint, thinning over the second
  half; one that went is its footprint's part of the picture -- box and windows
  as they were -- fading over the first. A loose window glides from its place to
  its place, the k-th loose one of each kind before being the k-th after (when
  the counts differ, they jump). `EndCut` (called by `ShowRecorded`) puts
  everything where the after canvas has it. A transition's length is dragged
  by its right edge (0.1 to 5 seconds).
- **Rendering** (`Editor::StartRender`, `RenderFrame`). Each output frame is a
  step of 1/60 s: the editor shows that moment, the app updates, and the app is
  drawn into a 1920x1080 4x multisampled target (`glext::MakeMultisample`),
  resolved, read back, and written to ffmpeg's stdin (`proc::Feed`; its stderr
  goes to `render.log`), which encodes H.264 into `video.part.mp4`, renamed to
  `video.mp4` when ffmpeg exits cleanly. The window shows each frame as it goes.
  The screen's refresh is not waited for while rendering (vsync off, no frame
  cap), which makes it about 85 frames a second here -- 1.4 times real time --
  of which 2 ms drawing, 4 reading back, 3 handing to ffmpeg; the end of a render
  logs that breakdown. libx264 `medium` keeps up (about 110 a second at 1080p),
  so the hardware encoders were not needed.
- **The frame is not the window.** While rendering, `SetScreenOverride` makes
  `ScreenWidth`/`ScreenHeight` (`screen.h`) the video's size, and **everything
  that lays out or draws the canvas asks those, never raylib's
  `GetScreenWidth`/`GetRenderWidth`** -- two windows that put the GL viewport back
  to the window's size afterwards once squeezed everything drawn after them into
  a corner of the frame. And **a render target begun mid-frame ends with
  `EndInnerTexture`** (or `ResumeOuterTarget` after a resolve, which binds the
  window), since raylib's `EndTextureMode` goes back to the window, not to the
  frame being rendered.
- **The camera and the microphone** (`capture.*`). Recording starts a second
  ffmpeg (`proc::Feed`) reading DirectShow into `camera.mkv` (H.264 ultrafast,
  AAC), its log in `camera.log`; stopping writes `q` to it, which is ffmpeg's own
  "finish the file". Devices are the first `-list_devices` names of each kind,
  or `settings::Value("camera"/"microphone")`.
- **The sound is asked for in 50 ms pieces** (`-audio_buffer_size 50`). By
  default a DirectShow microphone delivers half a second at a time, and each
  piece is stamped as it arrives, so the sound was put up to half a second late:
  measured with two controllers knocked together, the picture agreed with the
  session's hands to a frame and the knock's sound came 0.6 s after (Virtual
  Desktop's microphone, the headset's, over Wi-Fi). With 50 ms pieces, three
  knocks on the laptop's own microphone came 74, 89 and 84 ms after the hands
  met -- under the eighth of a second a late sound starts to show -- so nothing
  is taken off.
- **Keeping the two in time.** The session's header has `wallclock` (seconds
  since 1970 at its start); the capture stamps packets with the wall clock
  (`-use_wallclock_as_timestamps`), so its log's input `start:` is the wall-clock
  time of the file's first moment. Session time `s` is camera time
  `s + (session wall clock - camera start)` (`Editor::cameraOffset_`). Before
  trimming, the sound is held to its stamps (`aresample=async=1000:first_pts=0`):
  over an hour a microphone's clock and the wall's drift apart, and the wall's is
  the one the session keeps.
- **The sound when editing**: `preview.mp3` (mono, 96k) made from the camera's
  file on a thread the first time, then streamed (`Music`), sought to where the
  playhead is when it starts and whenever it is a quarter of a second out (a cut
  is that), and paused through a transition. **When rendering**: an ffmpeg graph
  (`Editor::SoundGraph`, written to `render.filter` and passed as
  `-/filter_complex`, since a long edit's would not fit on a command line) trims
  the camera's sound to each piece, with silence for each transition and for
  any piece before the camera began, and joins them.
- **A child inherits only its own handles** (`proc::Launch`, with
  `PROC_THREAD_ATTRIBUTE_HANDLE_LIST`). Before, every child inherited every
  inheritable handle there was at that moment -- including the write end of
  another child's pipe being set up on another thread. A face decoder started
  while a sound was being read then held that pipe open, and reading it waited
  for ever.
- **Moving a file over another** (`edit::MoveOver`, for `edit.txt`, `video.mp4`,
  `preview.mp3`) tries again and at worst copies: a file just written is
  sometimes held by whatever scans new files, and the move fails. It once left an
  edit unsaved, silently.
- **Testing without anyone's camera**: `SKETCHBOOK_TEST_CAPTURE=1` records
  ffmpeg's test picture and a tone instead, and mutes the editor; `=fail` asks for
  a source that is not there, which is what the "no camera or sound" beside the
  red light (`Capture::Alive`) is for. Only the picture
  is stamped by the wall clock: `-re` paces an input by its stamps, so a tone
  stamped "now" was made half as fast again as it plays.
- **The monitor** (`editor_frame.cpp`): every frame the canvas is drawn into a
  16:9 multisampled target the size of the monitor's rectangle, with the screen
  override set to it before anything measures -- the monitor's gestures too --
  and the face drawn over it; the window shows the target. A render draws the
  same `Compose` into a 1920x1080 target. So the monitor is the render, smaller.
- **The face** is `camera.mkv`'s picture (`video::Stream`, 640 wide) in a rounded
  rectangle whose edge is coverage (a small SDF shader), over a faint shadow. The
  stream is sought on a jump back or of more than 1.5 s, and otherwise carried
  on; a render waits (up to 3 s) for the very frame. Across a transition its
  place blends from one end's to the other's and its picture holds the near end's
  frame.
- **Keys** (`edit::Track`, `edit::Evaluate`): one track per thing -- `camera`
  (centre, and the world's height the frame holds, which means the same at any
  size; eased in proportion), `face` (centre and height, in heights of the
  frame), `box:<id>` (offset in world units, and a scale of its type) -- with keys
  at source times, saved as `key <target> <at> <value...>` or `... free`. A value
  is arrived at over the half second before its key (or the whole gap, if
  shorter) and held after; a `free` key eases back to the recording's over the
  half second after. Undo keeps whole edits.
- **Boxes have saved ids** (`CodeBlock::SavedId`, the last field of a `block`
  record), given the first time a box is written and kept by undo, recording and
  load; distinct from `Id`, which is Claude's name for a box this session. An
  edit's moves of boxes are `App::ShiftBoxes` after each frame shown -- each box
  put where the canvas has it plus its move, its em scaled -- and in a
  transition, the moves at either end are where it glides from and to.
- **Switches** (`edit::Switch`, `kSwitchKinds`): ticked in the editor's
  Settings, saved as `switch <name> on|off`, with blocks as `block <name> <from>
  <to>` in source seconds. A block is drawn from `OutputNear` its ends (an end
  in a piece taken out goes to the nearest piece), and a drag on the timeline is
  turned back into source time with `SourceNear` (in a transition, its nearer
  end). `Edit::On` is whether a switch is ticked and in a block. The pointer is
  the recording's `View` pointer (world), drawn in `Compose` as an arrow filled
  by `OutlineFill` with a dark edge, blended between the ends across a
  transition.
- **Laid sounds** (`edit::Sound`): in output seconds, not source -- they are laid
  against the finished video. Added sounds are copied into `sounds/` as mp3
  (which raylib streams and ffmpeg reads), saved as `sound <at> <from> <to>
  <gain> <file>`. Each plays through a `Music` of its own, kept in step with the
  list. In a render each is an ffmpeg input, trimmed, scaled (`volume`), put in
  place (`adelay`) and `amix`ed over the voice -- the microphone's cut, or
  silence -- for as long as the voice lasts.
- **Dev**: `--edit-keys` drives the timeline (`Editor::DevKeys`), and `--play`,
  `--playhead` start it somewhere; `render` renders; `campan:`, `camzoom:`, `camfree`,
`face:`, `facetoggle`, `box:` make keys; `settings`, `tick:`, `block:` work the
switches; `addsound:`, `sound:`, `gain:` the sounds. `--dev-keys` has `newbox:a|b` (`_` for a
  space), `drop` (the dev box removed; nothing after it runs), `pan:dx,dy` and `zoom:factor,seconds`, to
  make recordings with those in them.
- **Smoothing** (`smooth.*`, raylib-free; `Editor::HandleSmoothing`,
  `SmoothingAt`): `Smoother::Build` walks the recording once when it opens --
  the canvas's lines as its changes make them, and the view written as four
  lines of its own (`ViewLines`: the camera with the zoom's logarithm, the
  pointer, each hand's reach, numbers as `%e` so all count) -- and finds every
  *run*: a line changing in nothing but its numbers (`#` in place of each, the
  same shape), from the frame before it moved to its last change, ending after
  0.4 s still or when lines come or go. A number is smoothed only if one of its
  values had a point or an exponent. Shown, each run a frame is in has its
  numbers put back as a Gaussian of `sigma` seconds over the run (each value
  weighted by how long it lasted, at most 0.1 s), less what that moved the
  first and last values by, shared out linearly -- so a run starts and ends
  where it did. Written with the most decimals the run had. `sigma` is
  `edit::Level` of the `smooth` key track (straight between keys, held beyond,
  0 to `kMostSmoothing`, 1 s), drawn and edited in its own lane under the keys.
  The editor's own canvas is never changed: `Show` hands the app a smoothed
  copy, and smooths the view (and mixed reality's body, and both ends of a
  cut) the same way. A volume's turn is normalised when read, a smoothed one
  being a little short. Checked once by running it over a recording of a
  jittery pan outside the app.
- **Not yet recorded**: conversations (an undo step holds them by reference),
  what a video was showing, and anything drawn from the real pointer rather than
  `hover`.

---

## Windows that come back (`remembered.h`)

A window's ref is kept while its variable is there **and still the kind the window
shows**: a number line's points are reals and its fields functions, a plot's
curves functions. Found by name alone, a `float a` retyped as `bool a` stayed on
its line.

Each panel's `Sync` takes away the windows whose box has nothing for them -- a
failed build is the common case -- and used to make fresh ones when the box had
something again. Now what it takes away goes into a `Remembered<>` of its own
(sixteen at most), and a window wanted again for the same box -- and, for number
lines, plots and space windows, the same name -- is taken back out whole. Lines,
plots and space windows are kept with the refs they held *before* the refs were
dropped (the drop is what empties them). `Forget` drops whatever names the box
going, and `Clear` everything, so nothing kept points at a box that is gone. A
space window comes back with `id` 0, to be given a new one: what the old one had
on the GPU went with it.

## A bool's checkbox

`BoolDeclaration` (mathprogram.cpp) recognises `bool b;` and `bool b = true|false;`
(a trailing comment allowed) -- by hand, since `mathline` does not read `bool`, so
the line stays code. Top-level and inside a function, it becomes a `Kind::Bool`
variable with one literal behind a float uniform, and the line becomes
`b = (U != 0.0);`. The value is 0 or 1; unwritten ones are chosen by the name's
seed, kept across builds and saved as `val`. `CodeBlock::Tickboxes` puts each
outside the card, left of it, level with its row -- drawn for the canvas, white
with a dark edge -- and a press on one
(asked in `App::Update` before the caret or a carry could take it) is `Flip`,
which is `SetVariableValue` -- whose `WriteLiteral` writes a word back where the
line had a word.

---

## Operators

GLSL has no operator overloading, but it has function overloading, so **the
rewrite needs no types** (`glslops.*`):

    a * b -> gp(a, b)     a ^ b -> op(a, b)     ~a -> rev(a)
    a | b -> ip(a, b)     a & b -> rp(a, b)     a >> b -> sw(a, b)
    a + b -> add(a, b)    a - b -> sub(a, b)    -a -> neg(a)
    a / b -> div(a, b)    x += y -> x = add(x, y), and so on

A compound assignment repeats only **the expression just before it** -- where the
last whole expression began is noted as it is emitted. It once repeated everything
since the statement began, so `if (c) s += 1;` became `s = add(if(c)s, 1)`.

The same names exist for GLSL's own types -- `float gp(float, float)`,
`vec3 add(vec3, float)`, including mixed int/float pairs so nothing is ambiguous --
so a blanket rewrite is safe on ordinary code (`glslops::BuiltinOverloads`).

- **Line breaks survive the rewrite**, so diagnostics land on the written line.
- **`return` is a keyword, not a name**: `return (a) * b;` looked like a call of
  `return`, so it is lifted out before the climb and the operator wraps only what
  is returned.
- `dual` stays a function, since the regressive product is defined through it.

---

## Clifford algebras (`types/Clifford.*`)

- **Generated on demand** by a `Generator` that wants each type a box mentions and
  closes over **products only** (geometric, inner, outer), plus each type's dual
  and single grades. Closing over addition too would want the union of every
  pair -- the whole lattice, 30 types and 3.5 MB of code. A sum of two unlike
  things is written when it is wanted, and widens to the nearest existing type
  otherwise. The default types every ordinary box gets are `Una`, `Bi` and `Even`
  (`DefaultTypes`); a viz window goes without them.
- **What GLSL lacks forces three things**: no default member initialisers, so
  every function fills every component; no forward declaration of a struct, so
  types are emitted in dependency order; no constructor overloading, so a value is
  made by listing every component (which is what an example value is), and
  widening is a function per type (`toEven`, `toBi`) that the declaration calls --
  at the top of a box, inside functions of any shape (a viz's `vert` too), in
  assignments, and on every `return` of a function returning a multivector
  (every `return` on a line). `WidensTo` reads a line's first statement to see
  what it declares, and `Widened` wraps only up to that statement's `;`, so
  `Even q = a * b; q.e += 1.;` widens the first and leaves the second alone.
- **`GlslStructs`** emits only the structs and basis of exactly the named types --
  what a lean viz build uses.
- **The sandwich is checked against the blade algebra**: a quarter turn takes e1
  to e2, and twenty random `Even >> Bi` pairs agree component for component with
  the triple product from `BladeProduct`.
- **A free multivector's knob**: `Tri p;` gets `uniform float p_3_7[4];` and the
  line `p = Tri(p_3_7[0], …)`. Example values are `ExampleComponents`, deterministic
  in the name.

---

## Sharing between boxes (`App::ShareAcrossCanvas`)

- Every box's build works out what it **offers**: its functions as the GLSL it
  compiles them to (with the uniforms inside them), its free values as the uniform
  behind the number given at the declaration, its definitions as their
  expression (below), and every name it defines.
- **A definition** is a derived declaration at brace depth 0 (`derivedInit`, the
  right-hand side the box itself computes, widened to its type) never assigned
  again (`reassigned`), each of whose identifiers that is one of the box's own
  names is a shared free value not assigned again, a shared function, or a
  definition above it. Names from other boxes are not looked at there, so what a
  box offers depends on its text alone and nothing oscillates between boxes.
  Its `SharedValue::init` is that right-hand side, rewritten
  (`glslops::Rewrite`); `Take` follows the names in it. It changes only with its
  text, so a knob still compiles nothing.
- **`Gather` decides which definitions stand**: a fixpoint over `canvas.values`
  in which one stands once every shared value its init mentions does, and falls
  if it mentions an unshared name. What falls joins `unshared`; what is left
  undecided waits on itself and also goes in `circular`, which picks the error a
  reading box shows (`circularElsewhere_`) and is part of its `importKey`.
- **Seeding**: `WriteImports` sets the imported values and the box's own
  definitions together at the top of every `main`, in an order where each comes
  after what it mentions, and after the box's own knobs -- an imported definition
  can read this box's knob or definition. Own ones are only set, not declared.
  An own definition leaning on another box's computation is not seeded, so its
  error lands on its own line rather than the top.
- Once a frame the app lists which version of each box's offer it has
  (`sharedVersion`); when that changes -- or the function vizes do -- it gathers
  them into one `mathprogram::Canvas` (`Gather`), and each box asks whether what
  it *took* changed (`ImportsStale`, comparing an `importKey`). Only those are
  rebuilt, and only a different shader is compiled.
- A box **takes** what it mentions and does not define, and whatever that mentions
  (`Take`) -- every function of a name, since one can be overloaded. A function
  of any shape is offered: one the reader cannot read as an arrow is declared by
  its head up to the bracket that closes it (a head over several lines stays
  home). Values arrive as a uniform and a global set where drawing starts;
  functions arrive as declarations first, then text, so functions in different
  boxes can call each other in any order.
- Knob values are copied across each frame (`PullImports`).
- A box being written in (focused and dirty) is skipped until the caret leaves.
- A mistake inside imported code is worded "in something shared from another
  box"; an undeclared name that is a value another box derives from something
  that can change gets a message saying so (`DerivedElsewhere`).
- The colour order is canvas-wide (`Canvas::colourOrder`, `VariableColor`).
- `C:\sketches\sharing.sketch` shows it.

---

## Vizes

### A viz window (`vizglsl.*`)

`Viz(Type, "Dw");` then GLSL functions with standard names; anything else is a
helper visible to that window's own functions.

| | |
| --- | --- |
| `void shape()` | lays geometry down with `emit(p, n, uv)` (or `emit(p, n)`), three to a triangle |
| `void vert(T v, inout vec3 p, inout vec3 n)` | where a vertex goes, in the dw's space -- left out, the shape stays as it was laid down (the vertex stage simply does not call one). Optionally `int copy` second (`vertCopy`) and `vec2 uv` last (`vertUv`), read off the head's parameters |
| `const int copies = 50;` | each value draws the piece that many times (`copies2`... for the others; `Sources::copies`, read off the line): the draw is instanced `values × copies`, and the vertex stage splits `gl_InstanceID` into the value (`sbWhich`) and the copy (`sbCopy`), which `vert` is handed. One shape, laid down once, however many are drawn |
| `vec4 frag(T v, vec3 p, vec3 n, vec2 uv)` | optional; default is phong in a 3D dw, `sbTint` in a flat one |
| `vec3 position(T v)` | where wires attach; left out, the origin |
| `float grab(T v)` | pixels from the pointer |
| `T drag(T v)` | the value the pointer asks for |
| `T example()` | a new value; `rand()` seeded by the variable's name, the walls in `sbLimitsMin`/`Max` |

**A model piece**: a `shapeN` whose whole body is `model("file.obj");`
(`vizglsl::Assemble` finds it by regex) names `Sources::model[k]`; its lines are
blanked before the operator rewrite, which cannot read a string, and the compute
program never calls it. `VizGpu::Build` reads the file (`obj::Load`,
`objfile.*`, raylib-free: faces fanned, smooth normals where there are none,
centred and scaled to the unit sphere) into a buffer the size of the model, in the
layout `shape` writes, so a model is not held to `kMeshCap`. The file is looked for
in the vizes folder, then the canvas's (`SetCanvasFolder`, set with the canvas
path).

Pieces: `shape2`/`vert2`/`frag2`/`position2` … up to 4; a fifth is an error on its
line. `grab` and `drag` are one per viz.

Handed to every stage: `sbPointer` (pixels from the window's corner),
`sbScreen(p)`, `sbRayOrigin`/`sbRayDir` (the pointer as a ray in dw space),
`sbEye`, `sbSize`, `sbViewProj`, `sbAcross()`/`sbUpward()` (screen directions in
dw space), `sbPixel` (a chrome pixel in dw units, in a flat dw), `sbTint` (the
fragment stage), and `sbUncut`, which `vert` sets for something not in the space
the walls cut.

**A viz box is built as a box** (`Program::Rebuild`): the whole ordinary build
runs on it -- knobs, globals, the trace, fed functions -- and then `assembleViz`
makes its three programs from the *same* lines as that build left them:
`shaderFunctions` (every function hoisted, knobs already behind their uniforms,
model lines put back) as the viz's lines, and each non-blank line of
`shaderBody` (what runs at the top, rewritten) seeded into every `main`, with
the box's uniforms and globals declared beside what it takes. So a knob is one
uniform in both, and `VizGpu` sets the box's own literals as it sets imported
ones (`EachKnob`). In every box's own shader, viz box or not, what a viz has
stands in as `vizglsl::Stubs()` (`emit` does nothing, the pointer is zero), so
an ordinary box's helper that a viz calls compiles in its own box too. The
stand-ins declare `sbTint`, so the function-viz source does not; and the
surface/volume camera's direction to the eye is `sbToEye()`, since the
stand-ins' `uniform vec3 sbEye` would clash with a function of that name. A viz's standard
functions are taken out of `spans`, so nothing feeds or shares them. The viz's
programs are compared as `vizGlsl_` beside `glsl_`, so an edit that changes
neither compiles nothing; `ShaderCompiled(..., viz)` reads a log from the viz's
programs with `vizLines_`. `CompileShader` builds the viz first and then the
box's shader, unless the box has nothing for a window or is a built-in
(`SetLibrary`). A function's viz keeps the old path: it is assembled alone.

**A function's viz** (`vizglsl::AssembleFunctionViz`): its own free reals are
found in `Rebuild` (a function's local becomes `float k = <uniform>;`, a top-level
one is blanked and renamed to its uniform), and what it takes is written in as
declarations and text, renamed with the rest (`Spliced`), a shared value renamed
to `(<its init>)`. The knobs -- its own literals and `imported_` -- go out on
`FunctionViz::knobs` (`VizStore::FunctionVizes`, which also fills a map of their
numbers this frame, `Canvas::vizKnobs`, set every frame outside the regather).
A box declares each knob of the vizes it needs once, skipping its own and what
it took (`imported_`), and `PullImports` reads them from `vizKnobs` -- so a drag
compiles nothing. Built-ins' numbers are their sketch's, fetched with
`PullImports(library->canvas)`. **`example`** in a function viz is spliced with
the rest, its `rand()` renamed to `sbExampleRand`, whose state (`ExampleRandom`,
in every box's prologue) a chosen body sets to the function's `NameSeed`:
`ret sbExample_T_W(param x); ret u(param p) { sbExampleState = Nu; return
sbExample_T_W(p); }`, with a forward declaration since the viz text comes after
the box's functions. The type is `FunctionTypeOf(param, ret)` -- input first. A
box taking such a body from another box needs that viz too (`Needed`: what it
draws with, plus any viz whose spliced `example` appears in `importedSource_`).
The page reads the body from `Program::InjectedBody`. A type with no viz example
(a function of multivectors) keeps `types::realfunction::ExampleFunctionBody`.

**`example`** runs in the compute program as `sbMode` 3, writing one value
where the answers go (`VizGpu::Example`: a buffer the size of one value, a
dispatch, a read -- a stall, so only for a new variable). `rand()` and its state
are in every stage, seeded by `sbSeed` (`types::NameSeed` of the name) in
`example` and by the vertex or pixel elsewhere. `Program::Rebuild` asks
`Canvas::example` (set by the app, `App::ExampleSource`, to `VizStore::Example`)
only where a value is new; `VizStore::Example` reads the built-ins for the
asking box's algebra if it has not yet, since a canvas being opened is built
before the first `Sync`. A box opened or pasted is given its canvas before it is
built (`SetCanvas`), or it would build against an empty one with no examples.
Two vizes of one type writing `example` are found in `Gather`
(`Canvas::exampleTwice`) and refused in both (`ExampleKey`, also in the import
key, so the error comes and goes as the second one does). The walls come from
`SpacePanel::ExampleFrame`.

**Any function is hoisted** (`otherSpans`, from `vizglsl::FunctionSpans`): one
the reader cannot read as an arrow -- two arguments, none -- goes above `main` as
written, with knobs for its free reals (`knobInside`), instead of landing inside
`main`, where GLSL cannot have it. In a viz box, anything else at the top level
(a constant, a struct) stays at the top too, where its functions can see it.

**What its sketch shares** (`Program::Rebuild`'s viz branch): a viz takes what
it mentions and does not define itself (`vizglsl::FunctionNames`, kept in
`ownNames_` so `ImportsStale` asks what the build asked), written by the same
`WriteImports` as an ordinary box. The imports go after the padded prologue, so
they sit on the same lines of all three programs (`Sources::sharedAt`, mapped as
"in something shared"); the shared values' globals are seeded at the top of each
`main`. A knob it takes is a uniform `VizGpu` sets on every run (`Slots::knobs`,
from `Program::imported()`); `Refresh`, from `VizStore::Find`, lays the meshes
down again when a knob has moved since, and `VizPane::Settle` counts the knobs
among what the answers depend on. A built-in viz fetches its knobs from its own
library's canvas (`PullImports(library->canvas)`) -- as saved.

**Three programs per window**: a compute program running `shape` and the questions
(`sbMode` 0 mesh, 1 position and grab for every value, 2 drag one value), and a
vertex/fragment pair for the drawing. Each stage gets the helpers and *its own*
standard functions; the others' lines are blanked, not removed, so a line number
is the same in all three -- and so a `frag` using `fwidth` or `discard` does not
break the other stages. Prologues are padded to one length so one map
(`ShaderLines`) reads diagnostics from any of them.

**Lean first.** Each program is built first with only the structs of the algebra's
types (`GlslStructs`), and with the whole algebra only if that fails, whose log is
then the one reported. Three programs carrying the whole algebra were 224 ms cold
(130 KB of products a ball never calls); lean, the ball is about 95 ms cold. The
rest is the driver's price for any compute program here, 50 to 80 ms, paid on
editing a viz. After the first run the driver's cache makes a built-in about 2 ms.

### On the GPU (`viz.*`)

- `VizGpu`: one window compiled. `shape` runs once per build into a buffer per
  piece (16384 vertices × 8 floats, a count in front); only the count is read
  back, once.
- `VizValues`: one dw window's values in a buffer -- each value's tint (4 floats)
  then its numbers -- uploaded only when the run changes. **One instanced draw per
  piece** (`DrawArraysInstanced`), the vertex shader reading the mesh by
  `gl_VertexID` and the value by `gl_InstanceID`, with an empty VAO bound (a core
  draw needs one). Back-face culling is off while a viz draws: a mesh wound the
  way anyone would write it must not vanish (this cost an hour once).
- **Nothing waits for the GPU**: `position`, `grab` and `drag` answers are
  dispatched, fenced (`glext::Fence`), and read on a later frame once
  `glext::Passed`. They are asked only when something they depend on moved (the
  values, the camera, the window), when the pointer is over the window, or while
  dragging. A drag is therefore a frame behind the pointer.
- **Asking uses the real pointer** (`carry::Position()`), not `hover::Pointer()`,
  which is "nowhere" during a held gesture -- that bug sent a dragged point off to
  (−552, 808, 648).
- `VizPane`: what one dw window hands its viz and hears back (items, the run, the
  answers), shared by the space window, the number line and the colour window.
  Panes are kept by a runtime window id, and released when their window goes.

### Which vizes there are (`VizStore`)

- The canvas's own viz boxes (`local_`), else the built-ins: `vizes/vizes.sketch`
  always, and `vizes/Cl(p,q,r) vizes.sketch` for the canvas's algebra. Each
  library is its boxes read from the file (`block` … `> line` … `end`), built
  against a canvas gathered from them alone, never drawn. Re-read when the
  algebra changes, or when a file's timestamp changes (checked once a second).
- **A built-in is compiled the first time a dw asks** (`Find` polls the box). A
  library viz that fails is logged once, with a `VIZ:` prefix.
- A local viz that does not compile gives way to the built-in.

### The dws' spaces

- **Space / Spacetime**: world space; `FrameFor` builds the same view-projection
  raylib's `BeginMode3D` uses (`GetCameraMatrix`, `MatrixPerspective` with
  `RL_CULL_DISTANCE_NEAR/FAR`), so what the viz is told and what it is drawn with
  agree. Cut: `sbCut`, `sbLimitsMin/Max`. **Which values go in is asked of the
  vizes**: `SpacePanel::Sync` takes every variable whose type `VizStore::Has` a viz
  for the window (no compile needed), and keeps a pane per window and type
  (`panes_`, keyed by window id and type), since one viz draws one type. A hit
  test asks every pane and takes the nearest by each viz's own `grab`. A real goes
  in as its one number, anything else as its parts (`PartsOf`); a drag still needs
  an array knob, so only a multivector can be dragged here yet. The space window
  used to accept `Tri` alone, fixed in C++ (`kPointType`) -- the drift again.
- **Numberline**: x is the value, y the same units upward from the line; the matrix
  maps that to the *row's* clip space, and the viz draws with the viewport set to
  the row (flush the batch before changing it, restore after), which clips a
  marker off the end. The line keeps its chrome: ticks, labels, play button,
  off-the-end arrows. A hit test at a point that is not the pointer (a second
  finger) goes by `position` rather than `grab`.
- **Plane** (`shaderwindow.*`, once called Picture): x and y are the plane's own,
  `PlaneFrame` maps the window's patch of it to the window's clip space, and the
  viewport is set to the window as the axis does. It holds one value: the
  argument of the function it shows (`PointOf`, a `Kind::Point`), one pane per
  box. A press within reach of it is a drag by the viz's `drag`, which
  `SetComponentValues` takes; pointing at it, not the bare picture, is what
  lights the argument up. Its name and x and y are the window's chrome, on a
  backing, kept inside the window, shown while it is pointed at or held. **The
  picture is drawn into a texture** the window's size (`pictures_`, at most 4096
  a side) and then onto the window, so a viz on the plane can read it:
  `sbPicture`, bottom row first, `sbPictureSize` pixels (`VizFrame::picture`,
  bound to unit 1 for the draw only). The loupe (22.5 pixels of chrome a side) reads the 5×5 texels around the
  point's own with `texelFetch`.
- **Picker / Cube / Cylinder**: the picker's plane, the ring's outer edge at radius
  1; the cube is RGB − 0.5, the cylinder HSV (radius s/2, height v − 0.5).
  Orthographic, from the window's own `Camera2`. Items are sorted far to near by
  the dw's own placement of the colour, since a flat draw has no depth test. The
  triangle's marker and the drag inside the triangle are the picker's own C++.

### Declared windows

- **The line** (`mathline` `Kind::Window`, `ParseWindowSigil`): hand-parsed
  before tokenizing, like `Viz(...)`, since the name is in quotes -- name,
  dimensions, then none, one or two `vec3(...)`/`Color(...)`. Blanked from the
  shader and from a viz's programs, as the other sigils are.
- **A box's** (`Program::declaredWindow`, `window_`, `windowLine_`): the first
  such line. Dimensions other than 2 or 3, or a built-in's name, fail the
  build on that line. `App::ShareAcrossCanvas` gathers them every frame, the
  first of each name, into `Canvas::windows`, with `ChooseBackground` filling
  colours not given (FNV-1a of the name for a hue; HSV 0.10/0.99 above, hue
  +0.06 at 0.32/0.82 below; one given: it times 0.72 below); a change counts as
  the canvas changing.
- **A viz naming one** is known if the canvas declares it. `WindowKey` -- the
  window's name and dimensions, or that it is not declared -- is part of a viz
  box's import key, so it is built again when its window comes or changes; a
  viz failing for want of its window keeps that key too (`CurrentKey`). Its
  programs are lit (`vizglsl::Assemble`'s `lit`) where the window has depth.
- **The window is a space window** (`SpaceWindow::dw`, the name: "Space",
  "Spacetime" or a declared one; `SpacePanel::SetDeclared`). `Sync` asks, per
  box, every window it could have -- its algebra's space, and each declared --
  for the values with a viz there; a box changing algebra carries its Space or
  Spacetime windows across first. A declared window draws no sky or cut, and
  the walls only with `WindowDecl::cuboid` (a trailing `true`, parsed in
  `ParseWindowSigil` into `Line::cuboid`; an error unless it has depth).
  **`cutOutside(p)`** is defined in a viz's fragment program as a discard
  outside `sbLimitsMin`/`sbLimitsMax` when `sbWalls` (`VizFrame::walls`: Space,
  Spacetime, or a declared cuboid) is set, and as an empty function in the
  compute and vertex programs and in `Stubs`, since a shared helper calling it
  is compiled into those too;
  its background is `DrawRectangleGradientV` over the window, drawn into the
  target before the view is narrowed. Flat (`Flat`): `CameraFor` gives an
  orthographic camera straight down, `across` tall about (`panX`, `panY`); the
  crop is `rlOrtho`/`MatrixOrtho`; a right-drag pans (`Turn`) and the wheel
  zooms about the pointer. Saved as kind 2 on the `space` record, with the name
  and the flat view after the rest.

### A viz of a function

- Named by in and out: `FunctionType` / `FunctionTypeOf` (R, R2, R3, C); windows
  per type in `FunctionWindows`; `sbShape` per window in `ShapeOf` (Numberline 0, Plot 1,
  Plane 2, Surface 3, Volume 4). Which functions a Plane takes is
  `Function::IsPicture`, which includes `IsPath` (`RToR2`): the window draws the
  whole square through `DrawFunctionInto` either way, and the path's viz leaves
  what is off the line clear. `DrawFunctionInto` tints the square with the
  function's colour, which the viz reads as `sbTint` (`VizzesMain` sets it from
  `fragColor`); a picture ignores it.
- **A path is fed as well as drawn** (`Function::sampled` includes `IsPath`).
  `CodeBlock::FedFunction` is the function read inside if it is fed, else the
  box's first path; `FeedFunction` and `App::FeedFunctions` use it, and a path
  is fed `Program::kPathSamples` (24) inputs evenly from 0 to 1, whatever a
  sampler says. `DrawFunctionInto` hands the same count to the viz as
  `sbSamples`, so the polyline's corners are exactly the fed samples; the
  squares are drawn only when `sbSampleMarks` is 1 (`DrawPictureInto`'s
  `marks`: the Plane pointed at, or the box's `SampleHover` set). The
  Plane's half of a pair is `ShaderPanel::SampleMarker`/`SampleUnder`
  (`ShowsFedPath`: the view shows the fed path). `NumberlinePanel::Sync` puts a
  path's spread on the line holding `name:parameter`; `SpreadUnder` and
  `BeginPullOutSpread` (from `App::FindPullable`/`HandlePull`, `Pull::spread`)
  carry it whole onto a new line, after which `Sync` finds it present and
  leaves it. `App::SampleWires` adds the pointed-at pair's wires to the box's
  highlights only, not to `active` (which would blink the argument's knob):
  the input to `name:parameter` over the function's lines, the answer to each
  `return` line as both `return` (code) and the function's name (typeset),
  coloured by `ActiveValue::tintOf`.
- **Spliced into every box that defines a function of its type**
  (`VizzesSource`, `VizzesMain` in `mathprogram.cpp`). Every function and global
  the window defines is renamed with a `_Type_Dw` suffix (`Rename`; not in
  comments, not after a dot), `frag` → `sbFrag_T_D`, `grab` → `sbGrab_T_D`, and
  `value` → `sbValue_T_D`, a dispatch over the box's functions of that type by
  `sbIndex` -- a function's place in `program.functions()`, which every drawing
  path uses (`BeginField`, `DrawFunctionInto`, `GrabAt`).
- The canvas carries the vizes (`Canvas::functionVizes`), filled each frame by
  `VizStore::FunctionVizes` for the types some box needs; a change re-gathers, and
  `VizzesKey` in the import key rebuilds exactly the boxes affected.
- **Standalone check**: the window is compiled alone against a `value` that
  returns nought (`Sources::standalone`, `FunctionVizReady`). Only a passing one is
  offered.
- **Helpers** (`FunctionHelpers`): `sbPaint`, `sbColourOf`, `sbThickness` (by
  output type); `sbEye`, `sbFrame`, `sbFilm`, `sbMid`, `sbHalfSpan` for the two
  with a camera; `sbSurfaceCamera` and `sbMarch` (the surface march, calling
  `sbValue_R2ToR_Surface` by name) for a surface; `sbVolumeCamera`, `sbHub`,
  `sbClip` for a volume. Uniforms: `sbRange`, `sbVertical`, `sbThick`, `sbOrbit`
  (a surface's), `sbCamAt`/`sbCamRight`/`sbCamUp`/`sbCamAhead` (a volume's),
  `sbLift`, `sbPixel`, `sbAt`. Declared twice -- `FunctionUniforms` and the
  preamble in `mathprogram.cpp` -- and a new one needs both.
- **A curve's `grab`** is `sbMode` 5: one fragment into the feed target, writing
  `sbGrab_T_D(sbAt)` to `sbFnOut[0]` and read back (`CodeBlock::GrabAt`).
  `PlotPanel::AskCurveAt` asks each shown curve's box at the press and takes the
  nearest within reach. (It used to compare the pixels round the pointer before
  and after each curve was drawn.)

### How the vizes drifted

Viz boxes arrived on 2026-09-04 with the fallback "a type with no viz keeps the
drawing the app was born with". Every window added after that was drawn in C++ in
its dw's file, because the viz box of the day was 2D, in screen pixels, with no
normals, lighting or fragment shader -- and nobody extended it or said that was a
choice. The plot's viz stopped working when functions became GLSL, since it
compiled alone and could not call the function. CLAUDE.md held both "a viz is the
user's" and the fallback, so nothing flagged the contradiction. Rule: see
`DESIGN.md` §9.

---

## Functions

- **The curve** (`RToR@Plot`) is coverage: the gap to the curve, measured square
  to it by dividing by the slope (taken from one step either side), faded over a
  pixel with `fwidth`. KNOWN: it breaks up slightly where very steep *and* sharply
  curved, since the slope uses a fixed step.
- **The surface** marches 160 steps, halving eight times onto the crossing -- the
  colour is the height at the hit, so taking the detected step banded the surface
  along the ray. **Only edges are supersampled**: a ray that passed within a pixel
  and a half before landing, or clipped a crest and came out before it was that
  deep, is marched four more times across its pixel and averaged by coverage. A
  pixel and a half because the march sees its approach a dozen pixels apart; both
  sides are looked for, or half the edge stays stepped.
- **The volume** is clipped to its cube by the slab test, then 96 steps
  accumulated front to back. **Its camera is built in C++ and handed over
  whole** (`VolumePanel`'s `EyeFor`; `CodeBlock::DrawVolumeInto`): the eye, and
  the rays through the film's right edge, top edge and middle, in the
  function's axes -- so the twelve edges drawn in C++ land on the cloud, and a
  headset's eye is handed over the same way. **Its turn is a quaternion**
  (`turn.h`, raylib-free) carrying the function's axes into the window's frame
  (x right, y up, z out of the page); the window's eye is on +z, `distance`
  half-widths off, so its right, up and back are the turn's rows. Right-drag
  turns it about its own up (dx) and tips it about the page's x (dy) -- what
  yaw and pitch did. Saved as `volume ... span qx qy qz qw distance size`; the
  older `... span yaw pitch distance [size]` is still read (recordings hold it)
  and made the turn it was (`turn::FromYawPitch`).
- **Both are marched in the box's own fragment shader**, not meshed: no vertex
  buffer, second program or draw path, and the same loop shape either way.
- **Cameras**: the surface's eye is `(-sin yaw · cos pitch, sin pitch,
  cos yaw · cos pitch)`; the space window rotates a point about +y. Those orbit
  opposite ways for the same sign of drag, so what has to match between windows
  is where the camera ends up, not the sign. (The space window was once left
  turning the other way from the surface and volume.)
- **Prototypes**: `ExampleFunctionBody` in `types/RealFunction.*`; a prototype
  with a later body in the same box loses its span and is hoisted as written.
- **Feeding** is `sbMode` 3, one fragment per sample, after the body. `pick` is
  the sampler's word because GLSL reserves `sample`. Bounds: `kMaxSamples` 256,
  `kMaxStride` 16.

---

## Space and spacetime windows (`spacedw.*`)

GPU lessons not to undo:

- **It draws multisampled**, into a 4x framebuffer resolved into the shared
  texture; a plain render texture gave every edge a staircase.
- **One render target between all windows**, drawn into and blitted at once;
  released when the last one goes, by hand. **It is the screen's size**
  (`EnsureTarget`, made again when that changes -- a render's frame too), and
  each window draws only its part inside the screen, where it is: viewport and
  scissor that rectangle, and the projection the window's whole frustum cut
  down to it (`rlFrustum` after `BeginMode3D`, which would otherwise take the
  target's shape). The vizes are given the same cut-down `viewProj`, and that
  rectangle's size and pointer. So a window is drawn at the pixels it is shown
  at -- it was a 1024x576 target stretched, which went blocky zoomed in -- and a
  corner zoomed in on costs a corner. Picking still uses the whole window's
  view (`FrameFor`, `Project`).
- **raylib frees a material's shader with its model.** The models share shaders
  (the sky's is swapped between two), so they are handed back the default shader
  before unloading, and the real ones are released once each.
- **An indexed mesh keeps its winding in its index buffer.** raylib's cube is
  indexed and its sphere is not, so turning the cube inside out and uploading only
  vertices and normals flipped its lighting while leaving it facing the same way --
  a solid block hiding everything inside.

The windows `Sync` keeps an arrangement: a point already in a window stays there;
a new one goes to its box's home window, which is also where a fed spread is
shown. The canvas file records each window's points.

---

## Interaction plumbing

- **Nothing hovered while held** (`hover.h`): the app sets one flag a frame from
  the list of gestures; every *hover* reads `hover::Pointer()` (nowhere while
  held), and a gesture's own code reads the real pointer. So what a held thing
  says about itself -- its wires, its rim, the drop target -- is untouched.
- **A drag in flight owns the pointer**: a panel whose `Dragging()` is true gets
  input first, or a release over another window's rim would be lost. Reaching for
  a *selected* window's rim carries the selection. Only the menu opening abandons a
  gesture.
- **A carry can follow a finger** (`carry.h`): with two fingers down the emulated
  mouse follows the first (still) finger, so a window pulled out by the second
  would never move. The panels ask `carry::` for position and button.
- **The closed-hand cursor is drawn**, since GLFW's "hand" is the pointing one: the
  system cursor is hidden and ours drawn in two passes, to read on light and dark.
  Losing the window counts as letting go, so it is never left hidden.
- **What is under the pointer** is asked the same way for mouse and finger
  (`App::FindPullable`). A plot with one curve needs no question. A field is under
  the pointer anywhere along its row; off every marker, the last painted wins.
- **A dw's name on hover** (`windowname.h`): a dw offers its name while pointed at
  or carried, as it draws, and the app writes the last one offered after every
  window, so nothing covers it. The name is the one a viz box uses.
- **What a box can define, on its rim** (`boxhelp.h`): `CodeBlock::Draw` offers
  `vizglsl::VizHelp(vizType)` (a function type's three, or a value type's eight,
  heads written with the box's type) or `vizglsl::WindowHelp()` while its rim
  is hot and no button is down; `App` draws it after the menu, beside
  the pointer and kept on screen, once the same box has been offered for
  `kDelay` (0.45 s). The text lives in `vizglsl.cpp` beside the standard names,
  raylib-free; backticks in it mark code, laid out in the code face, and a line
  breaks only at a space. The menu uses it too: it withdraws what the boxes
  under it offered, and its Camera and Microphone rows offer what a click on
  them does; while it is open the card is at the mouse, since the canvas's
  pointer is nowhere then.
- **Reset view** (`resetview.h`): drawn like the name (`windowname.h`): a
  window offers it as it draws (`resetview::Offer`, inside its name's hover
  test, which also counts the pointer on the button, `Over`, so reaching for it
  keeps it up), and `App` draws the last one offered after `windowname::Draw`.
  Each panel asks `resetview::Pressed` first in its `HandleInput` loop, before
  the test that skips a window the pointer is not inside. A press on the button
  would otherwise go to whatever box is under it, so `App::Update` asks
  `resetview::PressedOnLast` (the rect drawn last frame) before the boxes and
  hands that press straight to the panels. "Moved" is the view's fields
  against a fresh default-constructed struct (`Plot`, `ShaderView`,
  `SurfaceView`, `VolumeView` plus its argument, `SpaceWindow`), and reset is
  copying those fields from one, so a changed default changes both. A number
  line's is `OutOfSight` (a shown, known value off its ends), and its reset is
  `Reframe`. Its height is the name tag's; `Fits` wants the name's width, 8 px
  and its own across the window.
- **Pointing at a name asks every window where it is.** A window reports what
  is under the pointer (`ActiveVariables`), and the text's side of the same
  question is `lightUp` in `App::Update`, which asks each panel's `MarkerFor`.
  A window standing for a value needs both, or the light goes one way only: the
  colour and space windows had only the first, so hovering a colour's name lit
  nothing. A new dw that shows values adds its `MarkerFor` to that list.
- **What is lit blinks everywhere it is shown**: the app hands the whole lit set
  (`active_`) to every window that shows values (`SetLit`), and each adds it to
  what it lit itself. Each window used to blink only what was under its own
  pointer or being dragged, so a name pointed at in the code got its wire but
  its value did not blink. A new dw that shows values takes `SetLit` too.
- **A wire's side** is one bool per held value, frozen while held (`WireAnchor`).
  Continuous geometry was tried and undone as a second mechanism for the same
  problem. Wiring is meant to stay simple: the smallest fix, and revert growth.
- **The lasso**: the eight things every panel does with a selection (catch, clear,
  ask, find a rim, remember positions, move, draw rims, erase) are written once in
  `selection.h`; a panel only says where its n-th window is and what closing one
  means. A third copy in `spacedw.cpp` had drifted, testing the raw stroke rather
  than the closed loop. The loop closes with a cubic Bezier from the stroke's
  first two and last two points.
- **Where a window goes first** (`dock.h`): flanking slots alternate right/left
  down two columns, one height for all; the order is set once where the panels are
  chained (`App::Init`, `SetBefore`), so a new kind is one line.
- **Where a new window goes** (`App::FindGap`): every window's rectangle in world
  units (`WindowRects`, from each panel's `Rects`), then outward from the centred
  spot ring by ring on the grid (the drawn lattice, or the base grid where that is
  finer), keeping the nearest place that clears every window by two base dots,
  and stopping once a ring is further out than the best so far. `CentreOn` glides
  the camera (0.45 s) unless the window is already within 2 px of the middle. Used
  by `NewBlockAtCentre`, Ask Claude, and Insert from the menu (which places the
  media, reads its loaded size, then moves it).
- **Placement**: `kDotsPerLine` from the font at startup; `kGridMinPx/MaxPx`
  (halved when the dots doubled); `SnapStep` uses an in-between dot only once it
  has faded at least halfway in; `SnapToGrid` in `grid.*`; every box placement
  goes through `App::PlaceBlock`. Drawing the dots at 1920x1080 costs half a
  millisecond, only while they are up.
- **The grip** (`grip.h`, `App::HandleGrip`): asked before the rims and the text,
  since it sits just inside both. A drag becomes one scale -- the pointer's
  travel along the window's diagonal (`GripScale`) -- snapped for pictures and
  prose (`SnapResizeScale`), applied about the window's top-left as it was at the
  press; a box's overlaps are resolved on release. A picture's grip is its fourth
  crop corner (`MediaPanel::GripOf`). **The wheel has its own flag** in
  `Viewport::Update`, apart from `pointerFree`: a hovered picture or rim claims
  the pointer but not the wheel, which zooms unless a conversation or a window
  with its own wheel (`DwUnder`'s kind) is under it. Dev: `--dev-keys
  "grip:dx,dy"` drags the dev box's grip by that many world units.
- **A display window's grip** (`Resizable`, in `grip.h`): every panel says how
  many windows it has, where each is on screen, how to loosen one
  (`LoosenWindow`: its screen top-left becomes its `worldPos`, `docked` false)
  and its `size` -- a multiple of where its kind starts, used only while loose
  (`RectFor`), saved last on its record and read only if there. The app asks the
  panels in draw order after the pictures and before the boxes, and draws their
  grips itself, over all of them, with `DrawGripOnAnything` since a window's
  inside can be any colour. A number line loosened by its grip keeps the width it
  had docked (`NumberLine::looseWidth`, world units, saved after its size); one
  carried away still takes the standard loose width. Dev: `"dwgrip:kind,index,dx,dy"` (kind in `Resizables()`
  order: axes, plots, pictures, colours, surfaces, volumes, spaces).
- **Undo** (`TrackUndo`): a step is the canvas text without the camera (4 KB, a
  tenth of a millisecond for the demo deck), taken once nothing is held and a
  moment has passed since the last click, key or wheel. Restoring keeps a box whose
  lines are unchanged (shader, caret history and all), moving it to its recorded
  position exactly, not re-snapped. Pictures and videos are reloaded from disk on
  every undo -- the next thing to keep, if a canvas full of them makes undo slow.
- **Touch**: real multi-touch comes from `WM_POINTER` (`touch_win32.cpp`, which
  subclasses the window procedure; `GetPointerType`/`GetPointerInfo` resolved at
  run time). raylib's touch API is mouse-synthesised on Windows desktop. Legacy
  mouse events from touch pass through, so a tap still works the menu; the
  viewport ignores mouse panning while a finger is down and briefly after.
  `FLAG_WINDOW_HIGHDPI` is deliberately off: with it, the draw space is scaled
  while `GetMousePosition()` is not. Touch work is deferred: keep touch paths
  minimal until a touch pass. Known edge: holding a number line with a finger
  presses on it, which makes a stray value before a pull; untested on a
  touchscreen.
- **Two values made into a third**: "together" is the distance halved, floored at
  90 px and capped at 200 (it was 46 px, and no hand could reach it). A finger is
  followed by its id where that exists and by its last position otherwise, and
  "have they met" is asked before "are both still there", since a digitizer drops
  one of two touching fingertips exactly as the gesture succeeds.
- **Slides by swipe**: on a touchpad, Windows reports a two-finger horizontal swipe
  as horizontal wheel, piled up until decisive, one page per sweep (GLFW inverts
  the axis, so "right" arrives negative). On a touchscreen the canvas holds still
  until the fingers have travelled; a change of separation makes it a pinch from
  that moment. A window under the fingers takes the pan but never the swipe.
- **Delete slide** sits just inside the rim's grab band; a slide too small on
  screen for it is not offered one; going to the button keeps the offer open.
  A slide's body goes under its title by the height the title turned out to be.
- **Prose**: rows are not lines -- the geometry is a list of rows, each a slice of
  a line, the slices partitioning it so every caret position is in one row. The
  caret is a byte offset in the source, so it survives the source toggle. It is
  clamped above the sigil, and so are the deletes. The strip is drawn after every
  box, since a neighbour can land over it; its toggle sits in the strip, not at
  the box's edge, which an unwrapped paragraph would push off screen. The measure
  bar sits clear of the rim's grab band.
- **Clipboard**: the system one, for text -- the caret is a byte offset into UTF-8,
  so text goes in as bytes and a newline splits the line. Windows stay on our own.
- **Pasted text** is inserted without the carried indentation (`InsertCodepoint`
  carries it for typed Enter only).
- **Several carets** (`others_` in `CodeBlock`): the box's own caret is always
  the newest, so everything that knows one caret still works, and the others are
  a list beside it. `ForEachCaret(op)` runs an edit at each in turn, top to
  bottom, by putting it in the box's own caret: the ones not yet done are held as
  distances from the *end* of the text, which no edit above them changes, and
  the ones done as distances from the start, which no edit below changes -- so
  no edit has to know how to move the others. Carets that meet become one. Undo
  snapshots past the first of a keystroke are dropped, so it is one step, and
  undo restores one caret. Anything that sets the lines from outside (a knob
  writing its number, Claude) leaves the others where they were, clamped.
- **Dev**: `--dev-box "line|line" --dev-keys "caret:0,7 ctrl+d type:xy"` makes a
  box, puts the caret in it and plays named keys through the calls `HandleInput`
  makes (`CodeBlock::DevKeys`), then logs its lines as `DEVKEYS:` -- the way to
  test editing without sending keystrokes to the desktop. `paste:a|b` pastes
  without touching the clipboard. `wait:N` spreads the rest over frames, so a
  compile can come back: `blur` and `focus` move the caret out and in,
  `compile`, `click-balloon`, `click-ask` (the balloon's Claude button, which
  really asks) and `state` (logged as `DEVKEYS-STATE`) test the
  error balloon. `set:name=value` moves a knob as a drag does. `alt+up` and
  `alt+down` move lines (`MoveLines`); `ctrl+home`, `ctrl+end`, `ctrl+up` and
  `ctrl+down` move the caret (`CaretToBoxEnd`, `kCtrlStride`).
- **`--vizes <folder>`** reads the built-in vizes from there instead of the repo's
  `vizes/`: the way to test a change to them while Hamish has one open.

---

## VR (`xr.h`, `xr_win32.cpp`, `inject.*`)

- **OpenXR**, its loader fetched and built static like raylib, finding whatever
  runtime is registered (`HKLM\SOFTWARE\Khronos\OpenXR\1\ActiveRuntime`; here
  Meta's). Drawn with the window's own GL context (`XR_KHR_opengl_enable`, the
  current `HDC` and `HGLRC`). Hand tracking (`XR_EXT_hand_tracking`) and
  passthrough (`XR_FB_passthrough`) are optional: without them it starts anyway
  and says what it lacks. **Meta offers neither over Link unless Meta Quest Link
  > Settings > Beta has *Developer Runtime Features* and *Passthrough over Meta
  Quest Link* on**; with the headset unplugged `xrGetSystem` says
  `FORM_FACTOR_UNAVAILABLE`.
- **Virtual Desktop**: while `VirtualDesktop.Streamer.exe` runs, its runtime
  (VDXR) is asked for instead, through `XR_RUNTIME_JSON` set before the loader's
  first call (`PreferVirtualDesktop`; an `XR_RUNTIME_JSON` already set wins).
  It offers OpenGL and hand tracking, and no `XR_FB_passthrough`: where a
  runtime has no passthrough layer but offers the `ALPHA_BLEND` environment
  mode, the frame is ended in that mode, so whatever is left transparent shows
  the room. **VDXR offers neither** (only `OPAQUE`): Virtual Desktop shows the
  room by chroma key, its own passthrough setting swapping one colour (magenta,
  `#FF00FF`, by default) for the cameras' picture. So under it (the runtime's
  name says "Virtual") a 16×16 magenta quad is the first layer, in the head's
  space 50 m off and 400 m across; the hole in the screen shows it too. Keyed
  edges are hard -- the laser's coverage edge is blended into magenta. **Lesson**: on this Surface (Iris Xe and an RTX 3050 Ti), Meta Quest
  Link says the graphics card is not compatible, its USB interfaces having no
  driver -- the laptop's two-chip arrangement; Virtual Desktop does not mind.
  The executable exports `NvOptimusEnablement` and
  `AmdPowerXpressRequestHighPerformance` (main.cpp), so it opens on the NVIDIA
  chip: VR draws through its context.
- **Three layers**, back to front: passthrough; a quad layer holding a copy of
  the window's frame (`glBlitFramebuffer` from framebuffer 0, which also resolves
  its multisampling), so the compositor samples the text once at the headset's
  resolution; and a projection layer per eye holding only the laser,
  premultiplied, transparent elsewhere. The images are `GL_SRGB8_ALPHA8` and
  filled with the window's bytes untouched (`GL_FRAMEBUFFER_SRGB` off), so they
  are shown as the window shows them. The laser's edges are coverage in its
  shader (`fwidth`), not multisampling.
- **Where it sits in the frame**: `App::VrBeginFrame` before `App::Update` (it
  calls `xrWaitFrame`, so the headset times the loop, and turns the monitor's
  vsync off while it does), `App::VrEndFrame` after drawing and before
  `EndDrawing` swaps. raylib's batch is flushed first. Every bit of GL state it
  touches is put back (`SavedGl`): raylib remembers its blend mode rather than
  setting it again.
- **The laser drives raylib's input, not the cursor** (`inject.*`): raylib's own
  GLFW callbacks are found by swapping in null and getting them back, and called
  with the laser's position, its two buttons and the wheel. That is after `EndDrawing` polled the
  events and before anything reads them, so every `GetMousePosition` and
  `IsMouseButton...` sees the laser and the real cursor never moves. Only a
  change of button is passed on; whoever stops using it lets go (`StopVr`).
- **Hands or controllers**: for each side `Track` asks the hand tracker first
  and the controller actions only if the hand is not tracked. Each frame starts
  with neither hand `known` and no fingertip, so nothing is left from the last.
- **A tracked hand** (`TrackHand`, a hand tracker for each; `AimHand`) has no
  beam: it is `aimed` while `hovering` -- the nearer of its index and middle
  tips, along the board's normal, under 2.5 cm (3.5 cm to let go, 5 cm behind
  still counts), over the board to 2% past its edges -- or while its `side`
  (the middle pinch) is held, from anywhere, or an index pinch begun aimed
  lasts. Its pixel is the index tip straight in, smoothed over 45 ms. A
  controller's side button is `aimed` from anywhere too: the left's at the spot
  straight in, the right's along its laser, or straight in when the laser
  misses the board's plane; and neither is lost to the keyboard rule. The
  index tip within 2 cm of the thumb tip is `pinched`, the middle's is `side`,
  3.5 cm to let go, one at a time; either under 3 cm (`kPinchSteady`) and not
  yet pressed is `steadying`, the hand's form of the trigger's hold. A hand
  becoming aimed takes `active`. **Its stand-in** (`DrawHand`): every bone,
  and across the knuckles and the heel of the palm, a beam quad turned to the
  eye as thick as the thinner joint's `radius` (at least 4 mm), and a dot at
  every joint, in the grips' grey, after the solids -- with the laser shader's
  `sink` on, which hides a fragment behind the board's plane whose line from
  the eye crosses the board (`Sunk()`, coverage at both edges). Then **the
  pinch rod**: thumb tip to the nearer of index and middle tips (the held one
  while held), 1.2 mm thick, white, blue while held, and an orange tick across
  it at `kPinchOn` from the thumb, `kPinchOff` while held. **Shadows** (`DrawShadows`, the laser
  shader's `disk` 3): first into each eye, onto nothing, with `GL_MAX` so
  overlapping segments do not darken; each finger from its proximal joint to
  its tip (the thumb's two), a capsule in the board's own metres -- the
  joints' radius, blurred by 1.5 mm + 0.3 × depth, alpha 0.5 × (1 − depth / 7
  cm) × the hand's `shadow` (0 at 3.5 cm, 1 at 2.5) -- clipped to the board in
  the shader, since over the magenta it would be keyed wrong.
- **The laser**: from the right controller's aim pose, smoothed over 45 ms.
  **Two rays** (`State::Ray`, left and right), each a
  controller's aim pose, trigger and side button -- one action set, `pointing`,
  its actions with both hands as subaction paths, bound for
  `oculus/touch_controller` (`squeeze/value` the side) and
  `khr/simple_controller` (no side); 0.65 in, 0.35 out. A rising trigger or
  side makes that ray `active`, and only it reaches `Pointer`; `switched` says
  it changed, and the app then lets go and presses on the next frame, so the
  jump is never a drag. A ray found from a controller (`Ray::controller`) is
  drawn with a grip (`DrawGrip`): the beam quad and two dots, opaque dark grey,
  10 cm back from the aim origin and 3.6 cm thick. **The laser holds still from the first 8% of a pull**
  until the press has been made: pulling jerks the controller off a knob.
  `zoom` (both rays' `side`, controllers' buttons or hands' middle pinches,
  aimed or not) hands over `spread`, the distance between the two rays'
  origins, and `zoomX`/`zoomY`, the right's pixel when it `meets` the board's
  plane (a hand always does, straight in), else the window's middle. Before
  anything else, even an unaimed pointer, the app lets go, holds the pointer
  there, and gives `inject::Scroll(log(spread / last spread) / log(1.15))` --
  the wheel's own step, so the steps multiply up to the spread's ratio, and
  whatever takes the wheel at that point takes the zoom. `spread` is never
  under 2 cm. A side pressed while the other is held does not take `active`,
  so when one lets go the pointer is still the first's, and the app presses
  its right button again the frame after (the pointer jumping back first).
  The screen is placed 45 frames after the head is first tracked:
  Virtual Desktop's first poses put it on the floor. The screen is 49 cm ahead, its top 2 cm above
  the eyes and 44 cm tall, as wide as the window's shape makes it (`screenWidth`, set
  each frame), turned only about the vertical -- or, with the camera known,
  along the head-to-camera line: turned about the vertical and then tipped
  about its own x (`Place`), its middle 49 cm along that line, so the hole is
  in the middle of the screen. Matched (`Session::SetCameraTurn`, given the
  match's turn when it is kept and when VR starts with one in settings), the
  screen's axes are the camera's: x its picture's left (`-rotation` row 0), y
  its up (row 1 negated), z the way it looks (row 2) -- when that is towards
  the head -- so the screen is parallel to the picture (`FromAxes`).
  `Options::uncalibrated` (in VR, no camera put this session, or no match)
  makes the menu's button read "Record (no calibration!)"; a button's label
  too wide for it is set smaller. Ctrl+Shift+3 is held: pressed, `App::vrPlacing_` and
  `Session::PlacingCamera(true)` -- no screen layer, no shadows, solids, lasers, ripples
  or smiley, the pointer emptied, and the blank ball at the tip (`State::placingTip`, the
  last place it was seen; the smiley shader's `screenHalf` negated so nothing hides it).
  Let go (of any of the three), `PlaceCamera` puts the camera at that tip and sets
  `App::vrPlaceAt_` four seconds on; the app draws the
  countdown at the top of the window, and at it calls `Recentre`. A ray meeting its plane below the
  bottom edge is not `aimed` unless pressing -- the hands at the keyboard.
- **One laser, and a hand on the board**: at the end of `Aim`, the tip's depth out
  of the board (smoothed origin, along the screen's normal) gives `inward`, 1
  within 3 cm or behind and 0 from 8 cm; the right ray's pixel is moved that
  far from where its ray meets the board to where the tip is straight in
  front of, and the left ray has no beam (`Ray::beam`) and is `aimed` only at
  1. **Contact** (`Ray::contact`) is the tip within 5 mm of the board or
  through it, held until 15 mm out -- not a press; its start, on
  the screen, leaves a `Ripple` (at most 8, gone after 0.45 s), drawn in the
  board's plane by the laser shader's third shape (`disk` 2, a ring). A press
  -- a button's or a touch's -- takes the pointer only from a ray that is aimed, and a pointer
  whose ray stops being aimed goes to the other if that one is -- so taking
  the left hand off the board gives the pointer back to the right.
- **Cursors** (`App::DrawVrCursors`, `DrawArrowCursor` in theme.h): drawn into
  the window's frame while the headset is showing -- so they reach the screen's
  copy -- at `GetMousePosition()` (the injected pointer, or the mouse's when no
  hand points) and, fainter, at `Pointer::other` when `otherAimed`. The headset
  draws no dot.
- **The head is the VIEW space**: under Virtual Desktop its origin is exactly
  between the eyes and it faces as they do (logged, to a tenth of a degree and a
  millimetre). A screen that came out a few degrees to the left was the head
  turned toward the keys as they were pressed. An
  `XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING` -- the headset's own
  recentring -- places the screen again on the next tracked frame. Virtual
  Desktop's recentring moves the STAGE as well as LOCAL (both events come), so
  for the room's own type the camera is carried by the inverse of
  `poseInPreviousSpace` and `TakeRoomMoved` has the app keep it again. A held solid turns
  with `Ray::facing`, the hand's turn smoothed over 70 ms (`kTurnSmoothing`).
- **Solids** (`xr::Solid`; `VolumePanel::Solids`): each volume's window, in
  window pixels, and its turn, handed over before `BeginFrame`. `Stand` puts it
  in the room -- edge the window's width, centre over the window, out by its
  half-edge plus 2 cm, facing `screen · turn`. `Look` gives each eye the
  pixel rectangle its eight corners cover (all of it if one is behind the eye)
  and the eye and rays across that rectangle in the cube's coordinates (corners
  at ±1), from the view's fov tangents; `App::DrawSolids` draws them with the
  box's shader into the eye's image -- raylib's projection set to that image's
  size and put back, blending colour by alpha and alpha over (the image is
  premultiplied, the cloud is not) -- before the session draws the twelve edges
  as beam quads, the smiley and the lasers. Only the rectangle is marched. The
  window's square on the screen's copy is cleared to the canvas colour.
  **Holding**: a press whose ray tip (fingertip, or controller aim origin) is
  within 1.1 half-edges of a solid's centre, in its axes, takes it instead of
  clicking (`Ray::grab`, not reported as `pinched`, not taking the pointer); the
  hand's turn since (controller aim pose, or the palm joint) is said in the
  screen's frame and put before the turn the solid had, and handed back as
  `Pointer::grabbed`/`turn` for `VolumePanel::Hold`. **The cloud goes with the
  hand**: where the tip was in the cube when it took hold (`Ray::grabAt`, cube
  coordinates) less where it is now in the cube turned as it now is, is
  `Pointer::moved`, in half-edges; `Hold` puts the function's argument at its
  value when the hold began (`taking`, the first frame) plus that times the
  span's half -- so the cloud's point that was at the tip is at it still, and
  a turn is about the hand. The turn and the argument are part of the canvas,
  so a recording keeps them.
- **The room is the STAGE space** where the runtime has one (the boundary's
  floor, the same every session), else LOCAL; `RoomLasts` says which, and only
  a lasting room's camera position is written (`vrcamera x y z` in settings).
  Nothing reads it at the start: the smiley shows only once the camera is put
  or matched in the session.
- **The smiley** is a sphere impostor: a quad facing each eye, the ray through
  each pixel met with the sphere in its fragment shader, the face painted in the
  sphere's own coordinates as distances (eyes, glints, eyebrows, a smile arc and
  an "o", crossfaded), every edge `cover()`. Its mouth and eyebrows are
  `Twitch`es -- a wait, a hold, a seventh of a second's ease. It hides itself
  where the screen is between the eye and it, per eye, except inside the hole.
- **The hole** is the rectangle round two circles: where each eye's line to the
  camera crosses the screen (the eyes 32 mm either side of the head, along its
  right), each the smiley's radius seen from there plus 6 mm. The same for both
  eyes, since it is cut into the one screen image; the smiley's shader hides it
  outside the same rectangle (`holeHalf`). While there is a hole, `DrawSmiley`
  draws two balls with the one impostor shader: a blank one (`blank`, no face)
  of `kBallRadius` at the camera, and the face, `kFaceShrink` of the smiley's
  radius seen through the hole, at the hole's middle and its own radius out
  from the screen -- in front of it, so never hidden. Cut into the
  quad layer's image after the copy: alpha set to 1 everywhere (the window's
  alpha is whatever its blending left), then the rectangle (the laser
  program's `disk` 4, its edge as coverage) blended to nothing, so
  the layer is premultiplied with `BLEND_TEXTURE_SOURCE_ALPHA`. The shader was
  looked at by drawing it in a throwaway raylib window; nothing in the app shows
  it without a headset.
- **Recording**: `App::RecordedView` takes `Session::Snapshot` (the head, the
  screen and its size, and each side's `xr::Reach` -- a hand's index and middle
  tips, or a controller's aim turned so its -z is the laser, and the two
  buttons) into `recording::View::body`, written as a `w` line after the
  frame's `f` line -- seven numbers a pose, `%.5g`, then per side its kind and
  its poses and a flags number -- and read back onto that frame. An older `v`
  line (the right hand's 26 joints) is read for its index and middle tips.
  Every frame in VR differs, so every frame is written.
- **Matching the camera** (`calibrate.*`, raylib-free): a direct linear
  transform from the pairs (each side normalised about its middle first), taken
  apart into a camera from the bottom row up; then Levenberg-Marquardt over seven
  numbers -- a turn, a place, a focal length -- with the centre fixed at the
  picture's middle and the pixels square. Started at the linear guess and at
  zooms from 30 to 100 degrees (each start moved along its axis to keep the
  points their size), and the best fit kept. Pictures in fractions of
  themselves, so it holds at any size. **Lesson**, from made-up cameras: with
  marks 5 pixels out and the fingertip 5 mm, points in a box a metre across in
  front of you put the phone 60 cm out; points near it and far from it put it
  within 3-5 cm and the field of view within 1.5 degrees. Fit is not truth: the
  bunched case fits as well as the true camera does.
- **The matching screen** (`camera_match.*`): `video::Live` reads the device
  through ffmpeg (`capture::CameraInput`, the test picture under
  `SKETCHBOOK_TEST_CAPTURE`) and keeps only the newest frame. The pinch it reads
  is the hand's own (`App::vrPinched_`), not the button, so it counts wherever
  the laser points; the frame frozen is taken 0.6 s later, if the fingertip has
  stayed within 1.5 cm. Kept, it is `vrcameramatch` in settings (the picture's
  aspect, then `calibrate::Write`) and `vrcamera.txt` in each VR recording. The
  dev key `match` opens it without VR, to look at. The picture is drawn
  mirrored (its source rectangle's width negated), so a mark's `u` is one less
  the fraction across, and a projected point is drawn at one less its `u`.
  **ffprobe refuses `-re`** -- the test picture's input has it -- so
  `video::ProbeInput` takes it out. Its words follow the right
  hand's kind in `Session::Snapshot` (a controller: the trigger and its tip,
  where the laser starts; a hand: the pinch and the index fingertip). While it
  is up the app hands the headset no solids, so no cube stands over the picture.
- **Mixed reality in the editor** (`editor_mixed.cpp`): on when a recording has
  `vrcamera.txt`, a camera file and frames in VR. The canvas is laid out at the
  window size the recording was made at (the screen override) and drawn into a
  target of that size; the frame is the camera's video, fitted, and then the
  match as a GL camera -- rows y and z of its turn and place negated, since it
  looks down +z with y down -- drawn in that rectangle: the screen as a quad
  as it stood **without its background**. With the phone behind the screen
  (`ComposeMixed`'s `mirrored`), the frame is mirrored three ways at once: the
  phone's picture drawn with its source width negated, the GL camera's x
  (projection[0] and [8]) negated about the picture's middle, which the
  viewport is, and a volume's film rectangle and its right ray taken from the
  other side. The canvas is
  drawn twice, over black and over white (`App::SetBackdrop`, no dot grid), and
  the quad's shader takes the black one as premultiplied colour and one less
  the difference as coverage -- exact for text's edges and shadows, which a key
  colour would fringe. raylib lets go of a second texture whenever it flushes,
  so the white one is attached after the blend mode and the first texture; the laser as two triangles turned to the
  phone, and the headset with its front cut off, far to near. **The headset is
  one quad, its open front**: `kEyeFragment` takes each pixel's ray into the
  headset's axes (x right, y up, z back), and follows it in from the front to
  the nearer of the two eyeballs (each a ball met analytically, with coverage
  at its rim; the iris and pupil as angles from its gaze, the lid the part
  above `1 - 2 lid` along y) or else to the inside wall it leaves by (the
  back, or the side: across, the pill is a stadium -- a box and two discs,
  convex, so the ray leaves it when it leaves the last of the three; very
  light grey, the back lighter, deeper a little darker). The quad is the
  pill's bounding rectangle; outside the stadium is discarded, its edge as
  coverage. A ray
  that reaches the inside only through a side never crosses the front, so is
  never drawn -- the walls hide the eyes from the side without being drawn
  from outside, and with no depth buffer. The pill: 12.8 by 5.75 cm, its ends
  half circles, from 3.7 cm ahead of the eyes to 0.8 cm behind (two thirds of
  a headset's size, which looked too big), its middle 1 cm below the eyes --
  the eyes just fit, a millimetre from its top; the eyes 3.1 cm either side of the
  head and 4.4 cm up -- looked at, not measured. A ball's gaze is straight ahead turned by the pupil's offset
  (0.55 of a unit each way). The gaze keeps
  what it is on until another candidate has been 4 degrees nearer for 0.25 s;
  the pupils follow over 45 ms; the blinks are drawn from a seeded generator, so
  a render matches the monitor. `phonelag.txt` keeps the phone's lag; nudging it also remembers it as `cameralag` in settings, which a recording with no `phonelag.txt` starts from; with neither, 120 ms. Measured by correlating how much the picture changes frame to frame with how fast the recorded head moves: this laptop's webcam ran 110 and 130 ms behind (two recordings with plenty of head movement; one with little gave a weak 30). Tested on
  a recording made by hand (`recording::Recorder` writing made-up bodies, ffmpeg
  a test video), since nothing else exercises it without a headset.
- **Testing**: starting a session takes the headset's display over, so it is not
  done without Hamish. What the runtime offers can be asked without one: an
  instance and `xrGetSystem` change nothing on the headset.

## Media (`media.*`, `video.*`)

`ffmpeg` is asked for raw frames, read off a pipe on a worker thread into a
**bounded** queue -- nothing decoded to disk, nothing held but the next few frames.
Seeking restarts the child, so scrubbing asks for a seek every so often rather
than every frame. In the editor, the face's picture goes back only once the last
seek has shown a frame -- scrubbing back asks for an earlier moment every frame,
and a child restarted every frame never shows one -- and a seek's first frame
is shown at once, even if it is a little later than asked. `video.*` is raylib-free: it hands back bytes, and `media.cpp`
makes the texture. If `ffmpeg` is not on the path, the window says so. Crop
handles sit inside the rim's grab band and clear of the transport.

---

## Saving, settings and the log

- **The format** is plain text, one record per line, written by `App::WriteCanvas`
  and read by `LoadCanvas`. A save is **written beside the file and moved over
  it**, so a crash leaves the old file whole.
- **Auto-save** uses the undo machinery's idea of a change, so opening a canvas, a
  build coming back, or an axis framing itself never rewrites a file. Every few
  seconds while a box is being written in, and before another canvas opens or the
  app closes.
- **A capture does not auto-save**: a window popping up during a capture once took
  a stray keystroke, made it a box, and saved it over the canvas.
- **Untitled canvases** live in `%APPDATA%/sketchbook/untitled`, named for when
  they started; the file goes once Ctrl+S names it. `Shutdown`, after the last
  autosave, asks for a name for one still untitled (`filedialog::Save`) unless
  it is empty (`ContentRects`); no name, and the file is removed -- which takes
  it off the recent list too, since that leaves out files that are gone. Not
  while autosave is off (a test run) or playing.
- **Facts about the user, not a canvas**, live in `%APPDATA%/sketchbook`:
  `recent.txt` (written the moment a canvas opens or saves; missing files left
  out) and `settings.txt` (fullscreen, and the Escape menu's `loopvalues`,
  `functionvalues`, `camera` and `microphone`, each written the
  moment it changes; and `window x y width height maximized`, written as the
  app closes -- maximized, the size before it is kept -- and put back at the
  start if that spot is still on a monitor. Neither window setting is touched
  by a capture or a size given on the command line).
- **The Escape menu is two columns** (`ui.cpp`, `Compute`): the canvas's things
  on the left, the rest on the right, the panel as tall as the taller; one
  column, left over right, where the window is narrower than the two.
- **Always-code** is a canvas record, `alwayscode 1`, written only when ticked and
  applied in `ReadCanvas` (so a new canvas, a load and an undo step all set it).
  It is a static flag on `CodeBlock` (`SetAlwaysCode`), read by `ReadsAsCode`,
  folded into the layout signature's flags at bit 6, and it makes `Injection`
  return nothing, so a box is neither drawn with nor sized for one. A launch
  with `--width`/`--height`, or a capture, ignores the fullscreen setting.
- **Fullscreen** is done by hand -- title bar off, window over the monitor -- since
  raylib's `ToggleBorderlessWindowed` also makes the window topmost, so alt-tab put
  other apps underneath it and clicks went to a window you could not see.
- **Picture paths** under the canvas's folder are written relative to it; others
  stay absolute; absolute paths in older canvases still load.
- **The log is filtered, not turned down**: raylib tests the level before the
  callback, and the callback is the only way shader errors are caught at all. A
  whitelist of this app's prefixes survives (`logging.h`: `CANVAS:`, `MEDIA:`,
  `BLOCKS:`, `GLEXT:`, `SPACE:`, `SHADER BOX:`, `VIZ:`); a new prefix must be
  added there to be heard. `log::Catch` captures raylib's compile errors into a
  string for the length of a compile. `--verbose` turns the filter off.
- **A press the menu acted on belongs to the menu**, including the press that
  closed it, or choosing a recent canvas would also click into the new canvas.

---

## Talking to Claude (`claude.*`, `json.*`, `secret.*`)

- **One request is a `claude::Call`**: a Messages API body posted with `stream`
  on a thread of its own, read as server-sent events and assembled block by block
  into the reply the API would have returned whole -- thinking (with its
  signature), text, tool calls (their arguments arrive as pieces of JSON text and
  are parsed at the block's end), citations -- plus the stop reason and usage. The
  drawing thread polls it (`TakeText`, `Thinking`, `Done`); nothing waits on the
  network. Destroying a call interrupts it and joins the thread.
- **The transport is WinHTTP** (`claude_win32.cpp`), synchronous on that thread.
  It is stopped from outside by closing the request handle (`Interrupt`), which
  makes the blocked read return; whoever closes it first nulls it under the
  `Abort` mutex so it is closed once. Not `curl`: a child process would have put
  the key on a command line. Receive timeout five minutes, since a reply thinking
  hard is quiet between pings.
- **Errors come back in words** (`ErrorWords`): a non-200 reply is one JSON object,
  not a stream; an `error` event can also arrive mid-stream.
- **Prompt caching is always on**, by the top-level `cache_control`.
- **Effort** is `output_config.effort`: low, medium, high, xhigh, max. Opus 5.5
  always thinks and defaults to medium. Changing effort mid-conversation keeps
  the cache on the models that support a per-message `output_config`.
- **The models and their prices** are a table in `claude.cpp` (`Models`), since a
  conversation's cost has to be worked out here; `Usage::Dollars` does it.
- **The key** is pasted from the clipboard (Escape menu), sealed with DPAPI
  (`secret_win32.cpp`, crypt32) and kept in `settings.txt` as hex under
  `apikey`; the menu shows only its last four characters.
- **A conversation** is `claude::Conversation` (`conversation.*`, raylib-free):
  its turns, each assistant turn's content blocks kept to be sent back exactly
  (thinking and signatures included), the call in flight, the context and the
  running cost. A failed or stopped reply is shown with its note and not sent
  back. Effort goes as `output_config.effort` only to models that take one
  (`Model::effort`; Haiku 4.5 does not). `max_tokens` is 32k, 64k at xhigh/max.
- **The window** is `ChatPanel` (`chat.*`). Each turn is laid out once in world
  units at `kEm` -- prose in MainRegular/MainBold, `$...$` and `$$...$$` measured
  with `tex::Render`, `code` and fences in Mono, list bullets as drawn dots (the
  roman face has no bullet) -- and again only when its text, the window's width,
  or its being still in flight changes. Drawing scales the layout by the zoom and
  typesets only the formulas in view, at the current size, from a bounded cache.
  While a reply streams, a formula whose closing `$` has not arrived is held back.
- **Wiring**: the panel is asked for the pointer before the grip and
  every other window, since it is drawn over them; `hover::SetCovered` makes
  `hover::Pointer()` nowhere for everything else while the pointer is on one, and
  the panel itself reads `hover::TopPointer()`. With the caret in one it takes
  the keys (`HandleKeys`) instead of `HandleTyping`. The wheel over one does not
  bring up the grid. Loading a canvas clears conversations (stopping each reply
  and joining its thread) and adopts the file's; an undo step leaves them be.
- **Saved as one line each**, `chat {...}`: the window (place, size, where its next
  box goes) and `Conversation::Save` -- model, effort, cost, context, the turns
  (each of yours with the message it starts at and the canvas snapshot taken when
  it was sent) and the API messages, pictures replaced by a note
  (`DropPictures`). Only in the file (`WriteCanvas` with `withView`). An undo
  snapshot has them **by reference**: a `chats` line, then `chatref id x y w h
  madeBelow` for each open window. Thrown away, a conversation is set aside
  (`ChatPanel::setAside_`, its reply stopped, the oldest of 20 dropped), and
  `ChatPanel::Restore` brings back exactly the ids a step names, setting the rest
  aside. A snapshot with no `chats` line leaves conversations alone: the canvas a
  rewind restores is written without them (`withChats` false), so rewinding never
  closes a conversation opened since. Ids are a counter, not saved; a canvas
  loaded from its file gives its conversations new ones and forgets what was set
  aside. Since snapshots cannot see them, `ChatPanel::TakeChanged`
  schedules the autosave: a message, a finished reply, a window moved or resized,
  a model or effort chosen, a rewind. `Load` closes off a conversation saved
  mid-tools by answering the owed calls as interrupted.
- **Rewind** (`Conversation::Rewind`) truncates the turns and the messages to just
  before one of your turns and hands back its words and canvas snapshot; the
  canvas goes back through `App::RestoreCanvas`, which pushes the current canvas
  onto the undo stack first. The offer is drawn with the bubbles and pressed on the
  next frame (`RewindOffer`).
- **Switching model** (`SetModel`) strips thinking blocks from earlier assistant
  messages, since they are signed by the model that wrote them; a reply left empty
  by that gets a placeholder. `Model::context` is what the context bar is a
  fraction of (1M; Haiku 4.5 200k).
- **Dev**: `--dev-chat menu|rewind:N|rewind-canvas:N|say:words|discard|undo`,
  comma-separated and in order, acts on the first conversation; `--save-to <file>` writes the canvas at the end of a capture,
  which otherwise saves nothing.
- **The system prompt is `prompt/system.md`** (`SKETCHBOOK_PROMPT_FILE`), read
  afresh for every message; `prompt.cpp` keeps a short fallback for when the file
  cannot be read, and the tool definitions, whose shapes the code answers to. The
  prompt states facts about the language -- the parts of each type and their
  order, which windows a function's type gets, the plot's vertical input -- so it
  has to change when they do. Check a claim before putting it there:
  `--describe` prints the canvas as Claude is shown it, compile errors included.
- **A multivector's values are shown by part name** (`e012 0.5`,
  `clifford::MemberNames`), and a colour's as `r g b`.
- **Claude's tools** (`prompt.*` defines them; `app_tools.cpp` carries them out):
  read_canvas, make_box, edit_box, replace_box, delete_box, set_value, look,
  read_builtin_vizes, and the server's web_search. A reply that stops for tools
  hands its calls out (`TakeToolCalls`); `App::ServeTools` runs each on the
  drawing thread and answers it (`Answer`); when a round is all answered the
  conversation sends the results and carries on by itself, at most
  `kMaxRounds` (40) rounds a message. `pause_turn` (a server search wanting
  another turn) just carries on. Stopping while tools are owed answers them all
  with an error, so the message list stays one the API accepts.
- **A change waits until it has settled**: making, editing or setting a value
  answers once the box has compiled and its values have been read back
  (`Settled`), so Claude sees its own errors and numbers. A box with the caret in
  it is refused. Each change is its own canvas undo step (`BeforeToolChange`
  commits Hamish's pending step and folds in anything nobody did;
  `AfterToolChange` marks this one as done by somebody).
- **Boxes have ids** (`CodeBlock::Id`, `b7`), from a counter, not saved; a box an
  undo step rebuilds is a new box.
- **Every message carries the canvas, as a diff** -- a text block before the
  words. `App::ViewCanvas` makes a `claude::CanvasView`: the algebra, each box
  described (`DescribeBox`: numbered lines, compile state and errors, values,
  functions) and a status (caret box and line, selection, the window pointed at).
  `Conversation::Context` decides what of it is sent: the whole first time, then
  only boxes whose description differs from the one in `seen_`, the ids deleted,
  the ids unchanged, and the status. **A box's description holds nothing that
  changes without the box changing** -- the caret went to the status for that --
  or every box would count as changed. A tool that reports a box (`Saw`) or the
  whole canvas (read_canvas, `SawAll`) updates `seen_`. Rewinding clears it, and
  so does loading (it is not saved): the next message sends everything again. On a
  100-line canvas a later message's copy went from ~4000 characters to ~200.
- **A look is of the window the pointer was on at Send** (`App::DwUnder`, every
  panel's `Rects` last-drawn first, nothing under a conversation), kept in the
  `ChatWindow` (`lookWorld`, `lookKind`) and named in the status; with none, look
  answers with an error telling Claude to ask. The tool takes no input.
- **A look draws the canvas twice in one frame** (`TakeLooks`, at the start of
  `Draw`): once unseen, with the camera framed on that window, with hover held and no chrome, conversations or
  wires (`DrawCanvas(true)`); it is read back (`rlReadScreenPixels`), cropped,
  shrunk to at most 1200 px, sent as a PNG -- then the real frame is drawn over
  it. One a frame, and never mid-glide. **Crop in whole pixels**: raylib's
  `ImageCrop` with a fractional edge copies one row more than it allocates, and
  that wrote off the end of the buffer -- an intermittent crash.
- **`--describe`** prints the canvas as Claude is shown it at the end of a capture.
- **Dev actions wait 60 frames** (`--converse`, `--dev-chat`), so they meet a canvas
  whose windows have grown, as a press of a button would. `--dev-chat` also takes
  `new` (a conversation, as the menu makes one) and `box:text` (a box, as typing
  makes one).
- **`--converse "..." [--effort level]`** opens a conversation on the canvas and
  says that in it: the whole loop with nobody at the keys. ` || ` splits it into
  messages, each said once the last reply is done and the camera has stopped;
  `box:text` makes a box between them, and `point:x,y` stands in for the pointer
  (screen pixels) when a look is tested, since the real one is Hamish's.
- **`--ask "..." [--model id] [--effort level]`** streams one answer to the
  terminal and prints its usage and cost -- the whole connection with no window.
  It takes the stored key, or `ANTHROPIC_API_KEY`.

## Key files

| file | what it holds |
| --- | --- |
| `main.cpp` | entry point, window setup, frame capture, the dev flags |
| `app.*` | the scene, focus and input routing, saving and loading, undo, sharing |
| `blocks.*` | the card: per-line rendering and editing, code and prose, its GPU side |
| `mathline.*` | one line of code → LaTeX, and what shape a function is |
| `mathprogram.*` | assembling a box into its shader; sharing; function vizes spliced in |
| `vizglsl.*` | a viz window turned into its programs (raylib-free) |
| `viz.*` | a viz on the GPU, a window's values on their way to it, which vizes there are |
| `vizes/` | the built-in vizes, as sketches |
| `types/` | a supported type: `Clifford.*`, `Color.*`, `Complex.*`, `RealFunction.*`, `RealViz.*` (number line), `RealFunctionViz.*` (plot), `examples.h` |
| `spacedw.*` | the space and spacetime windows |
| `colordw.*` | the colour window: picker, cube, cylinder |
| `shaderwindow.*`, `surfacedw.*`, `volumedw.*`, `turn.h` | pictures, surfaces, volumes (and which way a volume faces). A volume's middle is its function's `vec3` argument (`VolumePanel::PointOf`/`CentreOf`; `Kind::Point` with three components, a `uniform vec3`, starting at the origin), handed to the shader as `sbMid` and `sbHubZ`; the eye moves with it, so `Pan` (a left-drag: the pointer's pixels at the middle's depth, along the eye's right and up, the other way) leaves the edges where they are. A right-drag turns it by `turn::About(look × move, 0.008 per pixel)` before its turn, `look` the window's +z or, in VR, the cube's middle (worked out from its window, out by half its edge and 2 cm) to `Session::HeadOnScreen` (`VolumePanel::SetViewer`, each frame). An argument's value is set on its one literal whatever line the box is read at (`SetComponentValues`). A pan is measured from where it began (`panFrom_`, `panMoved_`), and the middle is read from the literal, not the variable: the variable's numbers are traced back from the GPU a frame late, and a pan stepped from them was dragged back and jumped about. The sphere's radius is 16% of the half-width (`kSphere`): three great circles in the variable's colour drawn by the window, filled by the viz -- `DrawVolumeInto`'s `marker` is `sbMarker` (0 hides it), `sbMarkerHit(o, d)` where a ray meets it, and the volume vizes return `sbColourOf(value(sbHub()))` there before marching, so the cloud never hides it. Lit while the window is pointed at (`Pointed`), the argument is in `lit_`, or a pan is on; not in VR yet (`DrawSolid` passes 0). `volpan:dx,dy` in `--dev-keys` pans the first one |
| `media.*`, `video.*` | pictures and video as windows; the ffmpeg pipe |
| `glslops.*` | the operator rewrite and the built-in overloads |
| `compiler.*` | reading a driver's log |
| `glext.*` | GL entry points raylib does not wrap: barriers, instanced draws, fences, multisampled targets |
| `selection.h` | the lasso, and the eight things every panel does with a selection |
| `dock.h` | where a window a box makes goes before anybody moves it |
| `hover.h`, `carry.h`, `windowname.h` | what the pointer is over; what a carried window follows; the name above a dw |
| `boxhelp.h` | the list of what a viz box (or a window's declaring box) can define, on its rim |
| `grid.*`, `resize.*`, `grip.h` | the dots and snapping; the resize grip and how a drag becomes a scale |
| `fontstore.*`, `text.*`, `tex/` | fonts, plain text, the TeX engine |
| `highlight.*` | Monokai colouring for a line of GLSL |
| `ui.*`, `recent.*`, `settings.*` | the Escape menu; recent canvases; fullscreen |
| `busy.*`, `logging.h` | the busy cursor; the log filter and `log::Catch` |
| `touch.*`, `touch_win32.*`, `viewport.*` | multi-touch; the pan/zoom camera, its limits `kMinZoom` 0.1 and `kMaxZoom` 8 (theme.h) |
| `wayback.h` | with nothing in the window, where the arrow to the nearest thing stands (raylib-free; `App::DrawWayBack`, from `ContentRects`, the list Home frames from) |
| `filedialog_win32.*`, `process.*` | open/save dialogs; running a child process |
| `claude.*`, `json.*`, `secret.*` | talking to the Claude API; JSON; keeping the key |
| `conversation.*`, `chat.*` | a conversation with Claude; its window |
| `prompt.*`, `app_tools.cpp` | what Claude is told and the tools it has; the tools carried out |
| `crash_win32.cpp` | where a crash happened, on stderr |
| `objfile.*` | reading a model a viz names |
| `smooth.*` | smoothing a recording's motions when it is edited (raylib-free) |
