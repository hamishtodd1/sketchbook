// **Smoothing what the hands did**, after the fact.
//
// Every motion in a recording -- a knob dragged, a window carried, a volume's
// cloud panned or turned, the camera, the pointer, a controller's aim or a
// fingertip -- keeps its start and its end, and is smoothed in between by as
// much as the edit asks for at that moment. Not the head: that is where the
// one recording was, not something they did.
//
// A motion is a run of frames in which one line changes only in its numbers,
// ending once it has been still for a moment (`kStill`). The canvas's own lines
// are such lines; so is the view, written out as a few lines of its own. So one
// mechanism serves everything, and nothing in here knows what a knob is. Only a
// number written with a point (or an exponent) is smoothed: a whole number is a
// count, an index or a flag, and halfway between two of those is nothing.
//
// Raylib-free.
#pragma once

#include <string>
#include <vector>

#include "recording.h"

namespace sb::smooth {

class Smoother {
 public:
  // Finds every motion in `recording`. Once, when it is opened.
  void Build(const recording::Recording& recording);

  // The canvas at `frame`, as `lines` has it, with each motion it is in the
  // middle of smoothed by `sigma` seconds (a Gaussian's).
  std::vector<std::string> Canvas(std::vector<std::string> lines, int frame, double sigma) const;
  // The same for what is seen besides the canvas: the camera, the pointer, and
  // each hand's reach -- not the head.
  recording::View View(recording::View view, int frame, double sigma) const;

 private:
  struct Run {
    int                              line = 0;             // which line, while it lasts
    int                              first = 0, last = 0;  // the frames it covers
    std::vector<double>              times;                // when each value began
    std::vector<std::vector<double>> values;               // and the numbers in it
    std::vector<char>                smooth;               // which numbers are smoothed
    std::vector<int>                 decimals;             // ...and how they were written
  };
  struct Series {
    std::vector<Run>              runs;
    std::vector<std::vector<int>> at;   // per frame, the runs it is in
  };

  // The numbers of run `run` at frame `frame`, smoothed.
  std::vector<double> At(const Run& run, int frame, double sigma) const;
  void                Index(Series* series) const;

  std::vector<double> times_;
  Series              canvas_;
  Series              view_;
};

// The view as lines of numbers, the way the smoother sees it: the camera
// (centre, and the zoom's logarithm), the pointer, and each hand's reach.
// `quarter` keeps each turn on the same side as the last frame's.
std::vector<std::string> ViewLines(const recording::View& view, float quarter[2][2][4]);

}  // namespace sb::smooth
