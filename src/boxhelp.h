// **What a box can define, where it is asked**: pointing at the rim of a viz
// box, or of a box declaring a window, and holding still a moment, shows the
// functions it can define (vizglsl::VizHelp, vizglsl::WindowHelp) beside the
// pointer -- each its head, in code, and two sentences.
//
// Drawn the way a window's name is: the box offers it as it draws, and the app
// draws it after every window and the menu, so nothing drawn later covers it. A
// fixed size on screen, like all chrome; kept on screen. The menu's Camera and
// Microphone rows offer one too, saying what a click on them does.
#pragma once

#include <algorithm>
#include <string>
#include <vector>

#include "fontstore.h"
#include "raylib.h"
#include "text.h"
#include "theme.h"
#include "vizglsl.h"

namespace sb::boxhelp {

constexpr float  kEm = 13.0f;
constexpr float  kPad = 10.0f;
constexpr float  kWidth = 430.0f;   // what a sentence wraps to
constexpr double kDelay = 0.45;     // seconds held on the rim before it shows

struct Pending {
  const void*                    who = nullptr;   // compared only
  std::vector<vizglsl::Help>     help;
};

struct State {
  Pending     offered;
  const void* showing = nullptr;
  double      since = 0.0;
};

inline State& Slot() {
  static State state;
  return state;
}

// A box whose rim is pointed at says what it can define.
inline void Offer(const void* who, std::vector<vizglsl::Help> help) {
  Slot().offered = {who, std::move(help)};
}
// Something drawn over the canvas takes back what the boxes under it offered.
inline void Withdraw() { Slot().offered = {}; }

// A sentence's words, each knowing whether it is code (between backticks),
// laid out greedily to `width`: code in the code face and colour, the rest in
// the reading face, on one baseline.
struct Word {
  std::string text;
  bool        code = false;
  float       x = 0.0f;   // from the line's left
};
using Line = std::vector<Word>;

inline std::vector<Line> Lay(FontStore& fonts, const std::string& says, float width) {
  std::vector<Word> words;
  bool              code = false;
  std::string       at;
  const auto flush = [&] {
    if (!at.empty()) words.push_back({at, code});
    at.clear();
  };
  for (char c : says) {
    if (c == '`') {
      flush();
      code = !code;
    } else if (c == ' ') {
      flush();
      words.push_back({" ", code});
    } else {
      at += c;
    }
  }
  flush();
  const auto measure = [&](const Word& w) {
    return text::Measure(fonts, w.code ? Face::Mono : Face::MainRegular, w.text, kEm);
  };
  // Broken only at spaces: a bracket stays with the code it opens.
  std::vector<Line> lines(1);
  float             x = 0.0f;
  for (std::size_t i = 0; i < words.size();) {
    if (words[i].text == " ") {
      if (!lines.back().empty()) x += text::Measure(fonts, Face::MainRegular, " ", kEm);
      ++i;
      continue;
    }
    std::size_t end = i;
    float       wide = 0.0f;
    for (; end < words.size() && words[end].text != " "; ++end) wide += measure(words[end]);
    if (x + wide > width && !lines.back().empty()) {
      lines.emplace_back();
      x = 0.0f;
    }
    for (; i < end; ++i) {
      Word w = words[i];
      w.x = x;
      x += measure(w);
      lines.back().push_back(std::move(w));
    }
  }
  return lines;
}

// After every window; then forgotten until offered again.
inline void Draw(FontStore& fonts, Vector2 pointer) {
  State& state = Slot();
  Pending pending = std::move(state.offered);
  state.offered = {};
  if (pending.who == nullptr || pending.help.empty()) {
    state.showing = nullptr;
    return;
  }
  if (pending.who != state.showing) {
    state.showing = pending.who;
    state.since = GetTime();
  }
  if (GetTime() - state.since < kDelay) return;

  const float headLine = text::LineHeight(fonts, Face::Mono, kEm);
  const float line = std::max(text::LineHeight(fonts, Face::MainRegular, kEm), headLine);
  const float ascent =
      std::max(text::Ascent(fonts, Face::MainRegular, kEm), text::Ascent(fonts, Face::Mono, kEm));
  float wide = kWidth;
  struct Laid {
    std::string       head;
    std::vector<Line> says;
  };
  std::vector<Laid> laid;
  float             tall = kPad;
  for (const vizglsl::Help& entry : pending.help) {
    Laid l{entry.head, Lay(fonts, entry.says, kWidth)};
    wide = std::max(wide, text::Measure(fonts, Face::Mono, entry.head, kEm));
    tall += headLine + line * static_cast<float>(l.says.size()) + kPad * 0.8f;
    laid.push_back(std::move(l));
  }
  tall += kPad * 0.2f;
  const Rectangle card = [&] {
    const float w = wide + kPad * 2.0f;
    float       x = pointer.x + 18.0f;
    float       y = pointer.y + 18.0f;
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    if (x + w > sw - 4.0f) x = std::max(4.0f, pointer.x - 18.0f - w);
    if (y + tall > sh - 4.0f) y = std::max(4.0f, sh - 4.0f - tall);
    return Rectangle{x, y, w, tall};
  }();

  const float round = 6.0f / std::min(card.width, card.height);
  DrawRectangleRounded(card, round, 8, kChromeBg);
  DrawRectangleRoundedLinesEx(card, round, 8, 1.0f, Fade(kCodeFg, 0.25f));
  float y = card.y + kPad;
  for (const Laid& l : laid) {
    text::Draw(fonts, Face::Mono, l.head, {card.x + kPad, y + text::Ascent(fonts, Face::Mono, kEm)},
               kEm, kRimActive);
    y += headLine;
    for (const Line& said : l.says) {
      for (const Word& w : said) {
        text::Draw(fonts, w.code ? Face::Mono : Face::MainRegular, w.text,
                   {card.x + kPad + w.x, y + ascent}, kEm,
                   w.code ? kRimActive : Fade(kCodeFg, 0.9f));
      }
      y += line;
    }
    y += kPad * 0.8f;
  }
}

}  // namespace sb::boxhelp
