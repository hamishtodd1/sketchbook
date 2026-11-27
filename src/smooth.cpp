#include "smooth.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>

namespace sb::smooth {
namespace {

// Still for this long, a motion is over: its end is kept where it was.
constexpr double kStill = 0.4;
// How long a value counts for, at most, against the ones around it: a frame is
// recorded only when something changed, so a pause is one value, not many.
constexpr double kLongest = 0.1;

// A number written in a line: where, and what.
struct Number {
  std::size_t from = 0, to = 0;   // [from, to) in the line
  double      value = 0.0;
  bool        point = false;      // written with a point or an exponent
  int         decimals = 0;
};

bool Word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'; }

// The numbers in a line, and the line with each one replaced by `#` -- two
// lines with the same shape differ only in their numbers. A minus is part of
// a number when it cannot be a subtraction: nothing it could subtract from
// stands before it.
std::vector<Number> Numbers(const std::string& line, std::string* shape) {
  std::vector<Number> out;
  if (shape != nullptr) shape->clear();
  std::size_t i = 0;
  while (i < line.size()) {
    const char  c = line[i];
    std::size_t j = i;
    const bool  before = i > 0 && (Word(line[i - 1]) || line[i - 1] == ')' || line[i - 1] == ']');
    if (c == '-' && !before && i + 1 < line.size() &&
        (std::isdigit(static_cast<unsigned char>(line[i + 1])) || line[i + 1] == '.')) {
      ++j;
    }
    const bool starts = !before && j < line.size() &&
                        (std::isdigit(static_cast<unsigned char>(line[j])) ||
                         (line[j] == '.' && j + 1 < line.size() &&
                          std::isdigit(static_cast<unsigned char>(line[j + 1]))));
    if (!starts) {
      if (shape != nullptr) shape->push_back(c);
      ++i;
      continue;
    }
    Number n;
    n.from = i;
    while (j < line.size() && std::isdigit(static_cast<unsigned char>(line[j]))) ++j;
    if (j < line.size() && line[j] == '.') {
      n.point = true;
      ++j;
      const std::size_t frac = j;
      while (j < line.size() && std::isdigit(static_cast<unsigned char>(line[j]))) ++j;
      n.decimals = static_cast<int>(j - frac);
    }
    if (j < line.size() && (line[j] == 'e' || line[j] == 'E')) {
      std::size_t k = j + 1;
      if (k < line.size() && (line[k] == '-' || line[k] == '+')) ++k;
      if (k < line.size() && std::isdigit(static_cast<unsigned char>(line[k]))) {
        while (k < line.size() && std::isdigit(static_cast<unsigned char>(line[k]))) ++k;
        j = k;
        n.point = true;
        n.decimals = -1;   // written as an exponent: written back the short way
      }
    }
    // Part of a name after all (`2d`, `3x`): not a number.
    if (j < line.size() && (std::isalpha(static_cast<unsigned char>(line[j])) || line[j] == '_')) {
      while (i < j) {
        if (shape != nullptr) shape->push_back(line[i]);
        ++i;
      }
      continue;
    }
    n.to = j;
    n.value = std::strtod(line.substr(i, j - i).c_str(), nullptr);
    out.push_back(n);
    if (shape != nullptr) shape->push_back('#');
    i = j;
  }
  return out;
}

}  // namespace

std::vector<std::string> ViewLines(const recording::View& view, float quarter[2][2][4]) {
  // Written with exponents, so every one counts as a measurement rather than
  // a count -- a pointer at exactly 0 is still a pointer.
  std::vector<std::string> lines(4);
  char buffer[512];
  if (view.zoom > 0.0f) {
    std::snprintf(buffer, sizeof(buffer), "c %.9e %.9e %.9e", static_cast<double>(view.centreX),
                  static_cast<double>(view.centreY), std::log(static_cast<double>(view.zoom)));
    lines[0] = buffer;
  } else {
    lines[0] = "c none";
  }
  if (std::abs(view.pointerX) < 1.0e8f) {
    std::snprintf(buffer, sizeof(buffer), "p %.9e %.9e", static_cast<double>(view.pointerX),
                  static_cast<double>(view.pointerY));
    lines[1] = buffer;
  } else {
    lines[1] = "p none";
  }
  for (int side = 0; side < 2; ++side) {
    const xr::Reach& reach = view.body.hands[side];
    std::string      line = "h " + std::to_string(reach.kind);
    const auto pose = [&](const xr::Pose& p, float* was) {
      // The same turn either way round: kept on the side of the last, so a
      // smoothing between them does not pass through nothing.
      float q[4] = {p.orientation[0], p.orientation[1], p.orientation[2], p.orientation[3]};
      if (q[0] * was[0] + q[1] * was[1] + q[2] * was[2] + q[3] * was[3] < 0.0f) {
        for (float& c : q) c = -c;
      }
      std::copy(q, q + 4, was);
      std::snprintf(buffer, sizeof(buffer), " %.7e %.7e %.7e %.7e %.7e %.7e %.7e",
                    static_cast<double>(p.position[0]), static_cast<double>(p.position[1]),
                    static_cast<double>(p.position[2]), static_cast<double>(q[0]),
                    static_cast<double>(q[1]), static_cast<double>(q[2]), static_cast<double>(q[3]));
      line += buffer;
    };
    if (reach.kind != 0) pose(reach.tip, quarter[side][0]);
    if (reach.kind == 1) pose(reach.middle, quarter[side][1]);
    if (reach.kind != 0) line += " " + std::to_string((reach.pinched ? 1 : 0) | (reach.side ? 2 : 0));
    lines[static_cast<std::size_t>(2 + side)] = line;
  }
  return lines;
}

void Smoother::Build(const recording::Recording& recording) {
  times_.clear();
  canvas_ = {};
  view_ = {};
  const int frames = recording.FrameCount();
  times_.reserve(static_cast<std::size_t>(frames));
  for (int i = 0; i < frames; ++i) times_.push_back(recording.FrameRecord(i).time);

  // One series: its lines as they go from frame to frame, the motions found
  // in them as they go.
  struct Walk {
    Series*                      series;
    std::vector<double>*         times;
    std::unordered_map<int, int> open;   // line -> its run

    void Close(int line) { open.erase(line); }
    void CloseFrom(int line) {
      for (auto it = open.begin(); it != open.end();) {
        it = it->first >= line ? open.erase(it) : std::next(it);
      }
    }
    void CloseStill(double now) {
      for (auto it = open.begin(); it != open.end();) {
        const Run& run = series->runs[static_cast<std::size_t>(it->second)];
        it = now - run.times.back() > kStill ? open.erase(it) : std::next(it);
      }
    }
    // Line `line` went from `before` to `after` at frame `frame`.
    void Changed(int line, int frame, const std::string& before, const std::string& after) {
      if (before == after) return;
      std::string         shapeBefore, shapeAfter;
      const std::vector<Number> was = Numbers(before, &shapeBefore);
      const std::vector<Number> now = Numbers(after, &shapeAfter);
      if (shapeBefore != shapeAfter || now.empty()) {
        Close(line);
        return;
      }
      const double t = (*times)[static_cast<std::size_t>(frame)];
      auto         found = open.find(line);
      if (found == open.end()) {
        // A motion begins: from what it was a moment before it moved.
        Run run;
        run.line = line;
        run.first = std::max(frame - 1, 0);
        const double gap = frame > 0 ? t - (*times)[static_cast<std::size_t>(frame - 1)] : 1.0 / 60.0;
        run.times.push_back(t - std::clamp(gap, 1e-3, 1.0 / 30.0));
        std::vector<double> values;
        for (const Number& n : was) values.push_back(n.value);
        run.values.push_back(std::move(values));
        run.smooth.assign(was.size(), 0);
        run.decimals.assign(was.size(), 0);
        for (std::size_t k = 0; k < was.size(); ++k) {
          run.smooth[k] = was[k].point ? 1 : 0;
          run.decimals[k] = was[k].decimals;
        }
        series->runs.push_back(std::move(run));
        found = open.emplace(line, static_cast<int>(series->runs.size()) - 1).first;
      }
      Run& run = series->runs[static_cast<std::size_t>(found->second)];
      std::vector<double> values;
      for (std::size_t k = 0; k < now.size(); ++k) {
        values.push_back(now[k].value);
        if (now[k].point) run.smooth[k] = 1;
        if (now[k].decimals < 0 || run.decimals[k] < 0) {
          run.decimals[k] = -1;
        } else {
          run.decimals[k] = std::max(run.decimals[k], now[k].decimals);
        }
      }
      run.times.push_back(t);
      run.values.push_back(std::move(values));
      run.last = frame;
    }
  };

  // The canvas: its lines, changed as the recording changed them.
  {
    Walk                     walk{&canvas_, &times_, {}};
    std::vector<std::string> lines = recording.CanvasAt(-1);
    for (int i = 0; i < frames; ++i) {
      const recording::Frame& frame = recording.FrameRecord(i);
      walk.CloseStill(frame.time);
      if (!frame.changed) continue;
      const recording::Change& change = frame.change;
      if (change.removed == static_cast<int>(change.added.size())) {
        for (int k = 0; k < change.removed; ++k) {
          const int line = change.from + k;
          if (line < 0 || line >= static_cast<int>(lines.size())) continue;
          walk.Changed(line, i, lines[static_cast<std::size_t>(line)],
                       change.added[static_cast<std::size_t>(k)]);
        }
      } else {
        // Lines came or went: those after them are other lines now.
        walk.CloseFrom(change.from);
      }
      recording::Apply(change, &lines);
    }
  }
  // The view, written out as lines.
  {
    Walk                     walk{&view_, &times_, {}};
    float                    quarter[2][2][4] = {};
    std::vector<std::string> was;
    for (int i = 0; i < frames; ++i) {
      const recording::Frame&  frame = recording.FrameRecord(i);
      std::vector<std::string> now = ViewLines(frame.view, quarter);
      walk.CloseStill(frame.time);
      for (std::size_t k = 0; k < now.size() && !was.empty(); ++k) {
        walk.Changed(static_cast<int>(k), i, was[k], now[k]);
      }
      was = std::move(now);
    }
  }
  Index(&canvas_);
  Index(&view_);
}

void Smoother::Index(Series* series) const {
  series->at.assign(times_.size(), {});
  for (std::size_t r = 0; r < series->runs.size(); ++r) {
    const Run& run = series->runs[r];
    for (int f = run.first; f <= run.last && f < static_cast<int>(times_.size()); ++f) {
      series->at[static_cast<std::size_t>(f)].push_back(static_cast<int>(r));
    }
  }
}

std::vector<double> Smoother::At(const Run& run, int frame, double sigma) const {
  const std::size_t n = run.times.size();
  // Where in the run this frame is: its own time, or for the first frame, the
  // moment before the motion.
  const double t = frame <= run.first ? run.times.front()
                                      : std::max(times_[static_cast<std::size_t>(frame)], run.times.front());
  // As recorded: the last value at or before then.
  const auto        after = std::upper_bound(run.times.begin(), run.times.end(), t + 1e-9);
  const std::size_t held = after == run.times.begin() ? 0 : static_cast<std::size_t>(after - run.times.begin()) - 1;
  std::vector<double> out = run.values[held];
  if (sigma < 1e-3 || n < 3) return out;

  // A Gaussian over the run, each value weighted by how long it lasted: only
  // the values within three of its widths count.
  const auto blurred = [&](double at, std::vector<double>* sum) {
    sum->assign(out.size(), 0.0);
    double            weight = 0.0;
    const std::size_t from = static_cast<std::size_t>(
        std::lower_bound(run.times.begin(), run.times.end(), at - 3.0 * sigma) - run.times.begin());
    for (std::size_t s = from; s < n && run.times[s] <= at + 3.0 * sigma; ++s) {
      const double d = run.times[s] - at;
      const double lasts = s + 1 < n ? std::clamp(run.times[s + 1] - run.times[s], 1e-3, kLongest) : 1.0 / 60.0;
      const double w = std::exp(-0.5 * d * d / (sigma * sigma)) * lasts;
      for (std::size_t k = 0; k < out.size(); ++k) (*sum)[k] += w * run.values[s][k];
      weight += w;
    }
    if (weight <= 0.0) {
      *sum = run.values[held];
      return;
    }
    for (double& v : *sum) v /= weight;
  };
  std::vector<double> here, start, end;
  blurred(t, &here);
  blurred(run.times.front(), &start);
  blurred(run.times.back(), &end);
  // **The same start and the same end**: what the blur moved them by is taken
  // back, more of the start's near the start and of the end's near the end.
  const double span = std::max(run.times.back() - run.times.front(), 1e-6);
  const double u = std::clamp((t - run.times.front()) / span, 0.0, 1.0);
  for (std::size_t k = 0; k < out.size(); ++k) {
    if (!run.smooth[k]) continue;
    out[k] = here[k] + (run.values.front()[k] - start[k]) * (1.0 - u) + (run.values.back()[k] - end[k]) * u;
  }
  return out;
}

std::vector<std::string> Smoother::Canvas(std::vector<std::string> lines, int frame, double sigma) const {
  if (sigma < 1e-3 || frame < 0 || frame >= static_cast<int>(canvas_.at.size())) return lines;
  for (int r : canvas_.at[static_cast<std::size_t>(frame)]) {
    const Run& run = canvas_.runs[static_cast<std::size_t>(r)];
    if (run.line < 0 || run.line >= static_cast<int>(lines.size())) continue;
    std::string&              line = lines[static_cast<std::size_t>(run.line)];
    const std::vector<Number> numbers = Numbers(line, nullptr);
    if (numbers.size() != run.smooth.size()) continue;
    const std::vector<double> values = At(run, frame, sigma);
    // Written back from the end, so the places before stay where they were.
    for (std::size_t k = numbers.size(); k-- > 0;) {
      if (!run.smooth[k]) continue;
      char written[64];
      if (run.decimals[k] < 0) {
        std::snprintf(written, sizeof(written), "%.6g", values[k]);
      } else {
        std::snprintf(written, sizeof(written), "%.*f", std::max(run.decimals[k], 1), values[k]);
      }
      line.replace(numbers[k].from, numbers[k].to - numbers[k].from, written);
    }
  }
  return lines;
}

recording::View Smoother::View(recording::View view, int frame, double sigma) const {
  if (sigma < 1e-3 || frame < 0 || frame >= static_cast<int>(view_.at.size())) return view;
  for (int r : view_.at[static_cast<std::size_t>(frame)]) {
    const Run&                run = view_.runs[static_cast<std::size_t>(r)];
    const std::vector<double> v = At(run, frame, sigma);
    if (run.line == 0 && v.size() == 3) {
      view.centreX = static_cast<float>(v[0]);
      view.centreY = static_cast<float>(v[1]);
      view.zoom = static_cast<float>(std::exp(v[2]));
    } else if (run.line == 1 && v.size() == 2) {
      view.pointerX = static_cast<float>(v[0]);
      view.pointerY = static_cast<float>(v[1]);
    } else if (run.line >= 2 && run.line <= 3) {
      xr::Reach& reach = view.body.hands[run.line - 2];
      // The kind, then a pose or two of seven, then the buttons.
      const auto pose = [&](std::size_t at, xr::Pose* p) {
        if (at + 7 > v.size()) return;
        for (int k = 0; k < 3; ++k) p->position[k] = static_cast<float>(v[at + static_cast<std::size_t>(k)]);
        double length = 0.0;
        for (int k = 0; k < 4; ++k) length += v[at + 3 + static_cast<std::size_t>(k)] * v[at + 3 + static_cast<std::size_t>(k)];
        length = std::sqrt(std::max(length, 1e-12));
        for (int k = 0; k < 4; ++k) {
          p->orientation[k] = static_cast<float>(v[at + 3 + static_cast<std::size_t>(k)] / length);
        }
      };
      if (reach.kind != 0) pose(1, &reach.tip);
      if (reach.kind == 1) pose(8, &reach.middle);
    }
  }
  return view;
}

}  // namespace sb::smooth
