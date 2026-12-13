# To do

Things decided on in outline and not yet built. Each goes once it is built (or
dropped); a decision about one goes in `DESIGN.md`.

## Declared windows (`DisplayWindow(...)`)

What a canvas's own window can say today: a name, flat or with depth, and its
background's two colours. Still to come:

- **Buttons**: named controls along the window's edge that a viz (or the box
  declaring the window) can read -- a toggle, a press, a choice of several.
  What a press reaches is open: a uniform every viz in the window reads, or a
  function in the declaring box.
- **Its own furnishings**, drawn by the window rather than by a value: Space's
  sky; a grid; axes; a unit circle. (Space's cuboid is said already: a last
  `true`.) Probably a `shape()` in the
  declaring box, drawn behind everything.
- **A cut**: a region other than the cuboid, and whether the window cuts by
  itself, as Space does (today a viz cuts, with `cutOutside(p)`).
- **The camera**: where it starts and how far it may go (Space's yaw, pitch and
  distance; a flat window's middle and zoom); orthographic with depth (the
  Surface's and the colour Cube's); turned as a ball (the Volume's) rather than
  orbited; looking at something other than the origin.
- **Controls**: which button pans, turns or zooms, and whether a drag on empty
  space does any of them.
- **Lighting**: the light's direction and colour, or none, in a window with
  depth; light in a flat one.
- **What it holds**: values (as now) or one function (as Plane, Surface and
  Volume do), with the function's argument as its middle.
- **What goes in by default**: today every value of a box with a viz for the
  window; perhaps only values named, or none until one is pulled in.
- **Merging with a built-in** of the same kind, and which algebra a box must be
  in to get one (Space and Spacetime are tied to theirs).
- **Two declarations of one name**: today the first box's wins, silently.

## Bootstrapping the built-in windows

Each built-in window described by a sketch, as its vizes already are -- a few
first, not the number line, which has too much behaviour of its own. Space and
Spacetime are the natural first: once a declared window can have furnishings
and a cut, they are declared windows with a sky.
