#include "mathprogram.h"

#include <algorithm>
#include <cstdint>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <string_view>
#include <unordered_map>

#include "glslops.h"
#include "mathline.h"
#include "types/Clifford.h"
#include "types/Color.h"
#include "types/Complex.h"
#include "types/RealFunction.h"
#include "types/examples.h"

namespace sb::mathprogram {

int Dimension(Space space) {
  switch (space) {
    case Space::R1: return 1;
    case Space::R2: return 2;
    case Space::C: return 2;
    case Space::R3: return 3;
    default: return 1;
  }
}

namespace {


// The same line with its leading type name taken off: `float c = a + b;`
// becomes `c = a + b;`. A box's variables are globals now, so the line that
// used to declare one only assigns to it.
std::string WithoutType(const std::string& raw, const std::string& type) {
  const std::size_t at = raw.find(type);
  if (at == std::string::npos) return raw;
  std::size_t after = at + type.size();
  while (after < raw.size() && (raw[after] == ' ' || raw[after] == '\t')) ++after;
  return raw.substr(0, at) + raw.substr(after);
}

// **A narrower value fits where a wider one is asked for.** `Even p = 1.0 + b;`
// makes a `ScalarBi` -- a scalar and a bivector -- and every grade of that is a
// grade an `Even` has, so there is nothing to decide and nothing to lose. GLSL
// will not do it by itself: it has no implicit conversion between structs and no
// constructor to overload, so the algebra writes a widening function per type
// and the declaration is what calls it.
//
// Only the right-hand side is touched, and only as far as its semicolon -- the
// first outside any bracket -- so a comment at the end of the line stays a
// comment, and a second statement on the line (`Even q = a * b; q.e += 1.;`)
// stays a statement of its own.
std::string Widened(const std::string& assignment, const std::string& type) {
  const std::size_t at = assignment.find('=');
  if (at == std::string::npos) return assignment;
  std::string rest = assignment.substr(at + 1);

  std::string trailing;
  if (const std::size_t comment = rest.find("//"); comment != std::string::npos) {
    trailing = " " + rest.substr(comment);
    rest = rest.substr(0, comment);
  }
  std::string after;
  {
    int depth = 0;
    for (std::size_t i = 0; i < rest.size(); ++i) {
      const char c = rest[i];
      if (c == '(' || c == '[') ++depth;
      if (c == ')' || c == ']') --depth;
      if (c == ';' && depth == 0) {
        after = rest.substr(i + 1);
        rest = rest.substr(0, i);
        break;
      }
    }
  }
  const std::size_t end = rest.find_last_not_of(" \t");
  if (end == std::string::npos) return assignment;
  const std::size_t begin = rest.find_first_not_of(" \t");
  return assignment.substr(0, at + 1) + " to" + type + "(" + rest.substr(begin, end + 1 - begin) +
         ");" + after + trailing;
}

// The number a variable is given, when it is given nothing but a number:
// `float a = 0.1;`, `a = -2.;`, `float a = 3.5f;`. False for anything that
// mentions something, which is a rule rather than a value.
// **A bool is a switch**: `bool b;`, which the app chooses, or `bool b = true;`
// (or false), and nothing more -- a bool worked out from something is not one
// anybody can flip. It reaches the shader through a uniform like a number does,
// so flipping it compiles nothing. The line reads as code, with a checkbox
// beside it.
bool BoolDeclaration(const std::string& raw, std::string* name, bool* typed, bool* value) {
  std::string code = raw.substr(0, raw.find("//"));
  const auto trim = [](std::string text) {
    const std::size_t a = text.find_first_not_of(" \t");
    const std::size_t b = text.find_last_not_of(" \t");
    return a == std::string::npos ? std::string() : text.substr(a, b + 1 - a);
  };
  code = trim(code);
  if (code.rfind("bool ", 0) != 0 || code.empty() || code.back() != ';') return false;
  code = trim(code.substr(5, code.size() - 6));
  const std::size_t equals = code.find('=');
  const std::string named = trim(code.substr(0, equals));
  if (named.empty() || !(std::isalpha(static_cast<unsigned char>(named[0])) || named[0] == '_')) {
    return false;
  }
  for (char c : named) {
    if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_')) return false;
  }
  *name = named;
  *typed = equals != std::string::npos;
  if (!*typed) return true;
  const std::string given = trim(code.substr(equals + 1));
  if (given != "true" && given != "false") return false;
  *value = given == "true";
  return true;
}

bool WrittenNumber(const std::string& raw, float* out) {
  const std::size_t at = raw.find('=');
  if (at == std::string::npos) return false;
  std::string rest = raw.substr(at + 1);
  if (const std::size_t comment = rest.find("//"); comment != std::string::npos) {
    rest = rest.substr(0, comment);
  }
  if (const std::size_t semi = rest.find(';'); semi != std::string::npos) {
    rest = rest.substr(0, semi);
  }
  const std::size_t begin = rest.find_first_not_of(" \t");
  if (begin == std::string::npos) return false;
  const std::size_t end = rest.find_last_not_of(" \t");
  std::string number = rest.substr(begin, end + 1 - begin);
  if (!number.empty() && (number.back() == 'f' || number.back() == 'F')) number.pop_back();
  if (number.empty()) return false;
  char*       stop = nullptr;
  const float value = std::strtof(number.c_str(), &stop);
  if (stop == nullptr || *stop != '\0') return false;
  *out = value;
  return true;
}

// The colour a variable is given, when it is given nothing but one:
// `Color c = Color(0.2, 0.5, 0.9);`, or the same with `vec3`. Three numbers and
// nothing else, since anything more is a rule rather than a value.
bool WrittenColor(const std::string& raw, float out[3]) {
  const std::size_t at = raw.find('=');
  if (at == std::string::npos) return false;
  std::string rest = raw.substr(at + 1);
  if (const std::size_t comment = rest.find("//"); comment != std::string::npos) {
    rest = rest.substr(0, comment);
  }
  if (const std::size_t semi = rest.find(';'); semi != std::string::npos) {
    rest = rest.substr(0, semi);
  }
  const std::size_t begin = rest.find_first_not_of(" \t");
  const std::size_t end = rest.find_last_not_of(" \t");
  if (begin == std::string::npos) return false;
  rest = rest.substr(begin, end + 1 - begin);
  std::size_t open = std::string::npos;
  for (const char* head : {"Color(", "vec3("}) {
    if (rest.compare(0, std::string(head).size(), head) == 0) open = std::string(head).size();
  }
  if (open == std::string::npos || rest.back() != ')') return false;
  const std::string inside = rest.substr(open, rest.size() - 1 - open);
  int         count = 0;
  std::size_t from = 0;
  while (from <= inside.size()) {
    std::size_t comma = inside.find(',', from);
    if (comma == std::string::npos) comma = inside.size();
    std::string number = inside.substr(from, comma - from);
    const std::size_t b = number.find_first_not_of(" \t");
    const std::size_t e = number.find_last_not_of(" \t");
    if (b == std::string::npos || count >= 3) return false;
    number = number.substr(b, e + 1 - b);
    if (number.back() == 'f' || number.back() == 'F') number.pop_back();
    char* stop = nullptr;
    out[count] = std::strtof(number.c_str(), &stop);
    if (stop == nullptr || *stop != '\0' || number.empty()) return false;
    ++count;
    from = comma + 1;
  }
  return count == 3;
}

// **A `const` is a promise that the number never changes**, and GLSL holds it
// to that: a const must be initialised by a constant expression, and only a
// constant can size an array. So a const's number stays a number in the
// shader, and has no knob -- changing it is editing the program.
bool IsConstDeclaration(const std::string& raw) {
  const std::size_t begin = raw.find_first_not_of(" \t");
  return begin != std::string::npos && raw.compare(begin, 6, "const ") == 0;
}

// The same widening for what a function returns: `return 1.0 + b;` out of a
// function that returns an `Even` makes a `ScalarBi`, and it fits. Every
// `return` on the line, since `if (c) return a; else return b;` is one line.
// The multivector type a line declares and gives a value to, which is what its
// value is widened to -- read from its first statement, so a second on the
// same line does not hide it. Empty if it declares none.
std::string WidensTo(const std::string& raw, const mathline::Line& line,
                     const clifford::Signature& signature) {
  mathline::Line first = line;
  int            depth = 0;
  for (std::size_t i = 0; i < raw.size(); ++i) {
    const char c = raw[i];
    if (c == '/' && i + 1 < raw.size() && raw[i + 1] == '/') break;
    if (c == '(' || c == '[') ++depth;
    if (c == ')' || c == ']') --depth;
    if (c == ';' && depth == 0) {
      if (raw.find_first_not_of(" \t", i + 1) != std::string::npos &&
          raw.compare(raw.find_first_not_of(" \t", i + 1), 2, "//") != 0) {
        first = mathline::Parse(raw.substr(0, i + 1), signature);
      }
      break;
    }
  }
  if (first.kind != mathline::Kind::Declaration || !first.hasInitialiser) return {};
  return mathline::IsMultivectorType(first.type, signature) ? first.type : std::string();
}

std::string WidenedReturns(std::string raw, const std::string& type) {
  std::string trailing;
  if (const std::size_t comment = raw.find("//"); comment != std::string::npos) {
    trailing = raw.substr(comment);
    raw = raw.substr(0, comment);
  }
  const auto wordChar = [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
  };
  std::size_t from = 0;
  for (std::size_t at = raw.find("return", from); at != std::string::npos;
       at = raw.find("return", from)) {
    const std::size_t after = at + 6;
    from = after;
    if ((at > 0 && wordChar(raw[at - 1])) || (after < raw.size() && wordChar(raw[after]))) {
      continue;
    }
    const std::size_t semi = raw.find(';', after);
    if (semi == std::string::npos) break;
    const std::size_t begin = raw.find_first_not_of(" \t", after);
    if (begin == std::string::npos || begin >= semi) continue;   // `return;`
    const std::size_t end = raw.find_last_not_of(" \t", semi - 1);
    const std::string widened =
        "return to" + type + "(" + raw.substr(begin, end + 1 - begin) + ")";
    raw = raw.substr(0, at) + widened + raw.substr(semi);
    from = at + widened.size();
  }
  return raw + trailing;
}

// Which space a type is. See the note beside `Space`: this one function is what
// decides which window a function is drawn in and how it is coloured.
Space SpaceOf(const std::string& type, const clifford::Signature& sig) {
  if (mathline::IsComplexType(type)) return Space::C;
  // A colour is three numbers, and a function of the plane giving one is a
  // picture exactly as one giving a vec3 is.
  if (mathline::IsColorType(type)) return Space::R3;
  if (type == "vec2") return Space::R2;
  if (type == "vec3") return Space::R3;
  if (mathline::GlslTypeName(type) == "float") return Space::R1;
  if (mathline::IsMultivectorType(type, sig)) return Space::Multi;
  return Space::None;
}

// How many numbers one value of a type takes. A real is one; a multivector is
// one per component, in the order its struct declares them.
int ComponentCount(const std::string& type, const clifford::Signature& sig) {
  if (mathline::IsMultivectorType(type, sig)) {
    return static_cast<int>(clifford::MemberNames(type, sig).size());
  }
  if (mathline::IsComplexType(type)) {
    return static_cast<int>(types::complexnum::MemberNames().size());
  }
  return Dimension(SpaceOf(type, sig));
}

// Which of a box's functions each window draws with which viz, as the box's
// shader dispatches them. `sbIndex` is a function's place in the box's list.
struct Drawn {
  std::string type;    // `RToR`
  std::string dw;      // `Plot`
  std::vector<std::size_t> which;
};

std::vector<Drawn> DrawnBy(const std::vector<Function>& fns, const Canvas& canvas) {
  std::vector<Drawn> out;
  for (std::size_t i = 0; i < fns.size(); ++i) {
    const std::string type = vizglsl::FunctionTypeOf(mathline::GlslTypeName(fns[i].inputType),
                                                     mathline::GlslTypeName(fns[i].outputType));
    for (const std::string& dw : vizglsl::FunctionWindows(type)) {
      if (canvas.functionVizes.count(type + "@" + dw) == 0) continue;
      auto found = std::find_if(out.begin(), out.end(), [&](const Drawn& d) {
        return d.type == type && d.dw == dw;
      });
      if (found == out.end()) {
        out.push_back({type, dw, {}});
        found = out.end() - 1;
      }
      found->which.push_back(i);
    }
  }
  return out;
}

// What a box draws its functions with, and any viz whose `example` a function
// it takes from another box was given as its body -- that box chose the body,
// but the body runs here.
std::vector<Drawn> Needed(const std::vector<Function>& fns, const Canvas& canvas,
                          const std::string& taken) {
  std::vector<Drawn> out = DrawnBy(fns, canvas);
  for (const auto& [key, viz] : canvas.functionVizes) {
    if (!viz.example) continue;
    const std::size_t at = key.find('@');
    const std::string type = key.substr(0, at);
    const std::string dw = key.substr(at + 1);
    if (taken.find(vizglsl::Spliced("example", type, dw)) == std::string::npos) continue;
    const bool there = std::any_of(out.begin(), out.end(), [&](const Drawn& d) {
      return d.type == type && d.dw == dw;
    });
    if (!there) out.push_back({type, dw, {}});
  }
  return out;
}

// What a box draws its functions with, as a key: a box whose vizes change has
// to be built again, exactly as one whose imports do.
std::string VizzesKey(const std::vector<Function>& fns, const Canvas& canvas,
                      const std::string& taken) {
  std::string key;
  for (const Drawn& drawn : Needed(fns, canvas, taken)) {
    const FunctionViz& viz = canvas.functionVizes.at(drawn.type + "@" + drawn.dw);
    key += drawn.type + "@" + drawn.dw + (viz.grab ? "+" : "") + ":" + viz.text + ";";
    for (const Literal& knob : viz.knobs) key += knob.uniform + ",";
  }
  return key;
}

// The vizes a box's functions are drawn with, compiled into its shader: for
// each, which function `value` is -- the one `sbIndex` names -- then the app's
// helpers, then the viz itself.
std::string VizzesSource(const std::vector<Function>& fns, const Canvas& canvas,
                         const std::string& taken) {
  const std::vector<Drawn> drawn = Needed(fns, canvas, taken);
  if (drawn.empty()) return {};
  std::string out;
  bool paintReal = false, paintColour = false, paintComplex = false;
  bool surface = false, volume = false;
  for (const Drawn& d : drawn) {
    std::string in, ret;
    vizglsl::FunctionType(d.type, &in, &ret);
    out += ret + " " + vizglsl::Spliced("value", d.type, d.dw) + "(" + in + " x) {\n";
    for (std::size_t i : d.which) {
      out += "  if (sbIndex == " + std::to_string(i) + ") return " + fns[i].name + "(x);\n";
    }
    out += "  return " + ((ret == "float")     ? std::string("0.0")
                          : (ret == "Complex") ? std::string("Complex(0.0, 0.0)")
                                               : ret + "(0.0)") +
           ";\n}\n";
    paintReal = paintReal || ret == "float";
    paintColour = paintColour || ret == "vec3";
    paintComplex = paintComplex || ret == "Complex";
    surface = surface || d.dw == "Surface";
    volume = volume || d.dw == "Volume";
  }
  out += vizglsl::FunctionHelpers(paintReal, paintColour, paintComplex, surface, volume);
  // `sbTint` is declared with the stand-ins (vizglsl::Stubs), ahead of this.
  for (const Drawn& d : drawn) out += canvas.functionVizes.at(d.type + "@" + d.dw).text;
  return out;
}

// And where each is chosen, in main: the window says which shape it is and
// which function, and the viz's `frag` says what the pixel is. A viz with
// `grab` also answers how near the pointer is, when that is what is asked.
std::string VizzesMain(const std::vector<Function>& fns, const Canvas& canvas) {
  const std::vector<Drawn> drawn = DrawnBy(fns, canvas);
  if (drawn.empty()) return {};
  std::string out;
  std::string grabs;
  for (const Drawn& d : drawn) {
    std::string pick;
    for (std::size_t i : d.which) {
      pick += "    " + std::string(pick.empty() ? "if" : "else if") + " (sbIndex == " +
              std::to_string(i) + ") sbC = " + vizglsl::Spliced("frag", d.type, d.dw) +
              "(sbHere);\n";
    }
    out += "  if (sbMode == 2 && sbShape == " + std::to_string(vizglsl::ShapeOf(d.dw)) + " && " +
           [&] {
             std::string any;
             for (std::size_t i : d.which) {
               any += (any.empty() ? "(" : " || ") + std::string("sbIndex == ") +
                      std::to_string(i);
             }
             return any + ")";
           }() +
           ") {\n"
           "    sbTint = fragColor;\n"
           "    vec2 sbHere = " + vizglsl::AtOf(d.dw) + ";\n"
           "    vec4 sbC = vec4(0.0);\n" +
           pick +
           "    if (sbC.a <= 0.0) discard;\n"
           "    finalColor = sbC;\n"
           "    return;\n"
           "  }\n";
    if (canvas.functionVizes.at(d.type + "@" + d.dw).grab) {
      for (std::size_t i : d.which) {
        grabs += "    if (sbShape == " + std::to_string(vizglsl::ShapeOf(d.dw)) +
                 " && sbIndex == " + std::to_string(i) + ") g = " +
                 vizglsl::Spliced("grab", d.type, d.dw) + "(sbAt);\n";
      }
    }
  }
  if (!grabs.empty()) {
    // How near the pointer is to the drawing of one function, in pixels, asked
    // once when a gesture begins and read back from the feed buffer.
    out = "  if (sbMode == 5) {\n"
          "    float g = 1.0e9;\n" +
          grabs +
          "    sbFnOut[0] = g;\n"
          "    finalColor = vec4(0.0);\n"
          "    return;\n"
          "  }\n" + out;
  }
  return out;
}

// Where each function in the box begins and ends. Reading the code is
// mathline's job, and this is the same question the box asks when it wants to
// know what a `return` is the answer of.
using Span = mathline::FunctionSpan;
using mathline::FindFunctions;
using mathline::SpanAt;

// The signature line with both type names as GLSL spells them. `RToR`
// is the one name that is ours: it says *which* arrow a function is, where GLSL
// only knows the thing returns a float.
std::string GlslSignature(const std::string& raw, const mathline::FunctionHead& head) {
  const std::string returned = mathline::GlslTypeName(head.returnType);
  const std::string taken = mathline::GlslTypeName(head.paramType);
  if (returned == head.returnType && taken == head.paramType) return raw;

  const std::size_t lead = raw.find_first_not_of(" \t");
  if (lead == std::string::npos) return raw;
  const std::size_t open = raw.find('(', lead);
  if (open == std::string::npos) return raw;
  const std::size_t close = raw.find(')', open);
  if (close == std::string::npos) return raw;
  return raw.substr(0, lead) + returned + " " + head.name + "(" + taken + " " + head.paramName +
         ")" + raw.substr(close + 1);
}

// Feeding a function: one sample per pixel, its answer written straight into a
// buffer. It returns before the body, exactly as drawing a function does --
// what a function does is in its definition, and the box's own lines have
// nothing to say about it.
std::string SampleDispatch(const std::vector<Function>& fns, const clifford::Signature& sig) {
  if (fns.empty()) return {};
  std::string out =
      "  if (sbMode == 3) {\n"
      "    finalColor = vec4(0.0);\n"
      "    int sbK = int(gl_FragCoord.x);\n"
      "    if (sbK >= sbFnCount) return;\n";
  for (std::size_t i = 0; i < fns.size(); ++i) {
    const Function&   fn = fns[i];
    const std::string in = mathline::GlslTypeName(fn.inputType);
    const std::string ret = mathline::GlslTypeName(fn.outputType);
    out += "    " + std::string(i == 0 ? "if" : "else if") + " (sbFnIndex == " +
           std::to_string(i) + ") {\n";
    if (fn.inStride > 1) {
      // Every component at once, the constructor GLSL gives a struct for free.
      out += "      " + in + " sbArg = " + in + "(";
      for (int k = 0; k < fn.inStride; ++k) {
        out += (k == 0 ? "" : ", ");
        out += "sbFnIn[sbK * " + std::to_string(fn.inStride) + " + " + std::to_string(k) + "]";
      }
      out += ");\n";
    } else {
      out += "      float sbArg = sbFnIn[sbK];\n";
    }
    out += "      " + ret + " sbAns = " + fn.name + "(sbArg);\n";
    if (fn.outStride > 1) {
      // A struct is taken apart by its members; a vector -- a colour is one --
      // by index, which is what it has instead.
      std::vector<std::string> members = clifford::MemberNames(fn.outputType, sig);
      if (members.empty() && mathline::IsComplexType(fn.outputType)) {
        members = types::complexnum::MemberNames();
      }
      for (int k = 0; k < fn.outStride; ++k) {
        const std::string part = members.empty()
                                     ? ("[" + std::to_string(k) + "]")
                                     : ("." + members[static_cast<std::size_t>(k)]);
        out += "      sbFnOut[sbK * " + std::to_string(fn.outStride) + " + " +
               std::to_string(k) + "] = sbAns" + part + ";\n";
      }
    } else {
      out += "      sbFnOut[sbK] = sbAns;\n";
    }
    out += "    }\n";
  }
  out += "    return;\n  }\n";
  return out;
}

// A sampler box: `Samples(float, 24);` and a body that lays samples down.
//
// The same shape as a viz's `shape`, and for the same reason -- a spread of
// points is geometry, and geometry belongs on the GPU. One invocation: these
// are short loops, and laying them down in parallel would only mean sorting
// them again afterwards.
std::string SamplerPrologue(const std::string& type, int count, int stride,
                            const clifford::Signature& sig,
                            const std::vector<std::string>& algebraTypes, int* lines) {
  std::string out =
      "#version 430\n"
      "layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;\n"
      "layout(std430, binding = 1) buffer SbSamples { uint sbSampleN; float sbSampleV[]; };\n";
  out += glslops::BuiltinOverloads();
  if (!algebraTypes.empty()) out += clifford::GlslPrologue(sig, algebraTypes);
  out += "const int sbCount = " + std::to_string(count) + ";\n";
  // A sampler is allowed to be random and a shader has none of its own, so one
  // is provided -- and the same integer always gives the same number, because a
  // canvas that spread itself differently every frame would be a canvas nobody
  // could point at anything on.
  out +=
      "float sbRand(int i) {\n"
      "  uint h = uint(i) * 747796405u + 2891336453u;\n"
      "  h = ((h >> ((h >> 28) + 4u)) ^ h) * 277803737u;\n"
      "  h = (h >> 22) ^ h;\n"
      "  return float(h) / 4294967296.0;\n"
      "}\n";
  // One way of laying a sample down, for the one type this box is about -- only
  // that one, because that is the only type the box has anything to say about.
  //
  // `pick` rather than `sample`, which is what it would have been called by the
  // rule the other two follow (`vertex`, `line`): GLSL keeps `sample` for
  // multisampling and will not have it as a name. `pick` says the same thing
  // and says it as a verb, which is what choosing a value is.
  out += "void pick(" + mathline::GlslTypeName(type) +
         " v) {\n"
         "  uint i = atomicAdd(sbSampleN, 1u);\n"
         "  if (i >= uint(sbCount)) return;\n";
  if (stride > 1) {
    const std::vector<std::string> members = clifford::MemberNames(type, sig);
    for (std::size_t k = 0; k < members.size(); ++k) {
      out += "  sbSampleV[i * " + std::to_string(stride) + "u + " + std::to_string(k) +
             "u] = v." + members[k] + ";\n";
    }
  } else {
    out += "  sbSampleV[i] = v;\n";
  }
  out += "}\nvoid main() {\n";
  *lines = static_cast<int>(std::count(out.begin(), out.end(), '\n'));
  return out;
}

std::string ShaderPrologue(const std::vector<Variable>& variables,
                           const clifford::Signature& sig,
                           const std::vector<std::string>& algebraTypes,
                           const std::string& imports, const std::string& functions,
                           const std::string& seed,
                           const std::vector<std::string>& functionNames,
                           const std::vector<Function>& defined, bool complex, bool colour,
                           const Canvas& canvas, const std::string& taken,
                           const std::string& traceGlobals, int* lines, int* functionsAt,
                           int* sharedAt) {
  // One shader, three modes. A box used to build three -- one to draw its
  // picture, one to report its values, one to draw its functions -- from the
  // same lines with different ends. They are the same shader with a uniform
  // saying which end to use, and building one instead of three is the only
  // thing that made a rebuild stutter.
  std::string out =
      "#version 430\n"
      "in vec2 sbVarying;\n"
      "in vec4 fragColor;\n"
      "out vec4 finalColor;\n"
      "uniform sampler2D texture0;\n"
      "uniform vec4 colDiffuse;\n"
      "uniform int sbMode;\n"       // 0 draw the picture, 1 report, 2 draw a function
      "uniform vec2 sbRange;\n"     // value at the left and right edges
      "uniform vec2 sbVertical;\n"  // value at the top and bottom edges
      "uniform int sbIndex;\n"      // which function
      "uniform int sbShape;\n"      // 0 a field on an axis, 1 a curve on a plot
      "uniform float sbThick;\n"    // half a curve's width, in value units
      "uniform vec3 sbOrbit;\n"     // a surface's eye: yaw, pitch, how far off
      // A volume's camera, handed over whole: the eye, and the rays through the
      // film's right edge, top edge and middle (vizglsl.cpp, sbVolumeCamera).
      "uniform vec3 sbCamAt;\n"
      "uniform vec3 sbCamRight;\n"
      "uniform vec3 sbCamUp;\n"
      "uniform vec3 sbCamAhead;\n"
      "uniform float sbHubZ;\n"     // a volume's cube's middle, how deep (its x and y are sbMid)
      "uniform float sbMarker;\n"   // the radius of the sphere marking that middle; 0 while hidden
      "uniform int sbSamples;\n"    // how many samples a path is joined through (kPathSamples)
      "uniform int sbSampleMarks;\n" // whether a path's samples are marked: 1 while pointed at
      "uniform float sbLift;\n"     // how far a surface is allowed to rise
      "uniform float sbPixel;\n"    // one pixel, in value units, when a grab is asked
      "uniform vec2 sbAt;\n"        // where the pointer is, when a grab is asked
      "layout(std430, binding = 0) buffer SbTrace { float sbTrace[]; };\n"
      // Seconds since this box was last compiled, for anything that moves by
      // itself. And the frame, which is what `randChanging` changes with.
      "uniform float time;\n"
      "uniform int sbFrameCount;\n"
      // Random numbers. A shader has no state that lasts between one call and the
      // next except a global, so that is what these keep: each call moves its
      // own state on, which is what lets `rand() + rand()` be two numbers rather
      // than one number twice. `rand` is seeded by the pixel and nothing else, so
      // it holds still; `randChanging` is seeded by the frame as well, so it is
      // new every frame. Two states, so asking for one never moves the other.
      "uint sbRandState;\n"
      "uint sbRandChangingState;\n"
      "uint sbHash(uint h) {\n"
      "  h = h * 747796405u + 2891336453u;\n"
      "  h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;\n"
      "  return (h >> 22u) ^ h;\n"
      "}\n"
      // The top 24 bits, so the answer is in [0, 1) -- all 32 would round up to
      // exactly 1 as a float often enough to matter.
      "float rand() {\n"
      "  sbRandState = sbHash(sbRandState);\n"
      "  return float(sbRandState >> 8u) / 16777216.0;\n"
      "}\n"
      "float randChanging() {\n"
      "  sbRandChangingState = sbHash(sbRandChangingState);\n"
      "  return float(sbRandChangingState >> 8u) / 16777216.0;\n"
      "}\n" + vizglsl::ExampleRandom();
  // Which function is running at its example input, if any, and how far each
  // loop's lines have got.
  out += traceGlobals;
  // Feeding a function: the spread of inputs goes in, the answers come out. Two
  // buffers rather than a pixel each, because an answer is a whole multivector
  // as readily as it is one number.
  if (!defined.empty()) {
    out +=
        "uniform int sbFnIndex;\n"
        "uniform int sbFnCount;\n"
        "layout(std430, binding = 3) readonly buffer SbFnIn { float sbFnIn[]; };\n"
        "layout(std430, binding = 4) buffer SbFnOut { float sbFnOut[]; };\n";
  }
  // A colour is a vec3 that means one, and the shader is told so only when the
  // box mentions one -- before anything that could.
  if (colour) out += types::color::GlslPrologue();
  // A free real reaches the shader through a uniform, which is what the knob on
  // its number line moves. Not one uniform per variable -- one per *literal assigned to* a variable.
  // The variable itself is an ordinary mutable local, so it can be assigned
  // over; what a knob moves is whichever literal governs the line being read.
  for (const Variable& variable : variables) {
    if (variable.kind != Kind::Real && variable.kind != Kind::Color &&
        variable.kind != Kind::Multivector && variable.kind != Kind::Bool &&
        variable.kind != Kind::Point) {
      continue;
    }
    for (const Literal& literal : variable.literals) {
      if (literal.array) {
        out += "uniform float " + literal.uniform + "[" +
               std::to_string(literal.components.size()) + "];\n";
        continue;
      }
      const bool space = variable.kind == Kind::Point && literal.components.size() == 3;
      out += std::string(variable.kind == Kind::Color || space ? "uniform vec3 "
                         : variable.kind == Kind::Point        ? "uniform vec2 "
                                                               : "uniform float ") +
             literal.uniform + ";\n";
    }
  }
  // The same operations under the same names for the types GLSL already has,
  // so that rewriting `a * b` into `gp(a, b)` is safe on ordinary scalar and
  // vector code and nothing has to know what type anything is.
  out += glslops::BuiltinOverloads();
  // The algebra, as named functions. The operators the user wrote are turned
  // into them before the body gets here.
  if (!algebraTypes.empty()) out += clifford::GlslPrologue(sig, algebraTypes);
  // The plane with a multiplication on it, written out only for a box that says
  // so. Its products answer to the names the operator rewrite produces, so
  // `z * w` in a box is `gp(z, w)` here.
  if (complex) out += types::complexnum::GlslPrologue();

  // **A box's variables are globals.** GLSL has nowhere to put a nested
  // function, so a function the user writes is hoisted above main -- and a
  // hoisted function cannot see a local. `h(x) = f(x) + a w(x)` is exactly what
  // this is for: a function whose shape a knob reshapes, which is the whole
  // reason a function is GLSL at all.
  for (const Variable& variable : variables) {
    if (variable.local) continue;   // it lives in its function, not up here
    if (variable.kind == Kind::Real) {
      out += "float " + variable.name + ";\n";
    } else if (variable.kind == Kind::Bool) {
      out += "bool " + variable.name + ";\n";
    } else if (variable.kind == Kind::Color) {
      out += "Color " + variable.name + ";\n";
    } else if (variable.kind == Kind::Multivector) {
      out += variable.type + " " + variable.name + ";\n";
    }
  }

  // The user's own functions, hoisted out of main because GLSL has nowhere else
  // to put them. One line per line of the box, so the block keeps the box's
  // shape even though most of its lines are blank. Where it starts is *reported*
  // rather than worked back out from the end: everything after it grows as the
  // language does, and a derived offset drifts silently.
  // What other boxes share and this one mentions, ahead of its own functions,
  // which may call it.
  *sharedAt = static_cast<int>(std::count(out.begin(), out.end(), '\n'));
  out += imports;
  *functionsAt = static_cast<int>(std::count(out.begin(), out.end(), '\n'));
  out += functions;
  // How each of its functions is drawn: the vizes of their types.
  out += VizzesSource(defined, canvas, taken);
  out +=
      "void main() {\n"
      // Seeded by the pixel, so neighbouring pixels differ. Not when reporting:
      // there every pixel of the target runs the same body for a different value,
      // and they have to agree on what that body's random numbers were.
      "  uint sbSeed = (sbMode == 1) ? 1u : sbHash(uint(gl_FragCoord.x) + 7919u * uint(gl_FragCoord.y));\n"
      "  sbRandState = sbHash(sbSeed ^ 0x9e3779b9u);\n"
      "  sbRandChangingState = sbHash(sbSeed ^ sbHash(uint(sbFrameCount) + 1u));\n";
  // What a drawing is made from: the value every variable was *given*, before
  // the body has had a chance to assign over it. Every way of drawing a function
  // returns before the body, so this is what they all have to go on -- and it
  // is the right thing to go on, since what a knob moves is exactly one of
  // these literals. It comes first, before any of them: it used to sit below
  // the picture, the surface and the volume, which had been added above it, so
  // those three drew with every variable at nought and their knobs did nothing.
  out += seed;
  // Every drawing of a function is drawn from the definitions alone, so it
  // comes before the body and returns -- which is what keeps a field or a curve
  // from making every pixel pay for the whole box.
  out += VizzesMain(defined, canvas);
  *lines = static_cast<int>(std::count(out.begin(), out.end(), '\n'));
  return out;
}

// Ours rather than raylib's, so the texture coordinate arrives under a private
// name and the fragment half can choose between it and the probe point.
const char* const kVertexShader =
    "#version 430\n"
    "in vec3 vertexPosition;\n"
    "in vec2 vertexTexCoord;\n"
    "in vec4 vertexColor;\n"
    "uniform mat4 mvp;\n"
    "out vec2 sbVarying;\n"
    "out vec4 fragColor;\n"
    "void main() {\n"
    "  sbVarying = vertexTexCoord;\n"
    "  fragColor = vertexColor;\n"
    "  gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
    "}\n";

// --- where a capture can go ---------------------------------------------------
//
// The trace rides on the ends of the box's own lines, and a line is not always
// the end of a statement: after `if (c)` or `for (...)` a capture would become
// the body, and between a `}` and an `else` it would part them. So each line is
// asked what it ends, and a capture goes only where a statement is finished.
struct LineShape {
  std::string code;              // without its comments, trimmed
  int         depthBefore = 0;   // braces open as the line starts
  int         depthLow = 0;      // the fewest open anywhere on it
};

std::vector<std::string> SplitLines(const std::string& text, int count) {
  std::vector<std::string> out;
  std::size_t              from = 0;
  while (from < text.size()) {
    const std::size_t end = text.find('\n', from);
    out.push_back(text.substr(from, (end == std::string::npos ? text.size() : end) - from));
    if (end == std::string::npos) break;
    from = end + 1;
  }
  if (static_cast<int>(out.size()) < count) out.resize(static_cast<std::size_t>(count));
  return out;
}

std::vector<LineShape> ShapesOf(const std::vector<std::string>& lines) {
  std::vector<LineShape> out(lines.size());
  bool block = false;   // inside a /* comment */
  int  depth = 0;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::string& raw = lines[i];
    std::string        code;
    for (std::size_t k = 0; k < raw.size(); ++k) {
      if (block) {
        if (raw.compare(k, 2, "*/") == 0) { block = false; ++k; }
        continue;
      }
      if (raw.compare(k, 2, "//") == 0) break;
      if (raw.compare(k, 2, "/*") == 0) { block = true; ++k; continue; }
      code += raw[k];
    }
    const std::size_t first = code.find_first_not_of(" \t\r");
    const std::size_t last = code.find_last_not_of(" \t\r");
    out[i].code = first == std::string::npos ? std::string() : code.substr(first, last - first + 1);
    out[i].depthBefore = depth;
    int low = depth;
    for (const char c : out[i].code) {
      if (c == '{') ++depth;
      if (c == '}') low = std::min(low, --depth);
    }
    out[i].depthLow = low;
  }
  return out;
}

bool StartsWithWord(const std::string& code, const char* word) {
  const std::size_t n = std::strlen(word);
  if (code.compare(0, n, word) != 0) return false;
  return code.size() == n ||
         (std::isalnum(static_cast<unsigned char>(code[n])) == 0 && code[n] != '_');
}

// Where, among lines first..last, a capture may follow a line (`after`) or, on a
// `return`, come before it (`before`).
struct Spots {
  std::vector<char> after, before;
};

Spots SpotsIn(const std::vector<LineShape>& shapes, int first, int last) {
  Spots spots;
  spots.after.assign(shapes.size(), 0);
  spots.before.assign(shapes.size(), 0);
  const auto finished = [](char c) { return c == ';' || c == '{' || c == '}'; };
  char open = ';';   // the start of a region is between statements
  for (int k = first; k <= last; ++k) {
    const std::string& code = shapes[static_cast<std::size_t>(k)].code;
    const bool         between = finished(open);
    if (!code.empty()) open = code.back();
    std::string next;
    for (int j = k + 1; j <= last; ++j) {
      if (!shapes[static_cast<std::size_t>(j)].code.empty()) {
        next = shapes[static_cast<std::size_t>(j)].code;
        break;
      }
    }
    // `} else` and `} while (...)` are one statement across the break.
    const bool joined = StartsWithWord(next, "else") ||
                        (open == '}' && StartsWithWord(next, "while"));
    spots.after[static_cast<std::size_t>(k)] = finished(open) && !joined;
    spots.before[static_cast<std::size_t>(k)] = between && StartsWithWord(code, "return");
  }
  return spots;
}

// Where a `//` comment starts on a line, or npos.
std::size_t CommentAt(const std::string& line) {
  bool block = false;
  for (std::size_t k = 0; k + 1 < line.size(); ++k) {
    if (block) {
      if (line.compare(k, 2, "*/") == 0) { block = false; ++k; }
      continue;
    }
    if (line.compare(k, 2, "/*") == 0) { block = true; ++k; continue; }
    if (line.compare(k, 2, "//") == 0) return k;
  }
  return std::string::npos;
}

// Renames the first whole-word `from` in `line`.
bool RenameFirst(std::string* line, const std::string& from, const std::string& to) {
  const auto word = [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
  };
  for (std::size_t at = line->find(from); at != std::string::npos; at = line->find(from, at + 1)) {
    const std::size_t after = at + from.size();
    if ((at == 0 || !word((*line)[at - 1])) && (after >= line->size() || !word((*line)[after]))) {
      line->replace(at, from.size(), to);
      return true;
    }
  }
  return false;
}

// Whether a line can leave its block early: `break`, `continue`, `return` or
// `discard`, as a word.
bool Jumps(const std::string& code) {
  const auto word = [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
  };
  for (const std::string jump : {"break", "continue", "return", "discard"}) {
    for (std::size_t at = code.find(jump); at != std::string::npos;
         at = code.find(jump, at + 1)) {
      const std::size_t after = at + jump.size();
      if ((at == 0 || !word(code[at - 1])) && (after >= code.size() || !word(code[after]))) {
        return true;
      }
    }
  }
  return false;
}

// Whether a line of code could change `name`: an assignment to it or to a part
// of it (`=`, `+=`, ..., `p.x =`, `a[i] =`), or `++` or `--` either side.
bool Writes(const std::string& line, const std::string& name) {
  const auto word = [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
  };
  const std::string code = line.substr(0, CommentAt(line));
  for (std::size_t at = code.find(name); at != std::string::npos; at = code.find(name, at + 1)) {
    std::size_t after = at + name.size();
    if (at > 0 && (word(code[at - 1]) || code[at - 1] == '.')) continue;
    if (after < code.size() && word(code[after])) continue;
    std::size_t before = at;
    while (before > 0 && code[before - 1] == ' ') --before;
    if (before >= 2 && (code.compare(before - 2, 2, "++") == 0 || code.compare(before - 2, 2, "--") == 0)) {
      return true;
    }
    // Past any parts of it: `.e12`, `[i]`.
    for (;;) {
      while (after < code.size() && code[after] == ' ') ++after;
      if (after < code.size() && code[after] == '.') {
        ++after;
        while (after < code.size() && word(code[after])) ++after;
      } else if (after < code.size() && code[after] == '[') {
        const std::size_t close = code.find(']', after);
        if (close == std::string::npos) break;
        after = close + 1;
      } else {
        break;
      }
    }
    const std::string rest = code.substr(after, 3);
    if (rest.rfind("++", 0) == 0 || rest.rfind("--", 0) == 0) return true;
    if (!rest.empty() && rest[0] == '=' && (rest.size() < 2 || rest[1] != '=')) return true;
    if (rest.size() >= 2 && rest[1] == '=' && std::strchr("+-*/%&|^", rest[0]) != nullptr) return true;
    if (rest == "<<=" || rest == ">>=") return true;
  }
  return false;
}

// The last line of the statement that starts on line `k`.
int StatementEnd(const std::vector<LineShape>& shapes, int k, int last) {
  const auto nextCode = [&](int from) {
    for (int j = from; j <= last; ++j) {
      if (!shapes[static_cast<std::size_t>(j)].code.empty()) return j;
    }
    return last;
  };
  const auto closes = [&](int from, int depth) {
    for (int j = from; j <= last; ++j) {
      if (shapes[static_cast<std::size_t>(j)].depthLow <= depth) return j;
    }
    return last;
  };
  k = nextCode(k);
  const LineShape& shape = shapes[static_cast<std::size_t>(k)];
  const std::string& code = shape.code;
  int end = k;
  if (!code.empty() && code.back() == ')' &&
      (StartsWithWord(code, "for") || StartsWithWord(code, "while") ||
       StartsWithWord(code, "if") || StartsWithWord(code, "else"))) {
    // A header whose body is the next statement.
    end = StatementEnd(shapes, k + 1, last);
  } else if (code == "else" ) {
    end = StatementEnd(shapes, k + 1, last);
  } else {
    int depth = shape.depthBefore;
    for (const char c : code) depth += (c == '{') - (c == '}');
    if (depth > shape.depthBefore) {
      end = closes(k + 1, shape.depthBefore);
    } else if (!code.empty() && code.back() != ';' && code.back() != '}') {
      // A statement carried over several lines.
      for (end = k + 1; end < last; ++end) {
        const std::string& more = shapes[static_cast<std::size_t>(end)].code;
        if (!more.empty() && more.back() == ';') break;
      }
    }
  }
  // An `if`'s statement goes on through its `else`.
  if (StartsWithWord(code, "if") || StartsWithWord(code, "else")) {
    const std::string& tail = shapes[static_cast<std::size_t>(end)].code;
    if (tail.size() > 1 && tail.back() == '{' && tail.find("else") != std::string::npos) {
      end = closes(end + 1, shapes[static_cast<std::size_t>(end)].depthLow);
    }
    const int after = nextCode(end + 1);
    if (after > end && StartsWithWord(shapes[static_cast<std::size_t>(after)].code, "else")) {
      end = StatementEnd(shapes, after, last);
    }
  }
  return std::min(end, last);
}

// Which of lines first..last run once per pass of a loop -- where a capture
// following them is still inside it. A loop's last line is not: what follows
// its closing brace, or its one statement, runs after it.
std::vector<char> LoopLines(const std::vector<LineShape>& shapes, int first, int last) {
  std::vector<char> in(shapes.size(), 0);
  for (int h = first; h <= last; ++h) {
    const std::string& code = shapes[static_cast<std::size_t>(h)].code;
    if (!StartsWithWord(code, "for") && !StartsWithWord(code, "while")) continue;
    // `} while (c);` closes a `do`, and is not a loop of its own.
    if (!code.empty() && code.back() == ';' && code.find('{') == std::string::npos &&
        StartsWithWord(code, "while")) {
      continue;
    }
    const int end = StatementEnd(shapes, h, last);
    if (end == h) continue;
    if (code.back() == '{') in[static_cast<std::size_t>(h)] = 1;
    for (int k = h + 1; k < end; ++k) in[static_cast<std::size_t>(k)] = 1;
  }
  return in;
}

// A declaration's last line in scope: the line before the one whose brace
// closes the block it is in.
int ScopeEnd(const std::vector<LineShape>& shapes, int declared, int last) {
  const int depth = shapes[static_cast<std::size_t>(declared)].depthBefore;
  for (int j = declared + 1; j <= last; ++j) {
    if (shapes[static_cast<std::size_t>(j)].depthLow < depth) return j - 1;
  }
  return last;
}

std::string ProbeEpilogue(const std::vector<std::string>& probed,
                          const std::vector<Function>& defined,
                          const clifford::Signature& sig, const std::string& traced) {
  // Feeding a function comes *after* the body, unlike drawing one. It runs once
  // per change over a couple of hundred fragments rather than per pixel per
  // frame, so it can afford to be exact -- which means a function may read
  // anything the box computed, not only what its variables were declared with.
  std::string out = SampleDispatch(defined, sig);
  out += "  if (sbMode != 1) return;\n";
  // Each function's traced copy, run once at its example input.
  if (!traced.empty()) out += "  if (int(gl_FragCoord.x) == 0) {" + traced + " }\n";
  out += "  float sbValue = 0.0;\n  int sbWhich = int(gl_FragCoord.x);\n";
  for (std::size_t i = 0; i < probed.size(); ++i) {
    out += "  if (sbWhich == " + std::to_string(i) + ") sbValue = " + probed[i] + ";\n";
  }
  // Exact, not scaled: the four bytes of the pixel are the four bytes of the
  // float, so nothing is lost on the way back.
  out +=
      "  uint sbBits = floatBitsToUint(sbValue);\n"
      "  finalColor = vec4(float((sbBits >> 24) & 255u), float((sbBits >> 16) & 255u),\n"
      "                    float((sbBits >> 8) & 255u), float(sbBits & 255u)) / 255.0;\n"
      "}\n";
  return out;
}

// Every identifier in a piece of source, once each, in the order they first
// appear. Keywords and GLSL's own names come along too; nothing is shared under
// those, so asking about them costs a lookup and finds nothing.
std::vector<std::string> Identifiers(const std::string& source) {
  std::vector<std::string> out;
  std::size_t              at = 0;
  while (at < source.size()) {
    const unsigned char c = static_cast<unsigned char>(source[at]);
    if (std::isalpha(c) == 0 && c != '_') {
      // A number's digits and a member after a dot are not names of anything
      // shared: `1.5e3` is not `e3`, and `p.x` is not `x`.
      if (std::isdigit(c) != 0 || c == '.') {
        ++at;
        while (at < source.size() &&
               (std::isalnum(static_cast<unsigned char>(source[at])) != 0 ||
                source[at] == '_' || source[at] == '.')) {
          ++at;
        }
        continue;
      }
      ++at;
      continue;
    }
    const std::size_t begin = at;
    while (at < source.size() && (std::isalnum(static_cast<unsigned char>(source[at])) != 0 ||
                                  source[at] == '_')) {
      ++at;
    }
    std::string word = source.substr(begin, at - begin);
    if (std::find(out.begin(), out.end(), word) == out.end()) out.push_back(std::move(word));
  }
  return out;
}

// What a box takes from the canvas: the shared things it mentions, and the
// shared things *those* mention, since a function from another box may call a
// third box's function or read its knob. A name the box defines itself is its
// own and is never taken.
struct Taken {
  std::vector<const SharedValue*>    values;
  std::vector<const SharedFunction*> functions;
};

Taken Take(const Canvas& canvas, const std::vector<std::string>& wanted, const Program* self,
           const std::vector<std::string>& defined) {
  Taken                    taken;
  std::vector<std::string> queue = wanted;
  std::vector<std::string> seen;
  for (std::size_t i = 0; i < queue.size(); ++i) {
    const std::string name = queue[i];
    if (std::find(seen.begin(), seen.end(), name) != seen.end()) continue;
    seen.push_back(name);
    if (std::find(defined.begin(), defined.end(), name) != defined.end()) continue;
    bool found = false;
    for (const SharedValue& value : canvas.values) {
      if (value.name != name || value.home == self) continue;
      taken.values.push_back(&value);
      for (std::string& more : Identifiers(value.init)) queue.push_back(std::move(more));
      found = true;
      break;
    }
    if (found) continue;
    // Every function of the name: one can be overloaded, `emit(p, n)` beside
    // `emit(p, n, uv)`.
    for (const SharedFunction& fn : canvas.functions) {
      if (fn.name != name || fn.home == self) continue;
      taken.functions.push_back(&fn);
      for (std::string& more : Identifiers(fn.text)) queue.push_back(std::move(more));
    }
  }
  return taken;
}

// Everything about what was taken that the shader depends on, as one string.
// The names this box mentions that another box defines without sharing.
std::vector<std::string> DerivedElsewhere(const Canvas& canvas,
                                          const std::vector<std::string>& wanted,
                                          const Program* self) {
  std::vector<std::string> out;
  for (const auto& [name, home] : canvas.unshared) {
    if (home == self) continue;
    if (std::find(wanted.begin(), wanted.end(), name) == wanted.end()) continue;
    if (std::find(out.begin(), out.end(), name) == out.end()) out.push_back(name);
  }
  return out;
}

std::string KeyOf(const Canvas& canvas, const Taken& taken,
                  const std::vector<std::string>& defined, bool saysAlgebra,
                  const std::vector<std::string>& derivedElsewhere) {
  std::string key = std::to_string(canvas.signature.p) + "," +
                    std::to_string(canvas.signature.q) + "," +
                    std::to_string(canvas.signature.r) + ";";
  if (saysAlgebra && canvas.algebraClash) key += "clash;";
  for (const std::string& name : defined) {
    if (std::find(canvas.duplicated.begin(), canvas.duplicated.end(), name) !=
        canvas.duplicated.end()) {
      key += "twice:" + name + ";";
    }
  }
  for (const std::string& name : derivedElsewhere) {
    const bool circular =
        std::find(canvas.circular.begin(), canvas.circular.end(), name) != canvas.circular.end();
    key += (circular ? "circular:" : "derived:") + name + ";";
  }
  for (const SharedValue* value : taken.values) {
    key += "v:" + value->name + "|" + value->type + "|" + value->init + "|" + value->uniform +
           "|" + std::to_string(value->width) + ";";
  }
  for (const SharedFunction* fn : taken.functions) {
    key += "f:" + fn->declaration + "|" + fn->text + "|";
    for (const std::string& uniform : fn->uniforms) key += uniform + ",";
    key += ";";
  }
  return key;
}

bool SameAlgebra(const clifford::Signature& a, const clifford::Signature& b) {
  return a.p == b.p && a.q == b.q && a.r == b.r;
}

// Never repeats, across every box, so a (box, version) pair names one state of
// what that box offered even if a box is freed and another made in its place.
unsigned long NextSharedVersion() {
  static unsigned long next = 0;
  return ++next;
}

}  // namespace

Program::Program() {
  static int next = 0;
  id_ = ++next;
}

Canvas Gather(const std::vector<const Program*>& programs) {
  Canvas canvas;
  bool   said = false;
  for (const Program* program : programs) {
    if (!program->saysAlgebra()) continue;
    if (!said) {
      canvas.signature = program->saidAlgebra();
      said = true;
    } else if (!SameAlgebra(canvas.signature, program->saidAlgebra())) {
      canvas.algebraClash = true;
    }
  }

  std::unordered_map<std::string, const Program*> owner;
  for (const Program* program : programs) {
    for (const std::string& name : program->definedNames()) {
      const auto [at, fresh] = owner.emplace(name, program);
      if (!fresh && at->second != program &&
          std::find(canvas.duplicated.begin(), canvas.duplicated.end(), name) ==
              canvas.duplicated.end()) {
        canvas.duplicated.push_back(name);
      }
    }
  }

  for (const Program* program : programs) {
    const auto colour = [&](const std::string& name) {
      if (std::find(canvas.colourOrder.begin(), canvas.colourOrder.end(), name) ==
          canvas.colourOrder.end()) {
        canvas.colourOrder.push_back(name);
      }
    };
    for (const Variable& variable : program->variables()) colour(variable.name);
    for (const SharedFunction& fn : program->sharedFunctions()) colour(fn.name);
  }

  std::map<std::string, int> examples;
  for (const Program* program : programs) {
    if (!program->writesExample()) continue;
    const std::string& viz = program->vizType();
    ++examples[viz.substr(0, viz.find('@'))];
  }
  for (const auto& [type, count] : examples) {
    if (count > 1) canvas.exampleTwice.push_back(type);
  }

  for (const Program* program : programs) {
    for (const std::string& name : program->definedNames()) {
      bool shared = false;
      for (const SharedFunction& fn : program->sharedFunctions()) shared = shared || fn.name == name;
      for (const SharedValue& value : program->sharedValues()) shared = shared || value.name == name;
      if (!shared) canvas.unshared.emplace_back(name, program);
    }
    for (const SharedFunction& fn : program->sharedFunctions()) {
      canvas.functions.push_back(fn);
      for (const std::string& uniform : fn.uniforms) canvas.uniformHome[uniform] = program;
    }
    for (const SharedValue& value : program->sharedValues()) {
      canvas.values.push_back(value);
      if (!value.uniform.empty()) canvas.uniformHome[value.uniform] = program;
    }
  }

  // **A definition leaning on another box's** stands only if that one does:
  // shared, and not -- through any chain of boxes -- given in terms of itself.
  // Whether a box offers one depends on that box alone; this is where the
  // canvas says which hold. One that does not is taken back, so a box reading
  // it is told why.
  {
    std::set<std::string> computations;
    for (const auto& [name, home] : canvas.unshared) computations.insert(name);
    std::set<std::string> values;
    for (const SharedValue& value : canvas.values) values.insert(value.name);
    std::map<std::string, int> verdict;   // 1 stands, 2 rests on a computation
    for (bool grew = true; grew;) {
      grew = false;
      for (const SharedValue& value : canvas.values) {
        if (verdict[value.name] != 0) continue;
        int now = 1;
        for (const std::string& word : Identifiers(value.init)) {
          if (computations.count(word) != 0) { now = 2; break; }
          if (values.count(word) == 0) continue;
          const int there = verdict[word];
          if (there == 2) { now = 2; break; }
          if (there == 0) now = 0;
        }
        if (now != 0) {
          verdict[value.name] = now;
          grew = true;
        }
      }
    }
    // Whatever is still undecided waits on itself.
    std::vector<SharedValue> standing;
    for (SharedValue& value : canvas.values) {
      const int now = verdict[value.name];
      if (now == 1) {
        standing.push_back(std::move(value));
        continue;
      }
      canvas.unshared.emplace_back(value.name, value.home);
      if (now == 0) canvas.circular.push_back(value.name);
    }
    canvas.values = std::move(standing);
  }
  return canvas;
}

std::string Program::DrawnKey(const Canvas& canvas) const {
  std::string key;
  for (const std::string& type : passTypes_) {
    key += type + (canvas.drawnTypes.count(type) != 0 ? "+;" : "-;");
  }
  return key;
}

std::string Program::ExampleKey(const Canvas& canvas) const {
  if (!writesExample_) return {};
  const std::string type = vizType_.substr(0, vizType_.find('@'));
  return std::find(canvas.exampleTwice.begin(), canvas.exampleTwice.end(), type) !=
                 canvas.exampleTwice.end()
             ? "example-twice;"
             : "";
}

void ChooseBackground(WindowDecl* window) {
  const auto hsv = [](float h, float s, float v, float* rgb) {
    h = h - std::floor(h);
    for (int k = 0; k < 3; ++k) {
      const float f = std::fmod(5.0f - 2.0f * static_cast<float>(k) + h * 6.0f, 6.0f);
      rgb[k] = v - v * s * std::max(0.0f, std::min({f, 4.0f - f, 1.0f}));
    }
  };
  if (window->colours >= 2) return;
  if (window->colours == 1) {
    for (int k = 0; k < 3; ++k) window->bottom[k] = window->top[k] * 0.72f;
    return;
  }
  std::uint32_t hash = 2166136261u;
  for (char c : window->name) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 16777619u;
  }
  const float hue = static_cast<float>(hash % 360u) / 360.0f;
  hsv(hue, 0.10f, 0.99f, window->top);
  hsv(hue + 0.06f, 0.32f, 0.82f, window->bottom);
}

std::string Program::WindowKey(const Canvas& canvas) const {
  const std::size_t at = vizType_.find('@');
  if (at == std::string::npos) return {};
  const std::string dw = vizType_.substr(at + 1);
  if (vizglsl::KnownWindow(dw)) return {};
  for (const WindowDecl& window : canvas.windows) {
    if (window.name == dw) return "window " + dw + " " + std::to_string(window.dims) + ";";
  }
  return "window " + dw + " none;";
}

std::string Program::CurrentKey(const Canvas& canvas) const {
  const Taken taken = Take(canvas, wanted_, this, ownNames_);
  return KeyOf(canvas, taken, definedNames_, saysAlgebra_, DerivedElsewhere(canvas, wanted_, this)) +
         VizzesKey(functions_, canvas, importedSource_) + ExampleKey(canvas) + DrawnKey(canvas) +
         WindowKey(canvas);
}

bool Program::ImportsStale(const Canvas& canvas) const { return CurrentKey(canvas) != importKey_; }

void Program::PullImports(const Canvas& canvas) {
  for (Literal& literal : imported_) {
    const auto home = canvas.uniformHome.find(literal.uniform);
    if (home == canvas.uniformHome.end() || home->second == nullptr || home->second == this) {
      // A knob a function's viz reads, as it is this frame.
      if (const auto viz = canvas.vizKnobs.find(literal.uniform); viz != canvas.vizKnobs.end()) {
        literal.value = viz->second.value;
        if (viz->second.components.size() == literal.components.size()) {
          literal.components = viz->second.components;
        }
      }
      continue;
    }
    if (const Literal* there = home->second->FindLiteral(literal.uniform); there != nullptr) {
      literal.value = there->value;
      literal.components = there->components;
    }
  }
}

// Declared in the prologue, before the box's own functions: the knobs as
// uniforms, the values as globals (given their values at the top of `main`, in
// `seed`), then every function's declaration -- so functions from different
// boxes can call each other whichever order they are written in -- and then the
// functions themselves. Keeps the knobs' numbers across a rebuild.
std::string Program::WriteImports(const std::vector<const SharedValue*>& values,
                                  const std::vector<const SharedFunction*>& functions,
                                  std::string* seed,
                                  const std::vector<const SharedValue*>& own) {
  std::string imports;
  std::vector<Literal> kept = std::move(imported_);
  imported_.clear();
  const auto knob = [&](const std::string& uniform, int width, bool array) {
    Literal literal;
    literal.uniform = uniform;
    literal.array = array;
    if (width > 1) literal.components.assign(static_cast<std::size_t>(width), 0.0f);
    for (const Literal& was : kept) {
      if (was.uniform != uniform) continue;
      literal.value = was.value;
      if (was.components.size() == literal.components.size()) {
        literal.components = was.components;
      }
    }
    imported_.push_back(literal);
    if (array) {
      imports += "uniform float " + uniform + "[" + std::to_string(width) + "];\n";
    } else {
      imports += std::string(width == 3 ? "uniform vec3 " : "uniform float ") + uniform + ";\n";
    }
  };
  importedSource_.clear();
  importedNames_.clear();
  for (const SharedValue* value : values) importedNames_.push_back(value->name);
  for (const SharedFunction* fn : functions) importedNames_.push_back(fn->name);
  // Set in an order where each comes after what its definition mentions. The
  // box's own definitions are set among them -- before its functions can be
  // called, and before another box's definition that leans on one of them --
  // but are declared by the box itself.
  std::vector<const SharedValue*> all = values;
  all.insert(all.end(), own.begin(), own.end());
  std::vector<const SharedValue*> ordered;
  std::set<const SharedValue*>    placed;
  for (std::size_t round = 0; round <= all.size() && ordered.size() < all.size(); ++round) {
    for (const SharedValue* value : all) {
      if (placed.count(value) != 0) continue;
      bool ready = true;
      for (const std::string& word : Identifiers(value->init)) {
        for (const SharedValue* other : all) {
          if (other != value && other->name == word && placed.count(other) == 0) ready = false;
        }
      }
      if (!ready && round < all.size()) continue;
      ordered.push_back(value);
      placed.insert(value);
    }
  }
  for (const SharedValue* value : ordered) {
    *seed += "  " + value->name + " = " + value->init + ";\n";
    if (value->home == this) continue;
    if (!value->uniform.empty()) knob(value->uniform, value->width, value->array);
    imports += value->type + " " + value->name + ";\n";
    importedSource_ += value->type + " " + value->name + " = " + value->init + ";\n";
  }
  for (const SharedFunction* fn : functions) {
    for (const std::string& uniform : fn->uniforms) knob(uniform, 1, false);
  }
  for (const SharedFunction* fn : functions) imports += fn->declaration + "\n";
  for (const SharedFunction* fn : functions) {
    imports += fn->text;
    importedSource_ += fn->text;
  }
  return imports;
}

void Program::Rebuild(const std::vector<std::string>& lines, const Canvas& canvas) {
  // What was running, so that a rebuild which comes out the same can say so
  // rather than being compiled again.
  const std::string runningGlsl = glsl_;
  const std::string runningViz = vizGlsl_;
  const bool        running = (state_ == State::ShaderReady);
  vizGlsl_.clear();
  writesExample_ = false;
  injectedBodies_.clear();

  // Remember what the knobs were set to, so an edit does not reset them. A
  // colour's and a multivector's are several numbers each.
  std::unordered_map<std::string, float> previous;
  std::unordered_map<std::string, std::vector<float>> previousColour;
  for (const Variable& variable : variables_) {
    if (variable.free) previous.emplace(variable.name, variable.value);
    if (variable.free &&
        (variable.kind == Kind::Color || variable.kind == Kind::Multivector ||
         variable.kind == Kind::Point) &&
        !variable.literals.empty()) {
      previousColour.emplace(variable.name, variable.literals.front().components);
    }
  }

  // **The algebra is the canvas's.** Whichever box names one with a `Cl(...)`
  // line names it for every box, so nothing is ever written in two at once. A
  // box that names one itself is built in it -- which is the canvas's anyway,
  // unless two boxes disagree, and then both are told so below.
  clifford::Signature signature = canvas.signature;
  saysAlgebra_ = false;
  algebraLine_ = -1;
  int                 vizLine = 0;
  int                 vizAgain = -1;   // a second `Viz(...)` line, which is a mistake
  bool                vizUnquoted = false;
  std::string         joined;
  // And what, if anything, this box draws. `Viz(Tri, "Space");` makes it a viz: it says
  // how a value of that type is shown rather than declaring one, so it is
  // assembled entirely differently from here on.
  vizType_.clear();
  window_ = {};
  windowLine_ = -1;
  samplerType_.clear();
  samplerCount_ = 0;
  samplerStride_ = 1;
  glslSample_.clear();
  tracedLines_ = static_cast<int>(lines.size());
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::string& raw = lines[i];
    if (clifford::Signature said; clifford::ParseAlgebra(raw, &said)) {
      saysAlgebra_ = true;
      saidAlgebra_ = said;
      algebraLine_ = static_cast<int>(i);
      signature = said;
    }
    const mathline::Line sigil = mathline::Parse(raw);
    // A box is one viz. A second sigil is a mistake -- usually one left over
    // from copying another viz -- not a change of mind, so it is reported rather
    // than quietly deciding what the box draws.
    if (sigil.kind == mathline::Kind::Viz && !vizType_.empty()) {
      if (vizAgain < 0) vizAgain = static_cast<int>(i);
    } else if (sigil.kind == mathline::Kind::Viz) {
      vizType_ = sigil.name;
      vizLine = static_cast<int>(i);
      vizUnquoted = sigil.unquoted;
    }
    // And what, if anything, it spreads out. `Samples(float, 24);` makes a box
    // a sampler: it says how a type's space is laid out for a function to be
    // fed from, rather than declaring a value of its own.
    if (sigil.kind == mathline::Kind::Samples) {
      samplerType_ = sigil.name;
      samplerCount_ = sigil.count;
    }
    // And whether it declares a window. The first one counts.
    if (sigil.kind == mathline::Kind::Window && windowLine_ < 0) {
      windowLine_ = static_cast<int>(i);
      window_.name = sigil.name;
      window_.dims = sigil.count;
      window_.colours = static_cast<int>(sigil.numbers.size() / 3);
      window_.cuboid = sigil.cuboid;
      for (int k = 0; k < 3 && sigil.numbers.size() >= 3; ++k) window_.top[k] = sigil.numbers[static_cast<std::size_t>(k)];
      for (int k = 0; k < 3 && sigil.numbers.size() >= 6; ++k) window_.bottom[k] = sigil.numbers[static_cast<std::size_t>(3 + k)];
    }
    joined += raw;
    joined += '\n';
  }
  std::vector<std::string> algebraTypes = clifford::TypesMentioned(joined, signature);

  // **A viz box is a box.** Its values get knobs and windows, and its functions
  // are drawn, as in any box -- built below, as any box is -- and then its
  // three programs (`vizglsl.*`) are made from the same lines, so a knob is the
  // same uniform in both. A viz of a *function* is the exception: its lines run
  // inside the box drawing the function, against a `value` only that box has,
  // so it is assembled here, alone. Neither offers the canvas anything; both
  // take what the sketch shares, as any box does.
  // **A new value is chosen by its type's viz** -- its `example` -- and only
  // when there is nothing to keep: no value from before this edit, none saved.
  // Without one, the type's own generator here chooses.
  const auto chosen = [&](const std::string& type, const std::string& name, std::size_t count,
                          std::vector<float>* out) {
    std::vector<float> made;
    if (!canvas.example || !canvas.example(signature, type, name, &made) || made.size() != count) {
      return false;
    }
    *out = std::move(made);
    return true;
  };
  const auto chosenReal = [&](const std::string& name) {
    std::vector<float> made;
    return chosen("float", name, 1, &made) ? made[0] : types::ExampleReal(name);
  };

  std::string vizOf;   // the type a viz of a value draws, and in which window
  std::string vizIn;
  const auto  fail = [&](int line, std::string message) {
    glsl_.clear();
    state_ = State::Failed;
    error_ = {};
    error_.present = true;
    error_.line = line + 1;
    error_.message = std::move(message);
  };
  // A window is flat or has depth: nothing else.
  if (windowLine_ >= 0 && window_.dims != 2 && window_.dims != 3) {
    variables_.clear();
    functions_.clear();
    fail(windowLine_, "a window is flat or has depth: `DisplayWindow(\"" + window_.name +
                          "\", 2);` or `DisplayWindow(\"" + window_.name + "\", 3);`");
    importKey_ = CurrentKey(canvas);
    return;
  }
  if (windowLine_ >= 0 && window_.cuboid && window_.dims != 3) {
    variables_.clear();
    functions_.clear();
    fail(windowLine_, "only a window with depth has a cuboid: `DisplayWindow(\"" + window_.name +
                          "\", 3, true);`");
    importKey_ = CurrentKey(canvas);
    return;
  }
  if (windowLine_ >= 0 && vizglsl::KnownWindow(window_.name)) {
    variables_.clear();
    functions_.clear();
    fail(windowLine_, "there is a window called `" + window_.name + "` already -- call this one something else");
    importKey_ = CurrentKey(canvas);
    return;
  }
  if (!vizType_.empty()) {
    const std::vector<std::string> vizNames = vizglsl::FunctionNames(lines);
    writesExample_ =
        std::find(vizNames.begin(), vizNames.end(), "example") != vizNames.end();
    {
      const std::string key =
          (saysAlgebra_ ? ("Cl" + std::to_string(saidAlgebra_.p) + std::to_string(saidAlgebra_.q) +
                           std::to_string(saidAlgebra_.r))
                        : std::string()) +
          (writesExample_ ? "example" : "");
      if (key != sharedKey_ || sharedVersion_ == 0) {
        sharedKey_ = key;
        sharedVersion_ = NextSharedVersion();
      }
    }
    const auto clear = [&]() {
      variables_.clear();
      probed_.clear();
      functions_.clear();
      functionNames_.clear();
      tracedSlots_.clear();
      sharedFunctions_.clear();
      sharedValues_.clear();
      definedNames_.clear();
    };
    if (vizAgain >= 0) {
      clear();
      fail(vizAgain, "a box is one viz, and this one already said `" +
                         lines[static_cast<std::size_t>(vizLine)] +
                         "` -- take this line out, or move it to a box of its own");
      return;
    }
    const std::size_t at = vizType_.find('@');
    const std::string type = vizType_.substr(0, at);
    const std::string dw = (at == std::string::npos) ? std::string() : vizType_.substr(at + 1);
    const auto declared = [&](const std::string& name) {
      return std::any_of(canvas.windows.begin(), canvas.windows.end(),
                         [&](const WindowDecl& w) { return w.name == name; });
    };
    if (dw.empty() || vizUnquoted || (!vizglsl::KnownWindow(dw) && !declared(dw))) {
      clear();
      std::string windows = vizglsl::KnownWindows();
      for (const WindowDecl& w : canvas.windows) windows += ", " + w.name;
      fail(vizLine, dw.empty() ? "a viz names the window it is drawn in, `Viz(" + type +
                                     ", \"Space\");` -- the windows are " + windows
                    : vizUnquoted ? "a window's name goes in quotes: `Viz(" + type + ", \"" + dw +
                                        "\");`"
                                  : "there is no window called `" + dw + "` -- the windows are " +
                                        windows + ", and `DisplayWindow(\"" + dw +
                                        "\", 2);` in a box would make one");
      // Built again once the window is declared.
      importKey_ = CurrentKey(canvas);
      return;
    }
    if (!ExampleKey(canvas).empty()) {
      clear();
      wanted_.clear();
      ownNames_.clear();
      derivedElsewhere_.clear();
      importKey_ = KeyOf(canvas, Taken{}, definedNames_, saysAlgebra_, derivedElsewhere_) +
                   ExampleKey(canvas) + WindowKey(canvas);
      int at = 0;
      const std::vector<std::pair<int, int>> vizSpans = vizglsl::FunctionSpans(lines);
      for (std::size_t i = 0; i < vizNames.size() && i < vizSpans.size(); ++i) {
        if (vizNames[i] == "example") at = vizSpans[i].first;
      }
      fail(at, "another viz box of `" + type + "` writes an `example` too -- a type has one");
      return;
    }
    if (!vizglsl::FunctionType(type, nullptr, nullptr)) {
      vizOf = type;
      vizIn = dw;
    } else {
      clear();
      wanted_.clear();
      derivedElsewhere_.clear();
      ownNames_ = vizglsl::FunctionNames(lines);
      ownNames_.push_back("value");

      // **Its own knobs**: a free real in it, wherever it is written, as in any
      // box. Inside a function it stays that function's local, given its knob;
      // at the top it is the knob itself, wherever it is mentioned.
      std::vector<std::string>           made = lines;
      std::map<std::string, std::string> renames;
      std::vector<Variable>              knobs;
      const std::vector<std::pair<int, int>> fnSpans = vizglsl::FunctionSpans(lines);
      const std::vector<std::string>         fnNames = vizglsl::FunctionNames(lines);
      for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::string&   raw = lines[i];
        const mathline::Line line = mathline::Parse(raw, signature);
        float      typed = 0.0f;
        const bool typedNumber =
            line.hasInitialiser && !IsConstDeclaration(raw) && WrittenNumber(raw, &typed);
        if (line.kind != mathline::Kind::Declaration || (line.hasInitialiser && !typedNumber) ||
            mathline::GlslTypeName(line.type) != "float" ||
            mathline::IsMultivectorType(line.type, signature)) {
          continue;
        }
        const int at = static_cast<int>(i);
        bool      inside = false;
        Variable  variable;
        variable.name = line.name;
        for (std::size_t k = 0; k < fnSpans.size() && k < fnNames.size(); ++k) {
          if (inside || at <= fnSpans[k].first || at > fnSpans[k].second) continue;
          // Named for its function, as a local anywhere is.
          inside = true;
          int before = 0;
          for (const Variable& knob : knobs) {
            if (knob.Spelled() == line.name && knob.declaredLine > fnSpans[k].first) ++before;
          }
          variable.spelled = line.name;
          variable.name = fnNames[k] + ":" + line.name +
                          (before == 0 ? "" : "#" + std::to_string(before + 1));
          variable.spelledFrom = at;
          variable.spelledTo = ScopeEnd(ShapesOf(lines), at, fnSpans[k].second);
        }
        variable.declaredLine = at;
        variable.type = line.type;
        variable.latexName = mathline::NameToLatex(line.name);
        variable.kind = Kind::Real;
        variable.free = true;
        variable.known = true;
        variable.local = inside;
        variable.written = typedNumber;
        bool kept = typedNumber;
        variable.value = typed;
        if (!kept) {
          if (auto was = previous.find(variable.name); was != previous.end()) {
            variable.value = was->second;
            kept = true;
          } else {
            for (const auto& [name, value] : restore_) {
              if (name == variable.name) { variable.value = value; kept = true; break; }
            }
          }
        }
        if (!kept) variable.value = chosenReal(line.name);
        variable.example = variable.value;
        Literal literal;
        literal.line = at;
        literal.uniform = line.name + "_" + std::to_string(at) + "_" + std::to_string(id_);
        literal.value = variable.value;
        literal.written = typedNumber;
        variable.literals.push_back(literal);
        if (inside) {
          const std::size_t indent = raw.find_first_not_of(" \t");
          made[i] = raw.substr(0, indent == std::string::npos ? 0 : indent) + "float " +
                    line.name + " = " + literal.uniform + ";";
        } else {
          made[i].clear();
          renames[line.name] = "(" + literal.uniform + ")";
          ownNames_.push_back(line.name);
        }
        knobs.push_back(std::move(variable));
      }

      for (std::string& name : Identifiers(joined)) {
        if (std::find(ownNames_.begin(), ownNames_.end(), name) == ownNames_.end()) {
          wanted_.push_back(std::move(name));
        }
      }
      const Taken taken = Take(canvas, wanted_, this, ownNames_);
      std::string unseeded;
      WriteImports(taken.values, taken.functions, &unseeded);
      // What it takes travels with it, renamed as it is: a function as a copy
      // of its own, a value as the knob behind it.
      std::string imports;
      for (const SharedFunction* fn : taken.functions) imports += fn->declaration + "\n";
      for (const SharedFunction* fn : taken.functions) imports += fn->text;
      for (const SharedFunction* fn : taken.functions) {
        renames[fn->name] = vizglsl::Spliced(fn->name, type, dw);
      }
      for (const SharedValue* value : taken.values) renames[value->name] = "(" + value->init + ")";
      std::string uniforms;
      const auto declare = [&](const Literal& literal) {
        if (literal.array) {
          uniforms += "uniform float " + literal.uniform + "[" +
                      std::to_string(literal.components.size()) + "];\n";
        } else {
          uniforms += std::string(literal.components.size() == 3 ? "uniform vec3 "
                                                                 : "uniform float ") +
                      literal.uniform + ";\n";
        }
      };
      for (const Literal& literal : imported_) declare(literal);
      for (const Variable& variable : knobs) declare(variable.literals.front());
      importKey_ = KeyOf(canvas, taken, definedNames_, saysAlgebra_, derivedElsewhere_) +
                   VizzesKey(functions_, canvas, importedSource_) + ExampleKey(canvas) +
                   WindowKey(canvas);
      viz_ = vizglsl::AssembleFunctionViz(made, type, dw, imports, renames, uniforms);
      variables_ = std::move(knobs);
      if (!viz_.error.empty()) {
        fail(viz_.errorLine, viz_.error);
        return;
      }
      glslLines_ = {viz_.bodyAt, viz_.bodyAt, static_cast<int>(lines.size()), viz_.sharedAt,
                    viz_.bodyAt};
      // Compared whole, so an edit that leaves it as it was compiles nothing,
      // like any other box.
      glsl_ = viz_.standalone;
      error_ = {};
      state_ = (running && glsl_ == runningGlsl) ? State::ShaderReady : State::Shading;
      return;
    }
  }

  // Every function the box defines, and where each one begins and ends. Found
  // before anything is assembled, because a function's lines are hoisted out of
  // the body wholesale and the loop below has to know which those are.
  std::vector<Span> spans = FindFunctions(lines, signature);
  // A prototype whose function the box goes on to give a body is not a function
  // of its own: it is a forward declaration, and the body is the function. So
  // its span goes, and its line is left to be the declaration GLSL already
  // understands it as. Only a prototype nobody defined gets a body written.
  std::erase_if(spans, [&](const Span& prototype) {
    if (prototype.head.body) return false;
    for (const Span& other : spans) {
      if (other.head.body && other.head.name == prototype.head.name) return true;
    }
    return false;
  });
  // A viz's own standard functions -- `position`, `grab`, `drag` -- are what the
  // window asks of it, about the pointer and the camera; they are not drawn as
  // functions of their own.
  if (!vizOf.empty()) {
    std::erase_if(spans, [](const Span& span) { return vizglsl::IsStandardName(span.head.name); });
  }
  // Every other function -- one of two arguments, or none, or a viz's `shape` --
  // is hoisted whole, as written: GLSL, compiled, never drawn.
  std::vector<std::pair<int, int>> otherSpans;
  std::vector<std::string>         otherNames;
  {
    const std::vector<std::pair<int, int>> all = vizglsl::FunctionSpans(lines);
    const std::vector<std::string>         names = vizglsl::FunctionNames(lines);
    for (std::size_t i = 0; i < all.size() && i < names.size(); ++i) {
      if (SpanAt(spans, all[i].first) >= 0) continue;
      otherSpans.push_back(all[i]);
      otherNames.push_back(names[i]);
    }
  }
  const auto otherAt = [&](int line) {
    for (std::size_t i = 0; i < otherSpans.size(); ++i) {
      if (line >= otherSpans[i].first && line <= otherSpans[i].second) return static_cast<int>(i);
    }
    return -1;
  };
  // A mesh that is a model file is not GLSL at all.
  const std::vector<bool> modelLine =
      vizOf.empty() ? std::vector<bool>(lines.size(), false) : vizglsl::ModelLines(lines);
  functions_.clear();
  for (const Span& span : spans) {
    Function fn;
    fn.name = span.head.name;
    fn.inputType = span.head.paramType;
    fn.outputType = span.head.returnType;
    fn.parameter = span.head.paramName;
    fn.firstLine = span.first;
    fn.lastLine = span.last;
    fn.inStride = ComponentCount(fn.inputType, signature);
    fn.outStride = ComponentCount(fn.outputType, signature);
    fn.in = SpaceOf(fn.inputType, signature);
    fn.out = SpaceOf(fn.outputType, signature);
    // Reals to reals is already a curve on a plot and a field on an axis. Those
    // special cases win where they apply; everything else is sampled.
    // Reals to reals is a curve and a field; a function of two variables is a
    // picture. Both are drawn from the definition at every point of the input,
    // so neither is sampled. Sampling is what is left for the ones with no
    // picture to be.
    // Anything with a window of its own is drawn in it, so it is not also fed:
    // `IsDrawn` rather than `IsPicture`, which left out the volume and marked a
    // function of three variables as sampled. Nothing came of it -- there is no
    // spread of a vec3 to feed it with, so the feed bailed -- but the shader
    // was carrying the code to do it.
    // Except a path: its polyline joins its samples, so the spread is part of
    // its drawing -- fed always, not only while it is being read.
    const bool curve = fn.in == Space::R1 && fn.out == Space::R1;
    fn.sampled = (!curve && !fn.IsDrawn()) || fn.IsPath();
    functions_.push_back(fn);
  }

  // Whether this box is an ordinary one -- neither a viz nor a sampler. Both of
  // those are assembled around a prologue of their own, with no globals in it
  // and no variables to have them, so their declarations stay the locals they
  // were written as. Known here rather than at the end because the loop below
  // has to emit one or the other as it goes.
  const bool ordinary = samplerType_.empty();
  // A viz box is built as one, and offers nothing: its functions are its own.
  const bool shares = ordinary && vizType_.empty();

  std::vector<Variable> variables;
  std::string shaderBody;
  // GLSL has no nested functions, so a function the user writes cannot stay
  // where they wrote it: it is hoisted above main. The block is padded to one
  // line per line of the box, so the two halves keep the same shape and a line
  // number is still a line number.
  std::string shaderFunctions;
  int freeIndex = 0;
  // One number the trace carries: what to write, whose it is, and the line it
  // comes into scope on. A capture placed before its variable exists would not
  // compile, so the trace is built to match.
  struct Slot {
    std::string expression;   // what the shader writes
    std::string owner;
    int         component = -1;   // -1 for a real
    int         line = 0;
    int         variable = -1;    // its place among the variables
    int         function = -1;    // the function it is a local of, or -1
    int         scopeEnd = std::numeric_limits<int>::max();
  };
  std::vector<Slot> liveFrom;
  // Every component of a multivector, since one is not a number. Called just
  // after the variable is added.
  const auto addSlots = [&](const Variable& variable, int at, int function = -1) {
    const int index = static_cast<int>(variables.size()) - 1;
    const int scope = variable.scopeEnd < 0 ? std::numeric_limits<int>::max() : variable.scopeEnd;
    if (variable.kind == Kind::Real) {
      liveFrom.push_back({variable.name, variable.name, -1, at, index, function, scope});
      return;
    }
    if (variable.kind == Kind::Color) {
      const char* const parts[] = {"r", "g", "b"};
      for (int i = 0; i < 3; ++i) {
        liveFrom.push_back(
            {variable.name + "." + parts[i], variable.name, i, at, index, function, scope});
      }
      return;
    }
    if (variable.kind != Kind::Multivector) return;
    const std::vector<std::string> members = clifford::MemberNames(variable.type, signature);
    for (std::size_t i = 0; i < members.size(); ++i) {
      liveFrom.push_back({variable.name + "." + members[i], variable.name,
                          static_cast<int>(i), at, index, function, scope});
    }
  };
  // How the box's lines nest, for where a local stops being in scope.
  const std::vector<LineShape> nesting = ShapesOf(lines);
  // Each function with a body, run at its example input: the call that does it.
  std::vector<std::pair<int, std::string>> exampleCalls;
  int lineIndex = 0;
  // A knob's uniform is named for its variable, its line and its box. The box,
  // because a function shared from one box is compiled into another, and two
  // boxes can each have a `k` on line 5.
  const auto uniformFor = [this](const std::string& name, int line) {
    return name + "_" + std::to_string(line) + "_" + std::to_string(id_);
  };
  // What each line of a function comes to once hoisted, kept so a function can
  // be handed to other boxes exactly as this one compiles it.
  std::vector<std::string> hoisted(lines.size());

  // **A free real inside a function gets a knob, as one outside does.**
  // `float k;` with no value is the same abstract statement wherever it is
  // written, and the same injected literal answers it: a uniform, which a
  // hoisted function can see as readily as `main` can. It stays a local of its
  // function -- it is not one of the box's globals -- and nothing traces it,
  // since the one number it can be is the number its knob chose.
  //
  // **A derived one is traced**, at the function's example input: its argument
  // is a knob too, and what the function works out from it has markers like
  // any derived value.
  const auto chosenBool = [&](const std::string& named, const std::string& key) -> float {
    if (auto was = previous.find(key); was != previous.end()) return was->second;
    for (const auto& [name, value] : restore_) {
      if (name == key) return value;
    }
    return (types::NameSeed(named) & 1u) != 0u ? 1.0f : 0.0f;
  };
  // What a local is called (below the main loop), worked out before it is made
  // so that what it was set to can be found: `f:m`, and `f:m#2` for the second
  // `m` declared in `f`, which is another variable in another block.
  const auto localName = [&](const std::string& within, int from, const std::string& name) {
    int before = 0;
    for (const Variable& variable : variables) {
      if (variable.local && variable.name == name && variable.declaredLine >= from) ++before;
    }
    return within + ":" + name + (before == 0 ? "" : "#" + std::to_string(before + 1));
  };
  // `within` is the function's name, and `from` its first line: a local is kept
  // and saved under its function's name too.
  const auto knobInside = [&](const std::string& raw, const mathline::Line& line, int thisLine,
                              const std::string& within, int from, std::string* written) {
    // A bool's checkbox, as one at the top has (BoolDeclaration).
    if (std::string named; true) {
      bool typedBool = false, given = false;
      if (BoolDeclaration(raw, &named, &typedBool, &given)) {
        Variable variable;
        variable.declaredLine = thisLine;
        variable.name = named;
        variable.type = "bool";
        variable.latexName = mathline::NameToLatex(named);
        variable.kind = Kind::Bool;
        variable.free = true;
        variable.local = true;
        variable.known = true;
        variable.written = typedBool;
        variable.value = typedBool ? (given ? 1.0f : 0.0f) : chosenBool(named, localName(within, from, named));
        Literal literal;
        literal.line = thisLine;
        literal.uniform = uniformFor(named, thisLine);
        literal.value = variable.value;
        literal.written = typedBool;
        variable.literals.push_back(literal);
        variables.push_back(variable);
        *written = "bool " + named + " = (" + literal.uniform + " != 0.0);";
        return;
      }
    }
    float typedHere = 0.0f;
    const bool typedNumber = line.hasInitialiser && !IsConstDeclaration(raw) &&
                             WrittenNumber(raw, &typedHere);
    if (line.kind != mathline::Kind::Declaration || (line.hasInitialiser && !typedNumber) ||
        mathline::GlslTypeName(line.type) != "float" ||
        mathline::IsMultivectorType(line.type, signature)) {
      return;
    }
    Variable variable;
    variable.declaredLine = thisLine;
    variable.name = line.name;
    variable.type = line.type;
    variable.latexName = mathline::NameToLatex(line.name);
    variable.kind = Kind::Real;
    variable.free = true;
    variable.local = true;
    variable.known = true;
    variable.written = typedNumber;
    if (typedNumber) {
      // Typed, so the text is the value.
      variable.example = typedHere;
      variable.value = typedHere;
    } else {
      bool              kept = false;
      const std::string key = localName(within, from, line.name);
      if (auto was = previous.find(key); was != previous.end()) {
        variable.value = was->second;
        kept = true;
      } else {
        for (const auto& [name, value] : restore_) {
          if (name == key) { variable.value = value; kept = true; break; }
        }
      }
      if (!kept) variable.value = chosenReal(line.name);
      variable.example = variable.value;
    }
    Literal injected;
    injected.line = thisLine;
    injected.uniform = uniformFor(variable.name, thisLine);
    injected.value = variable.value;
    injected.written = typedNumber;
    variable.literals.push_back(injected);
    variables.push_back(variable);
    *written = "float " + line.name + " = " + injected.uniform + ";";
  };

  // What each derived declaration is given, by line -- as the box computes it,
  // widened to its type -- and every name assigned again further down: what a
  // definition is shared as, and what stops it being one.
  std::map<int, std::string> derivedInit;
  std::set<std::string>      reassigned;

  for (const std::string& raw : lines) {
    const int thisLine = lineIndex++;
    (void)thisLine;
    // The line that chooses the algebra is a statement about the box, not a
    // statement in it. It leaves a blank behind rather than vanishing, so a
    // diagnostic still lands on the row the user wrote.
    if (clifford::ParseAlgebra(raw, nullptr)) {
      shaderBody += "\n";
      shaderFunctions += "\n";
      continue;
    }

    const mathline::Line line = mathline::Parse(raw, signature);
    if (line.kind == mathline::Kind::Assignment) reassigned.insert(line.name);
    // So does the line that says what this box draws, and the line that says
    // how its space is spread out -- and a mesh that is a model file.
    if (line.kind == mathline::Kind::Viz || line.kind == mathline::Kind::Samples ||
        line.kind == mathline::Kind::Window || modelLine[static_cast<std::size_t>(thisLine)]) {
      shaderBody += "\n";
      shaderFunctions += "\n";
      continue;
    }
    // A function that is not an arrow from one space to another: hoisted as
    // written, with a knob for each free real in it.
    if (const int other = otherAt(thisLine); other >= 0) {
      std::string written = raw;
      const int headLine = otherSpans[static_cast<std::size_t>(other)].first;
      if (thisLine != headLine) {
        knobInside(raw, line, thisLine, otherNames[static_cast<std::size_t>(other)], headLine,
                   &written);
        // Widened as a declaration or a return in a function of one argument
        // is: what shape a function has makes no difference to whether a value
        // fits the type it is written into.
        if (const std::string to = WidensTo(raw, line, signature); !to.empty()) {
          written = Widened(written, to);
        }
        const std::string& head = lines[static_cast<std::size_t>(headLine)];
        const std::size_t  start = head.find_first_not_of(" \t");
        const std::size_t  stop = start == std::string::npos ? start : head.find_first_of(" \t(", start);
        const std::string  returns =
            start == std::string::npos ? std::string() : head.substr(start, stop - start);
        if (mathline::IsMultivectorType(returns, signature)) written = WidenedReturns(written, returns);
      }
      hoisted[static_cast<std::size_t>(thisLine)] = written;
      shaderFunctions += written + "\n";
      shaderBody += "\n";
      continue;
    }
    // A prototype that is not a span of its own is one the box defines below,
    // and it is hoisted as written -- a forward declaration is exactly what
    // lets a function above that body call it.
    if (line.kind == mathline::Kind::Prototype && SpanAt(spans, thisLine) < 0) {
      shaderFunctions += raw + "\n";
      shaderBody += "\n";
      continue;
    }

    // Inside a function definition. GLSL has nowhere to put a nested function,
    // so the whole span is hoisted above main -- one line for one line, so both
    // halves keep the box's shape and a line number is still a line number.
    if (const int span = SpanAt(spans, thisLine); span >= 0) {
      const Span& found = spans[static_cast<std::size_t>(span)];
      if (!found.head.body) {
        // Nobody said what this function does, so the app does -- the same move
        // as injecting `= 0.2385` into `float a;`, made for a function. **Its
        // type's viz chooses**, with its `example`, from a state set to the
        // function's name; without one, the generator here does.
        const std::string ret = mathline::GlslTypeName(found.head.returnType);
        const std::string param = mathline::GlslTypeName(found.head.paramType);
        const std::string fnType = vizglsl::FunctionTypeOf(param, ret);
        std::string       chooser;
        for (const auto& [key, viz] : canvas.functionVizes) {
          if (viz.example && !fnType.empty() && key.rfind(fnType + "@", 0) == 0) {
            const std::size_t at = key.find('@');
            chooser = vizglsl::Spliced("example", key.substr(0, at), key.substr(at + 1));
          }
        }
        if (!chooser.empty()) {
          hoisted[static_cast<std::size_t>(thisLine)] =
              ret + " " + chooser + "(" + param + " x); " + ret + " " + found.head.name + "(" +
              param + " " + found.head.paramName + ") { sbExampleState = " +
              std::to_string(types::NameSeed(found.head.name)) + "u; return " + chooser + "(" +
              found.head.paramName + "); }";
          injectedBodies_[thisLine] = " { return example(" + found.head.paramName + "); }";
        } else {
          const std::string body = types::realfunction::ExampleFunctionBody(
              found.head.returnType, found.head.paramType, found.head.paramName,
              found.head.name, signature);
          hoisted[static_cast<std::size_t>(thisLine)] =
              ret + " " + found.head.name + "(" + param + " " + found.head.paramName +
              ") { return " + body + "; }";
          injectedBodies_[thisLine] = " { return " + body + "; }";
        }
        shaderFunctions += hoisted[static_cast<std::size_t>(thisLine)] + "\n";
      } else {
        // A declaration inside a function is widened like one at the top level:
        // where a value is written makes no difference to whether it fits. So is
        // what the function returns, into the type it says it returns.
        const std::string widenTo = WidensTo(raw, line, signature);
        std::string       written = widenTo.empty() ? raw : Widened(raw, widenTo);
        if (thisLine != found.first &&
            mathline::IsMultivectorType(found.head.returnType, signature)) {
          written = WidenedReturns(written, found.head.returnType);
        }

        const std::size_t had = variables.size();
        if (thisLine != found.first) {
          knobInside(raw, line, thisLine, found.head.name, found.first, &written);
        }
        if (variables.size() > had) {
          variables.back().scopeEnd = ScopeEnd(nesting, thisLine, found.last);
          // A knob's real is traced too, as one at the top is: the lines after
          // it can assign over it.
          if (shares && variables.back().kind == Kind::Real) {
            addSlots(variables.back(), thisLine, span);
          }
        }
        hoisted[static_cast<std::size_t>(thisLine)] =
            thisLine == found.first ? GlslSignature(raw, found.head) : written;
        shaderFunctions += hoisted[static_cast<std::size_t>(thisLine)] + "\n";

        if (shares && thisLine == found.first && !found.head.paramName.empty()) {
          // **The argument is a knob**: the function is read at an example input,
          // chosen as `float x;` would be, and everything it works out is worked
          // out from that. Run once, after the body, by the call made here.
          const std::string& type = found.head.paramType;
          const std::string& name = found.head.paramName;
          const std::string  keptAs = found.head.name + ":" + name;
          const std::string  glslType = mathline::GlslTypeName(type);
          Variable variable;
          variable.declaredLine = thisLine;
          variable.name = name;
          variable.type = type;
          variable.latexName = mathline::NameToLatex(name);
          variable.free = true;
          variable.local = true;
          variable.argument = true;
          variable.known = true;
          variable.scopeEnd = found.last - 1;
          Literal literal;
          literal.line = thisLine;
          literal.uniform = uniformFor(name, thisLine);
          std::string given;   // the argument, as the call passes it
          bool        knob = true;
          if (mathline::IsMultivectorType(type, signature)) {
            variable.kind = Kind::Multivector;
            const std::vector<std::string> members = clifford::MemberNames(type, signature);
            std::vector<float> parts = clifford::ExampleComponents(type, name, signature);
            bool saved = false;
            for (const auto& [named, value] : restore_) {
              saved = saved || named.rfind(keptAs + ".", 0) == 0;
            }
            if (auto was = previousColour.find(keptAs);
                was != previousColour.end() && was->second.size() == parts.size()) {
              parts = was->second;
            } else if (!saved && chosen(type, name, parts.size(), &parts)) {
              // Its viz chose it.
            } else if (members.size() == parts.size()) {
              for (std::size_t i = 0; i < members.size(); ++i) {
                for (const auto& [named, value] : restore_) {
                  if (named == keptAs + "." + members[i]) parts[i] = value;
                }
              }
            }
            literal.components = parts;
            literal.array = true;
            variable.components = parts;
            given = type + "(";
            for (std::size_t i = 0; i < parts.size(); ++i) {
              given += (i == 0 ? "" : ", ") + literal.uniform + "[" + std::to_string(i) + "]";
            }
            given += ")";
          } else if (glslType == "float") {
            variable.kind = Kind::Real;
            bool kept = false;
            if (auto was = previous.find(keptAs); was != previous.end()) {
              variable.value = was->second;
              kept = true;
            } else {
              for (const auto& [named, value] : restore_) {
                if (named == keptAs) { variable.value = value; kept = true; break; }
              }
            }
            if (!kept) variable.value = chosenReal(name);
            variable.example = variable.value;
            literal.value = variable.value;
            given = literal.uniform;
          } else if (glslType == "vec2" && !mathline::IsColorType(type)) {
            // **A point of the plane**, two numbers behind one vec2: kept, else
            // saved, else chosen by its viz's `example`.
            variable.kind = Kind::Point;
            std::vector<float> xy = {types::ExampleReal(name + ".x"),
                                     types::ExampleReal(name + ".y")};
            bool saved = false;
            for (const auto& [named, value] : restore_) {
              saved = saved || named == keptAs + ".x" || named == keptAs + ".y";
            }
            if (auto was = previousColour.find(keptAs);
                was != previousColour.end() && was->second.size() == 2) {
              xy = was->second;
            } else if (!saved && chosen("vec2", name, 2, &xy)) {
              // Its viz chose it.
            } else {
              for (const auto& [named, value] : restore_) {
                if (named == keptAs + ".x") xy[0] = value;
                if (named == keptAs + ".y") xy[1] = value;
              }
            }
            literal.components = xy;
            variable.components = xy;
            given = literal.uniform;
          } else if (glslType == "vec3" && !mathline::IsColorType(type)) {
            // **A point of space**, three numbers behind one vec3: kept, else
            // saved, else the origin -- the middle of its volume's cube, which
            // panning the cloud moves, and which starts where the volume always
            // has.
            variable.kind = Kind::Point;
            std::vector<float> xyz = {0.0f, 0.0f, 0.0f};
            if (auto was = previousColour.find(keptAs);
                was != previousColour.end() && was->second.size() == 3) {
              xyz = was->second;
            } else {
              for (const auto& [named, value] : restore_) {
                if (named == keptAs + ".x") xyz[0] = value;
                if (named == keptAs + ".y") xyz[1] = value;
                if (named == keptAs + ".z") xyz[2] = value;
              }
            }
            literal.components = xyz;
            variable.components = xyz;
            given = literal.uniform;
          } else {
            knob = false;
          }
          if (knob) {
            variable.literals.push_back(literal);
            variables.push_back(variable);
          }
          if (!given.empty()) exampleCalls.emplace_back(span, found.head.name + "(" + given + ")");
        } else if (shares && thisLine != found.first && variables.size() == had &&
                   line.kind == mathline::Kind::Declaration && line.hasInitialiser) {
          // **A value worked out inside a function is derived like any other**,
          // from the example input, and is traced while the function runs at it.
          const bool multivector = mathline::IsMultivectorType(line.type, signature);
          const bool colourType = mathline::IsColorType(line.type);
          if (multivector || colourType || mathline::GlslTypeName(line.type) == "float") {
            Variable variable;
            variable.declaredLine = thisLine;
            variable.name = line.name;
            variable.type = line.type;
            variable.latexName = mathline::NameToLatex(line.name);
            variable.kind = multivector ? Kind::Multivector : colourType ? Kind::Color : Kind::Real;
            variable.free = false;
            variable.local = true;
            variable.scopeEnd = ScopeEnd(nesting, thisLine, found.last);
            variables.push_back(variable);
            addSlots(variables.back(), thisLine, span);
          }
        }
      }
      shaderBody += "\n";

      // A function of reals to reals is a value as far as the windows are
      // concerned: it gets a plot and a field, which are its two special cases.
      // Its *type* is RToR however it was spelled, because that is what a viz
      // for one claims -- `Viz(RToR, "Plot")`.
      const Function& made = functions_[static_cast<std::size_t>(span)];
      if (thisLine == found.first && made.in == Space::R1 && made.out == Space::R1) {
        Variable variable;
        variable.declaredLine = thisLine;
        variable.name = found.head.name;
        variable.type = types::realfunction::kName;
        variable.latexName = mathline::NameToLatex(found.head.name);
        variable.kind = Kind::Function;
        variable.free = false;
        variables.push_back(variable);
      }
      continue;
    }

    if (line.kind == mathline::Kind::Declaration && !line.hasInitialiser) {
      // The abstract declaration the user wrote; the initialiser is ours.
      Variable variable;
      variable.declaredLine = thisLine;
      variable.name = line.name;
      variable.type = line.type;
      variable.latexName = mathline::NameToLatex(line.name);
      variable.kind = mathline::IsMultivectorType(line.type, signature) ? Kind::Multivector
                      : mathline::IsColorType(line.type)                ? Kind::Color
                                                                         : Kind::Real;
      variable.free = true;

      // **A colour's knob is three numbers behind one uniform.** Chosen the
      // same way a real's is: what it was before this edit, else what the file
      // said, else an example deterministic in the name.
      if (variable.kind == Kind::Color) {
        std::vector<float> rgb(3, 0.0f);
        if (auto was = previousColour.find(line.name); was != previousColour.end() &&
                                                       was->second.size() == 3) {
          rgb = was->second;
        } else {
          const char* const parts[] = {"r", "g", "b"};
          bool              saved = false;
          for (const auto& [name, value] : restore_) {
            saved = saved || name.rfind(line.name + ".", 0) == 0;
          }
          if (saved || !chosen(types::color::kName, line.name, 3, &rgb)) {
            types::color::ExampleValue(line.name, rgb.data());
          }
          for (int i = 0; i < 3; ++i) {
            for (const auto& [name, value] : restore_) {
              if (name == line.name + "." + parts[i]) rgb[static_cast<std::size_t>(i)] = value;
            }
          }
        }
        Literal injected;
        injected.line = thisLine;
        injected.uniform = uniformFor(variable.name, thisLine);
        injected.components = rgb;
        variable.literals.push_back(injected);
        variable.components = rgb;
        variables.push_back(variable);
        addSlots(variable, thisLine);
        shaderBody += "  " + std::string(ordinary ? "" : "Color ") + line.name + " = " +
                      injected.uniform + ";\n";
        shaderFunctions += "\n";
        continue;
      }

      // **A multivector's knob is its members behind one float array**, the
      // way a colour's is three numbers behind a vec3: so choosing one -- and
      // dragging one -- compiles nothing. Chosen as a colour's is: what it was
      // before this edit, else what the file said, else the type's example.
      if (variable.kind == Kind::Multivector) {
        const std::vector<std::string> members =
            clifford::MemberNames(line.type, signature);
        std::vector<float> parts = clifford::ExampleComponents(line.type, line.name, signature);
        bool saved = false;
        for (const auto& [name, value] : restore_) {
          saved = saved || name.rfind(line.name + ".", 0) == 0;
        }
        if (auto was = previousColour.find(line.name);
            was != previousColour.end() && was->second.size() == parts.size()) {
          parts = was->second;
        } else if (!saved && chosen(line.type, line.name, parts.size(), &parts)) {
          // Its viz chose it.
        } else if (members.size() == parts.size()) {
          for (std::size_t i = 0; i < members.size(); ++i) {
            for (const auto& [name, value] : restore_) {
              if (name == line.name + "." + members[i]) parts[i] = value;
            }
          }
        }
        Literal injected;
        injected.line = thisLine;
        injected.uniform = uniformFor(variable.name, thisLine);
        injected.components = parts;
        injected.array = true;
        variable.literals.push_back(injected);
        variable.components = parts;
        variables.push_back(variable);
        addSlots(variable, thisLine);
        // The variable itself is a global, declared in the prologue so that the
        // box's functions can see it. This line only gives it its value.
        std::string made = line.type + "(";
        for (std::size_t i = 0; i < parts.size(); ++i) {
          made += (i == 0 ? "" : ", ") + injected.uniform + "[" + std::to_string(i) + "]";
        }
        made += ")";
        shaderBody += "  " + (ordinary ? "" : line.type + " ") + line.name + " = " + made +
                      ";\n";
        shaderFunctions += "\n";
        continue;
      }

      auto found = previous.find(line.name);
      if (found != previous.end()) {
        variable.value = found->second;
      } else {
        // Nothing on screen for it: fall back to a loaded value, then to the
        // example its type chooses.
        bool saved = false;
        for (const auto& [name, value] : restore_) {
          if (name == line.name) { variable.value = value; saved = true; break; }
        }
        if (!saved) variable.value = chosenReal(line.name);
      }
      variable.example = variable.value;
      // The literal the app injects, standing behind a uniform of its own.
      Literal injected;
      injected.line = thisLine;
      injected.uniform = uniformFor(variable.name, thisLine);
      injected.value = variable.value;
      variable.literals.push_back(injected);

      variables.push_back(variable);
      addSlots(variable, thisLine);

      // Not a uniform itself: a uniform cannot be assigned over, and a variable
      // in a box can. And not a local either -- it is a global, so that the
      // box's own functions can see it.
      shaderBody +=
          "  " + std::string(ordinary ? "" : "float ") + line.name + " = " + injected.uniform +
          ";\n";
      // A blank in the hoisted half too, or every function below lands a line
      // early and a diagnostic in one is reported on the wrong line.
      shaderFunctions += "\n";
      ++freeIndex;
      continue;
    }

    // **A number typed into a declaration is a knob**, behind a uniform like
    // every other literal a variable is given. Its value is read from the text
    // on every build, because the text is the truth: moving the knob writes the
    // number back into the line, so the two never disagree. And since the
    // shader then does not depend on the number at all, typing a new one builds
    // exactly the shader that is already running, which is not compiled again.
    // A bool: a checkbox beside it (BoolDeclaration).
    if (std::string named; ordinary) {
      bool typedBool = false, given = false;
      if (BoolDeclaration(raw, &named, &typedBool, &given)) {
        Variable variable;
        variable.declaredLine = thisLine;
        variable.name = named;
        variable.type = "bool";
        variable.latexName = mathline::NameToLatex(named);
        variable.kind = Kind::Bool;
        variable.free = true;
        variable.known = true;
        variable.written = typedBool;
        variable.value = typedBool ? (given ? 1.0f : 0.0f) : chosenBool(named, named);
        Literal literal;
        literal.line = thisLine;
        literal.uniform = uniformFor(named, thisLine);
        literal.value = variable.value;
        literal.written = typedBool;
        variable.literals.push_back(literal);
        variables.push_back(variable);
        shaderBody += "  " + named + " = (" + literal.uniform + " != 0.0);\n";
        shaderFunctions += "\n";
        continue;
      }
    }

    float typed = 0.0f;
    if (ordinary && line.kind == mathline::Kind::Declaration && line.hasInitialiser &&
        mathline::GlslTypeName(line.type) == "float" &&
        !mathline::IsMultivectorType(line.type, signature) && !IsConstDeclaration(raw) &&
        WrittenNumber(raw, &typed)) {
      Variable variable;
      variable.declaredLine = thisLine;
      variable.name = line.name;
      variable.type = line.type;
      variable.latexName = mathline::NameToLatex(line.name);
      variable.kind = Kind::Real;
      variable.free = true;
      variable.written = true;
      variable.example = typed;
      variable.value = typed;
      Literal literal;
      literal.line = thisLine;
      literal.uniform = uniformFor(variable.name, thisLine);
      literal.value = typed;
      literal.written = true;
      variable.literals.push_back(literal);
      variables.push_back(variable);
      addSlots(variable, thisLine);
      shaderBody += "  " + line.name + " = " + literal.uniform + ";\n";
      shaderFunctions += "\n";
      continue;
    }

    // **A colour typed into a declaration is a knob too**, for the reason a
    // typed number is: the three numbers reach the shader as one uniform, so
    // typing new ones -- or dragging them -- compiles nothing.
    float typedColour[3] = {0.0f, 0.0f, 0.0f};
    if (ordinary && line.kind == mathline::Kind::Declaration && line.hasInitialiser &&
        mathline::IsColorType(line.type) && !IsConstDeclaration(raw) &&
        WrittenColor(raw, typedColour)) {
      Variable variable;
      variable.declaredLine = thisLine;
      variable.name = line.name;
      variable.type = line.type;
      variable.latexName = mathline::NameToLatex(line.name);
      variable.kind = Kind::Color;
      variable.free = true;
      variable.written = true;
      Literal literal;
      literal.line = thisLine;
      literal.uniform = uniformFor(variable.name, thisLine);
      literal.components.assign(typedColour, typedColour + 3);
      literal.written = true;
      variable.literals.push_back(literal);
      variable.components = literal.components;
      variables.push_back(variable);
      addSlots(variable, thisLine);
      shaderBody += "  " + line.name + " = " + literal.uniform + ";\n";
      shaderFunctions += "\n";
      continue;
    }

    if (line.kind == mathline::Kind::Declaration && line.hasInitialiser) {
      Variable variable;
      variable.declaredLine = thisLine;
      variable.name = line.name;
      variable.type = line.type;
      variable.latexName = mathline::NameToLatex(line.name);
      variable.kind = mathline::IsMultivectorType(line.type, signature) ? Kind::Multivector
                      : mathline::IsColorType(line.type)                ? Kind::Color
                                                                         : Kind::Real;
      variable.free = false;
      variables.push_back(variable);
      addSlots(variable, thisLine);

      // Its value is computed here; the variable itself is a global.
      if (ordinary && (variable.kind == Kind::Real || variable.kind == Kind::Multivector ||
                       variable.kind == Kind::Color)) {
        const std::string assignment = WithoutType(raw, line.type);
        const std::string computed =
            variable.kind == Kind::Multivector ? Widened(assignment, line.type) : assignment;
        shaderBody += "  " + computed + "\n";
        if (const std::size_t at = computed.find('='); at != std::string::npos) {
          std::string rhs = computed.substr(at + 1);
          if (const std::size_t comment = rhs.find("//"); comment != std::string::npos) {
            rhs = rhs.substr(0, comment);
          }
          const std::size_t first = rhs.find_first_not_of(" \t");
          const std::size_t last = rhs.find_last_not_of(" \t;");
          // Only at the top of the box: inside an `if` or a loop it is given by
          // how the box runs, not by its line alone.
          if (first != std::string::npos && last != std::string::npos && last >= first &&
              nesting[static_cast<std::size_t>(thisLine)].depthBefore == 0) {
            derivedInit[thisLine] = rhs.substr(first, last + 1 - first);
          }
        }
        shaderFunctions += "\n";
        continue;
      }

    }

    // `foo = 3.5;` -- a bare number on the right, which is a *fixed value*
    // rather than a rule, exactly the distinction `=` and `:=` already draw.
    // It gets a uniform of its own so it can be dragged where it governs.
    if (line.kind == mathline::Kind::Assignment && line.marks.size() == 1) {
      bool handled = false;
      for (Variable& variable : variables) {
        if (variable.name != line.name || variable.kind != Kind::Real) continue;
        Literal literal;
        literal.line = thisLine;
        literal.uniform = uniformFor(variable.name, thisLine);
        const std::size_t at = raw.find('=');
        literal.value =
            (at == std::string::npos) ? 0.0f : std::strtof(raw.c_str() + at + 1, nullptr);
        literal.written = true;
        variable.literals.push_back(literal);

        shaderBody += "  " + variable.name + " = " + literal.uniform + ";\n";
        shaderFunctions += "\n";
        handled = true;
        break;
      }
      if (handled) continue;
    }

    // Assigning to a multivector further down widens the same way a declaration
    // does: a value fits where it is put, whether that place is being made or
    // was made earlier.
    if (line.kind == mathline::Kind::Assignment) {
      bool widened = false;
      for (const Variable& variable : variables) {
        if (variable.name != line.name || variable.kind != Kind::Multivector) continue;
        shaderBody += "  " + Widened(raw, variable.type) + "\n";
        shaderFunctions += "\n";
        widened = true;
        break;
      }
      if (widened) continue;
    }

    // Anything else is passed through verbatim: it is either GLSL already, or
    // it is the user's mistake to see reported. In a viz it stays at the top,
    // where its functions -- and its three programs -- can see it: a constant,
    // a struct.
    if (!vizOf.empty()) {
      shaderFunctions += raw + "\n";
      shaderBody += "\n";
      continue;
    }
    shaderBody += "  " + raw + "\n";
    shaderFunctions += "\n";
  }

  // **A local is called by its function too**: `rotate45:s`, written `s` inside
  // `rotate45` only. Two functions' `s` are two variables -- and so are two `m`s
  // in one function's two blocks, the second `rotate45:m#2`, each written `m`
  // from its declaration to the end of its block.
  std::map<std::string, int> declaredSoFar;
  for (Variable& variable : variables) {
    if (!variable.local) continue;
    std::string within;
    int         from = 0;
    int         to = -1;
    if (const int span = SpanAt(spans, variable.declaredLine); span >= 0) {
      const Span& found = spans[static_cast<std::size_t>(span)];
      within = found.head.name;
      from = found.first;
      to = found.last;
    } else if (const int other = otherAt(variable.declaredLine); other >= 0) {
      within = otherNames[static_cast<std::size_t>(other)];
      from = otherSpans[static_cast<std::size_t>(other)].first;
      to = otherSpans[static_cast<std::size_t>(other)].second;
    }
    if (within.empty()) continue;
    const int many = ++declaredSoFar[within + ":" + variable.name];
    variable.spelled = variable.name;
    variable.name = within + ":" + variable.name + (many == 1 ? "" : "#" + std::to_string(many));
    // An argument is its whole function's; anything else, its block's.
    variable.spelledFrom = variable.argument ? from : variable.declaredLine;
    variable.spelledTo = variable.argument ? to : ScopeEnd(nesting, variable.declaredLine, to);
  }

  // --- what this box offers the canvas ------------------------------------
  //
  // Worked out whether or not the rest succeeds, so a mistake does not make a
  // box's names vanish -- a clash would then come and go with every edit.
  sharedFunctions_.clear();
  sharedValues_.clear();
  definedNames_.clear();
  const auto define = [this](const std::string& name) {
    if (std::find(definedNames_.begin(), definedNames_.end(), name) == definedNames_.end()) {
      definedNames_.push_back(name);
    }
  };
  if (shares) {
    for (const Span& span : spans) {
      SharedFunction fn;
      fn.name = span.head.name;
      fn.home = this;
      fn.declaration = mathline::GlslTypeName(span.head.returnType) + " " + span.head.name + "(" +
                       mathline::GlslTypeName(span.head.paramType) + " " +
                       span.head.paramName + ");";
      std::string text;
      for (int k = span.first; k <= span.last; ++k) {
        text += hoisted[static_cast<std::size_t>(k)] + "\n";
      }
      fn.text = text;
      glslops::Rewrite(text, &fn.text, nullptr);
      for (const Variable& variable : variables) {
        // The argument's knob is this box's reading of the function, not part of it.
        if (!variable.local || variable.argument || variable.declaredLine < span.first ||
            variable.declaredLine > span.last) {
          continue;
        }
        for (const Literal& literal : variable.literals) fn.uniforms.push_back(literal.uniform);
      }
      sharedFunctions_.push_back(std::move(fn));
      define(span.head.name);
    }
    // **A function of any other shape is shared too** -- called from any box,
    // drawn by none. Its declaration is its head, up to the bracket that closes
    // what it takes.
    for (std::size_t k = 0; k < otherSpans.size(); ++k) {
      const auto [first, last] = otherSpans[k];
      const std::string& head = lines[static_cast<std::size_t>(first)];
      const std::size_t  open = head.find('(');
      std::size_t        close = std::string::npos;
      int                depth = 0;
      for (std::size_t i = open; open != std::string::npos && i < head.size(); ++i) {
        if (head[i] == '(') ++depth;
        if (head[i] == ')' && --depth == 0) { close = i; break; }
      }
      if (close == std::string::npos) continue;   // a head over several lines: kept home
      SharedFunction fn;
      fn.name = otherNames[k];
      fn.home = this;
      const std::size_t start = head.find_first_not_of(" \t");
      std::string declaration = head.substr(start, close + 1 - start) + ";";
      glslops::Rewrite(declaration, &fn.declaration, nullptr);
      if (fn.declaration.empty()) fn.declaration = declaration;
      std::string text;
      for (int i = first; i <= last; ++i) text += hoisted[static_cast<std::size_t>(i)] + "\n";
      fn.text = text;
      glslops::Rewrite(text, &fn.text, nullptr);
      for (const Variable& variable : variables) {
        if (!variable.local || variable.declaredLine < first || variable.declaredLine > last) {
          continue;
        }
        for (const Literal& literal : variable.literals) fn.uniforms.push_back(literal.uniform);
      }
      sharedFunctions_.push_back(std::move(fn));
      define(otherNames[k]);
    }
    for (const Variable& variable : variables) {
      if (variable.local || variable.kind == Kind::Function) continue;
      define(variable.name);
      if (!variable.free) continue;   // derived: made by running this box
      if (variable.kind == Kind::Bool) continue;   // a switch is its own box's, for now
      SharedValue value;
      value.name = variable.name;
      value.home = this;
      if (variable.kind == Kind::Real && !variable.literals.empty()) {
        // What it is *given* where it is declared. A later `a = 0.9;` belongs
        // to this box's run of lines, which no other box runs.
        value.type = "float";
        value.uniform = variable.literals.front().uniform;
        value.init = value.uniform;
      } else if (variable.kind == Kind::Color && !variable.literals.empty()) {
        value.type = types::color::kName;
        value.uniform = variable.literals.front().uniform;
        value.init = value.uniform;
        value.width = 3;
      } else if (variable.kind == Kind::Multivector && !variable.literals.empty() &&
                 variable.literals.front().array) {
        const Literal& literal = variable.literals.front();
        value.type = variable.type;
        value.uniform = literal.uniform;
        value.width = static_cast<int>(literal.components.size());
        value.array = true;
        value.init = variable.type + "(";
        for (int i = 0; i < value.width; ++i) {
          value.init += (i == 0 ? "" : ", ") + literal.uniform + "[" + std::to_string(i) + "]";
        }
        value.init += ")";
      } else {
        continue;
      }
      sharedValues_.push_back(std::move(value));
    }

    // **A definition is shared; a computation is its box's own.** A derived
    // value given once, where it is declared at the top of its box, and never
    // assigned again is a name for an expression, as a function is. So it is
    // offered as that expression, and another box that reads it computes the
    // same thing. What its expression mentions in its own box has to be shared
    // too, and unchanged further down, or the two would differ: a free value,
    // a function, or a definition before it. What it mentions in another box
    // is checked across the canvas, in `Gather` -- whether this box offers it
    // does not depend on any other box.
    std::set<std::string> definitions;
    for (const SharedValue& value : sharedValues_) {
      if (reassigned.count(value.name) == 0) definitions.insert(value.name);
    }
    for (const SharedFunction& fn : sharedFunctions_) definitions.insert(fn.name);
    for (const Variable& variable : variables) {
      if (variable.local || variable.free || reassigned.count(variable.name) != 0) continue;
      const auto init = derivedInit.find(variable.declaredLine);
      if (init == derivedInit.end()) continue;
      bool defined = true;
      for (const std::string& word : Identifiers(init->second)) {
        const bool own =
            std::find(definedNames_.begin(), definedNames_.end(), word) != definedNames_.end();
        if (own && definitions.count(word) == 0) defined = false;
      }
      if (defined) definitions.insert(variable.name);
    }
    for (const Variable& variable : variables) {
      if (variable.local || variable.free || definitions.count(variable.name) == 0) continue;
      const auto given = derivedInit.find(variable.declaredLine);
      if (variable.kind == Kind::Function || given == derivedInit.end()) continue;
      SharedValue value;
      value.name = variable.name;
      value.home = this;
      value.type = mathline::GlslTypeName(variable.type);
      std::string init = given->second;
      glslops::Rewrite(init, &value.init, nullptr);
      if (value.init.empty()) value.init = init;
      sharedValues_.push_back(std::move(value));
    }
  }
  {
    std::string key;
    for (const SharedFunction& fn : sharedFunctions_) {
      key += fn.declaration + "|" + fn.text + "|";
      for (const std::string& uniform : fn.uniforms) key += uniform + ",";
      key += ";";
    }
    for (const SharedValue& value : sharedValues_) {
      key += value.name + "|" + value.type + "|" + value.init + "|" + value.uniform + ";";
    }
    for (const std::string& name : definedNames_) key += name + ",";
    key += saysAlgebra_ ? ("Cl" + std::to_string(saidAlgebra_.p) + std::to_string(saidAlgebra_.q) +
                           std::to_string(saidAlgebra_.r))
                        : std::string();
    if (key != sharedKey_ || sharedVersion_ == 0) {
      sharedKey_ = key;
      sharedVersion_ = NextSharedVersion();
    }
  }

  // --- what it takes from the canvas ---------------------------------------
  wanted_.clear();
  if (ordinary) {
    for (std::string& name : Identifiers(joined)) {
      if (std::find(definedNames_.begin(), definedNames_.end(), name) == definedNames_.end()) {
        wanted_.push_back(std::move(name));
      }
    }
  }
  ownNames_ = definedNames_;
  if (!shares) {
    // A viz defines no names on the canvas, but its own are still its own.
    for (std::string& name : vizglsl::FunctionNames(lines)) ownNames_.push_back(std::move(name));
    for (const Variable& variable : variables) ownNames_.push_back(variable.Spelled());
  }
  const Taken taken = Take(canvas, wanted_, this, ownNames_);
  derivedElsewhere_ = DerivedElsewhere(canvas, wanted_, this);
  passTypes_.clear();
  for (const Variable& variable : variables) {
    if ((variable.kind == Kind::Multivector || variable.kind == Kind::Color) &&
        std::find(passTypes_.begin(), passTypes_.end(), variable.type) == passTypes_.end()) {
      passTypes_.push_back(variable.type);
    }
  }
  importKey_ = KeyOf(canvas, taken, definedNames_, saysAlgebra_, derivedElsewhere_) +
               VizzesKey(functions_, canvas, importedSource_) + ExampleKey(canvas) +
               DrawnKey(canvas) + WindowKey(canvas);

  circularElsewhere_.clear();
  for (const std::string& name : derivedElsewhere_) {
    if (std::find(canvas.circular.begin(), canvas.circular.end(), name) != canvas.circular.end()) {
      circularElsewhere_.push_back(name);
    }
  }
  // Its own definitions, set with the imports -- but not one leaning on another
  // box's computation, which is an error on its own line, not at the top.
  std::vector<const SharedValue*> ownDefinitions;
  std::set<std::string>           unset(derivedElsewhere_.begin(), derivedElsewhere_.end());
  for (const SharedValue& value : sharedValues_) {
    bool leans = false;
    for (const std::string& word : Identifiers(value.init)) leans = leans || unset.count(word) != 0;
    if (leans) unset.insert(value.name);
    else ownDefinitions.push_back(&value);
  }
  std::string importSeed;
  std::string imports = WriteImports(taken.values, taken.functions, &importSeed, ownDefinitions);
  // And the knobs of the vizes it draws its functions with, declared once
  // however many of them read one.
  for (const Drawn& drawn : Needed(functions_, canvas, importedSource_)) {
    for (const Literal& knob : canvas.functionVizes.at(drawn.type + "@" + drawn.dw).knobs) {
      // Its own already, or taken already: declared once.
      bool had = std::any_of(imported_.begin(), imported_.end(),
                             [&](const Literal& was) { return was.uniform == knob.uniform; });
      for (const Variable& variable : variables) {
        for (const Literal& literal : variable.literals) had = had || literal.uniform == knob.uniform;
      }
      if (had) continue;
      Literal literal = knob;
      if (const auto now = canvas.vizKnobs.find(knob.uniform); now != canvas.vizKnobs.end()) {
        literal = now->second;
      }
      imported_.push_back(literal);
      if (literal.array) {
        imports += "uniform float " + literal.uniform + "[" +
                   std::to_string(literal.components.size()) + "];\n";
      } else {
        imports += std::string(literal.components.size() == 3 ? "uniform vec3 "
                                                              : "uniform float ") +
                   literal.uniform + ";\n";
      }
    }
  }
  for (std::string& type : clifford::TypesMentioned(importedSource_, signature)) {
    if (std::find(algebraTypes.begin(), algebraTypes.end(), type) == algebraTypes.end()) {
      algebraTypes.push_back(std::move(type));
    }
  }

  // --- what the canvas says about this box ---------------------------------
  const auto refuse = [&](int line, std::string message) {
    variables_ = std::move(variables);
    probed_.clear();
    glsl_.clear();
    state_ = State::Failed;
    error_ = {};
    error_.present = true;
    error_.line = line + 1;
    error_.message = std::move(message);
  };
  if (saysAlgebra_ && canvas.algebraClash) {
    refuse(algebraLine_,
           "another box names a different algebra -- a canvas works in one");
    return;
  }
  for (const std::string& name : definedNames_) {
    if (std::find(canvas.duplicated.begin(), canvas.duplicated.end(), name) ==
        canvas.duplicated.end()) {
      continue;
    }
    int at = 0;
    for (const Span& span : spans) {
      if (span.head.name == name) at = span.first;
    }
    for (const Variable& variable : variables) {
      if (variable.name == name && !variable.local) { at = variable.declaredLine; break; }
    }
    refuse(at, "`" + name + "` is also defined in another box -- a name means one thing on a canvas");
    return;
  }

  // A sampler box has no variables and wants none either: what it produces is a
  // spread of points for somebody else's function to be fed from. It is the
  // same shape as a viz's `shape` -- a compute shader writing into a buffer
  // through an atomic counter -- because a spread of points is geometry.
  if (!samplerType_.empty()) {
    variables_.clear();
    probed_.clear();
    functions_.clear();
    samplerStride_ = std::min(ComponentCount(samplerType_, signature), kMaxStride);
    samplerCount_ = std::clamp(samplerCount_, 1, kMaxSamples);

    std::string sampleBody = shaderBody;
    glslops::Rewrite(shaderBody, &sampleBody, nullptr);

    int head = 0;
    glslSample_ = SamplerPrologue(samplerType_, samplerCount_, samplerStride_, signature,
                                  algebraTypes, &head) +
                  sampleBody + "}\n";
    glslLines_ = {head, head, static_cast<int>(lines.size())};
    glsl_.clear();
    state_ = State::Shading;
    error_ = {};
    return;
  }


  // **A viz's three programs are made from the lines as this build made them**:
  // its functions hoisted, with their knobs behind the same uniforms the box's
  // own shader has, and every line that gives a value at the top moved into the
  // top of each program's `main`, after what the sketch shares.
  const auto assembleViz = [&]() {
    const auto split = [&](const std::string& text) {
      std::vector<std::string> out;
      std::size_t              from = 0;
      while (from < text.size()) {
        const std::size_t end = text.find('\n', from);
        out.push_back(text.substr(from, (end == std::string::npos ? text.size() : end) - from));
        if (end == std::string::npos) break;
        from = end + 1;
      }
      out.resize(lines.size());
      return out;
    };
    std::string run;
    for (const std::string& line : split(shaderBody)) {
      if (line.find_first_not_of(" \t") != std::string::npos) run += line + "\n";
    }
    std::string runRewritten = run;
    glslops::Rewrite(run, &runRewritten, nullptr);
    // The box's own knobs, and its values -- globals, as in its shader.
    std::string declared;
    for (const Variable& variable : variables) {
      for (const Literal& literal : variable.literals) {
        if (literal.array) {
          declared += "uniform float " + literal.uniform + "[" +
                      std::to_string(literal.components.size()) + "];\n";
        } else {
          declared += std::string(variable.kind == Kind::Color ? "uniform vec3 " : "uniform float ") +
                      literal.uniform + ";\n";
        }
      }
      if (variable.local) continue;
      if (variable.kind == Kind::Real) declared += "float " + variable.name + ";\n";
      else if (variable.kind == Kind::Bool) declared += "bool " + variable.name + ";\n";
      else if (variable.kind == Kind::Color) declared += "Color " + variable.name + ";\n";
      else if (variable.kind == Kind::Multivector) declared += variable.type + " " + variable.name + ";\n";
    }
    // A model's lines are kept from the box's own shader, which cannot read
    // them; the viz's build is what knows what they mean.
    std::vector<std::string> made = split(shaderFunctions);
    for (std::size_t i = 0; i < made.size(); ++i) {
      if (modelLine[i]) made[i] = lines[i];
    }
    // Lit where the window has depth: the two built-in spaces, and a declared
    // window of three dimensions.
    bool lit = vizIn == "Space" || vizIn == "Spacetime";
    for (const WindowDecl& w : canvas.windows) lit = lit || (w.name == vizIn && w.dims == 3);
    viz_ = vizglsl::Assemble(made, vizOf, vizIn, signature, algebraTypes, lit, imports + declared,
                             importSeed + runRewritten);
    if (!viz_.error.empty()) {
      variables_ = std::move(variables);
      fail(viz_.errorLine, viz_.error);
      return false;
    }
    vizLines_ = {viz_.bodyAt, viz_.bodyAt, static_cast<int>(lines.size()), viz_.sharedAt,
                 viz_.bodyAt};
    vizGlsl_ = viz_.compute + viz_.vertex + viz_.fragment;
    return true;
  };

  // A box of nothing but function definitions is still a box worth building:
  // it defines machines, and a machine can be fed and drawn even though it
  // declares no value of its own. A viz with neither is only its programs.
  if (variables.empty() && functions_.empty() && !vizOf.empty()) {
    variables_.clear();
    probed_.clear();
    glsl_.clear();
    if (!assembleViz()) return;
    error_ = {};
    state_ = (running && vizGlsl_ == runningViz) ? State::ShaderReady : State::Shading;
    return;
  }
  if (variables.empty() && functions_.empty()) {
    variables_.clear();
    state_ = State::Empty;
    // A box with nothing in it should be holding nothing.
    glsl_.clear();
    probed_.clear();
    return;
  }

  // The operators go first. GLSL has none to overload, so `a * b` is rewritten
  // into `gp(a, b)` -- which needs no types, because GLSL resolves the overload
  // itself. Line breaks survive it, so a driver diagnostic still lands on the
  // line the user wrote.
  std::string rewritten = shaderBody;
  glslops::Rewrite(shaderBody, &rewritten, nullptr);
  std::string functions = shaderFunctions;
  glslops::Rewrite(shaderFunctions, &functions, nullptr);

  functionNames_.clear();
  for (const Variable& variable : variables) {
    if (variable.kind == Kind::Function) functionNames_.push_back(variable.name);
  }
  probed_.clear();
  for (const Variable& variable : variables) {
    if (!variable.free && !variable.local && variable.kind == Kind::Real) {
      probed_.push_back(variable.name);
    }
  }

  // The value each variable is *given* where it is declared, set before the
  // modes that return early, so a curve or a field has the numbers its
  // functions were written against.
  std::string seed;
  for (const Variable& variable : variables) {
    // A local is set where its function declares it, and there is no global
    // of that name out here to set.
    if ((variable.kind == Kind::Real || variable.kind == Kind::Color) &&
        !variable.literals.empty() && !variable.local) {
      seed += "  " + variable.name + " = " + variable.literals.front().uniform + ";\n";
    } else if (variable.kind == Kind::Bool && !variable.literals.empty() && !variable.local) {
      seed += "  " + variable.name + " = (" + variable.literals.front().uniform + " != 0.0);\n";
    }
  }

  // Then what other boxes share, and this box's own definitions, like
  // everything else a drawing is made from -- after the knobs, which a
  // definition from another box may read.
  seed = seed + importSeed;

  int prologueLines = 0;
  int functionsAt = 0;
  int sharedAt = 0;
  const bool complex = joined.find(types::complexnum::kName) != std::string::npos ||
                       importedSource_.find(types::complexnum::kName) != std::string::npos;
  const bool colour = joined.find(types::color::kName) != std::string::npos ||
                      importedSource_.find(types::color::kName) != std::string::npos;
  // --- the trace -------------------------------------------------------------
  //
  // After each line, what every value in scope is at that point: at the top
  // while the box reports, and in each function while it runs once at its
  // example input (a traced copy of it, below). It rides on the end of the line
  // rather than on a line of its own, so the line numbering a diagnostic depends
  // on is untouched -- and only where a statement is finished (SpotsIn). A line inside
  // a loop keeps its reals' every pass as well, up to `sbPassCap` of them, one
  // pass after another so that only as many as are shown need reading.
  const int lineCount = static_cast<int>(lines.size());
  const int slotCount = static_cast<int>(liveFrom.size());
  tracedSlots_.clear();
  slotVariable_.clear();
  slotFunction_.clear();
  for (const Slot& slot : liveFrom) {
    tracedSlots_.emplace_back(slot.owner, slot.component);
    slotVariable_.push_back(slot.variable);
    slotFunction_.push_back(slot.function);
  }
  tracedLines_ = lineCount;
  trace_.clear();
  passLines_.clear();
  passSlots_ = 0;
  mainRow_.assign(static_cast<std::size_t>(lineCount), -1);
  functionRow_.assign(static_cast<std::size_t>(lineCount), -1);
  functionEnd_.assign(functions_.size(), -1);

  std::vector<std::string>     bodyText = SplitLines(rewritten, lineCount);
  const std::vector<std::string> functionText = SplitLines(functions, lineCount);
  const std::vector<LineShape> bodyShape = ShapesOf(SplitLines(shaderBody, lineCount));
  const std::vector<LineShape> functionShape = ShapesOf(SplitLines(shaderFunctions, lineCount));

  // The top (-1), and each function that runs at its example input.
  struct Region {
    int               function = -1;
    int               first = 0;
    int               last = 0;
    Spots             spots;
    std::vector<char> loop;
  };
  std::vector<Region> regions;
  if (lineCount > 0) {
    regions.push_back({-1, 0, lineCount - 1, SpotsIn(bodyShape, 0, lineCount - 1),
                       LoopLines(bodyShape, 0, lineCount - 1)});
  }
  for (const auto& [function, call] : exampleCalls) {
    const Function& fn = functions_[static_cast<std::size_t>(function)];
    regions.push_back({function, fn.firstLine, fn.lastLine,
                       SpotsIn(functionShape, fn.firstLine, fn.lastLine),
                       LoopLines(functionShape, fn.firstLine, fn.lastLine)});
  }
  const auto inScope = [&](const Slot& slot, int function, int k) {
    return slot.function == function && slot.line <= k && k <= slot.scopeEnd;
  };
  // 1 after the line, 2 before it (a function's `return`), 0 not at all: not on
  // a signature, where nothing is in scope yet, nor after a function's last
  // brace, which is outside it.
  const auto spotAt = [&](const Region& region, int k) {
    const std::size_t at = static_cast<std::size_t>(k);
    if (region.function >= 0 && k == region.first) return 0;
    if (region.function >= 0 && region.spots.before[at] != 0) return 2;
    if (region.function >= 0 && k == region.last) return 0;
    return region.spots.after[at] != 0 ? 1 : 0;
  };
  // **A value given once is kept once.** Most of a box's values are declared
  // and never written again, and keeping every one of them on every line made
  // a long function's traced copy thousands of writes, which the driver took a
  // second to compile. Such a value is kept on the first row it is in scope on,
  // and read from there on every later one -- once that row has run. With an
  // `out` parameter anywhere a call could write anything, so nothing is.
  bool outParameters = false;
  for (const std::string* source : {&rewritten, &functions, &importedSource_}) {
    for (const std::string& line : SplitLines(*source, 0)) {
      std::string probe = line.substr(0, CommentAt(line));
      outParameters = outParameters || RenameFirst(&probe, "out", "") || RenameFirst(&probe, "inout", "");
    }
  }
  // **Inside a loop**, though, the row it is kept on runs every pass, and a
  // later row that does not run with it -- in a block of its own, or after a
  // `break`, `continue` or `return` -- would be read alongside a later pass than
  // its own. The first such row keeps the value as well, and the rows that run
  // whenever it does read it from there.
  slotOnce_.assign(static_cast<std::size_t>(slotCount), -1);
  readFrom_.assign(static_cast<std::size_t>(slotCount) * static_cast<std::size_t>(lineCount), -1);
  for (int i = 0; i < slotCount && !outParameters; ++i) {
    const Slot& slot = liveFrom[static_cast<std::size_t>(i)];
    const auto  region = std::find_if(regions.begin(), regions.end(), [&](const Region& r) {
      return r.function == slot.function;
    });
    if (region == regions.end()) continue;
    const std::vector<std::string>& text = slot.function < 0 ? bodyText : functionText;
    const int end = std::min(slot.scopeEnd, region->last);
    int       first = -1;
    bool      again = false;
    for (int k = std::max(slot.line, region->first); k <= end && !again; ++k) {
      if (first < 0) {
        if (spotAt(*region, k) != 0) first = k;
        continue;
      }
      again = Writes(text[static_cast<std::size_t>(k)], slot.owner);
    }
    if (first < 0 || again) continue;
    slotOnce_[static_cast<std::size_t>(i)] = first;
    int* from = &readFrom_[static_cast<std::size_t>(i) * static_cast<std::size_t>(lineCount)];
    // How deep in braces a row's capture runs: after the line, so inside a
    // block the line opens -- or, before a `return`, where the line starts.
    const std::vector<LineShape>& shape = slot.function < 0 ? bodyShape : functionShape;
    const auto capturedAt = [&](int k) {
      const LineShape& line = shape[static_cast<std::size_t>(k)];
      int              depth = line.depthBefore;
      if (spotAt(*region, k) == 2) return depth;
      for (const char c : line.code) depth += c == '{' ? 1 : c == '}' ? -1 : 0;
      return depth;
    };
    // The row each open block keeps it on, by depth. A row in the same block,
    // with nothing that jumps between, runs exactly when that one does.
    const bool         looped = region->loop[static_cast<std::size_t>(first)] != 0;
    std::map<int, int> kept{{capturedAt(first), first}};
    for (int k = first + 1; k <= end; ++k) {
      const LineShape& line = shape[static_cast<std::size_t>(k)];
      kept.erase(kept.upper_bound(line.depthLow), kept.end());   // blocks closed
      if (spotAt(*region, k) == 0) continue;
      if (!looped) {
        from[k] = first;
        continue;
      }
      const int depth = capturedAt(k);
      if (Jumps(line.code)) {
        kept.clear();
        kept[depth] = k;
      } else if (const auto there = kept.find(depth); there != kept.end()) {
        from[k] = there->second;
      } else {
        kept[depth] = k;
      }
    }
  }
  const auto keptAt = [&](int i, int k) {
    return readFrom_[static_cast<std::size_t>(i) * static_cast<std::size_t>(lineCount) +
                     static_cast<std::size_t>(k)] < 0;
  };
  // A row is shared by the top and the function the line is in, each writing
  // its own slots -- so each has its own float saying that it ran.
  const int rowWidth = slotCount + 2;

  for (const Region& region : regions) {
    for (int k = region.first; k <= region.last; ++k) {
      if (region.loop[static_cast<std::size_t>(k)] == 0 || spotAt(region, k) == 0) continue;
      PassLine pass;
      pass.line = k;
      pass.function = region.function;
      for (int i = 0; i < slotCount; ++i) {
        const Slot& slot = liveFrom[static_cast<std::size_t>(i)];
        // A multivector's or colour's passes only where something can show them.
        const bool shown = slot.component < 0 ||
                           canvas.drawnTypes.count(variables[static_cast<std::size_t>(slot.variable)].type) != 0;
        if (shown && inScope(slot, region.function, k) && keptAt(i, k)) pass.slots.push_back(i);
      }
      if (pass.slots.empty()) continue;
      pass.count = static_cast<int>(passLines_.size());
      pass.first = passSlots_;
      passSlots_ += static_cast<int>(pass.slots.size()) + 1;   // and which pass it was
      passLines_.push_back(std::move(pass));
    }
  }
  const int rowsEnd = lineCount * rowWidth;
  passesAt_ = rowsEnd + static_cast<int>(passLines_.size());

  // A function is traced in **a copy of its own**, `sbTraced_f`, called only
  // while the box reports: the one that draws the picture runs every pixel of
  // every frame, and is left exactly as it was written.
  // **A loop with more passes than are kept is sampled across all of them**, not
  // cut off after the first: a reservoir, so each pass is as likely to be kept as
  // any other, and hashed rather than random, so the same passes are kept every
  // time and a knob being dragged does not shuffle them. Where a pass lands says
  // nothing about which it was, so its number is kept with it.
  std::string traceGlobals =
      "uniform int sbPassCap; int sbPassAt(int c) { if (c < sbPassCap) return c;"
      " uint h = uint(c) * 747796405u + 2891336453u;"
      " h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u; h = (h >> 22u) ^ h;"
      " int j = int(h % uint(c + 1)); return j < sbPassCap ? j : -1; }";
  std::string bodyResets;       // a loop that runs no passes this time has none
  std::string functionResets;
  std::string copies;
  std::size_t nextPass = 0;
  for (const Region& region : regions) {
    const bool               top = region.function < 0;
    std::vector<std::string> copy;
    if (!top) {
      copy.assign(functionText.begin() + region.first, functionText.begin() + region.last + 1);
    }
    std::vector<int>& rows = top ? mainRow_ : functionRow_;
    int               row = -1;
    for (int k = region.first; k <= region.last; ++k) {
      const std::size_t at = static_cast<std::size_t>(k);
      std::string&      text = top ? bodyText[at] : copy[at - static_cast<std::size_t>(region.first)];
      const int         spot = spotAt(region, k);
      std::string       capture;
      if (spot != 0) {
        row = k;
        capture += " sbTrace[" + std::to_string(k * rowWidth + slotCount + (top ? 0 : 1)) + "] = 1.0;";
        for (int i = 0; i < slotCount; ++i) {
          const Slot& slot = liveFrom[static_cast<std::size_t>(i)];
          if (!inScope(slot, region.function, k) || !keptAt(i, k)) continue;
          capture += " sbTrace[" + std::to_string(k * rowWidth + i) + "] = " + slot.expression + ";";
        }
        if (nextPass < passLines_.size() && passLines_[nextPass].line == k &&
            passLines_[nextPass].function == region.function) {
          const PassLine&   pass = passLines_[nextPass++];
          const std::string counter = "sbPass" + std::to_string(pass.count);
          const std::string countAt = std::to_string(rowsEnd + pass.count);
          traceGlobals += " int " + counter + " = 0;";
          const std::string kept = "sbAt" + std::to_string(pass.count);
          // Where this pass's run starts, worked out once rather than per number.
          std::string keep = " " + kept + " = " + std::to_string(passesAt_ + pass.first) + " + " +
                             kept + " * " + std::to_string(passSlots_) + ";";
          for (std::size_t j = 0; j <= pass.slots.size(); ++j) {
            keep += " sbTrace[" + kept + " + " + std::to_string(j) + "] = " +
                    (j < pass.slots.size()
                         ? liveFrom[static_cast<std::size_t>(pass.slots[j])].expression
                         : "float(" + counter + ")") +
                    ";";
          }
          capture += " int " + kept + " = sbPassAt(" + counter + "); if (" + kept + " >= 0) {" + keep +
                     " } " + counter + "++; sbTrace[" + countAt + "] = float(" + counter + ");";
          (top ? bodyResets : functionResets) += " sbTrace[" + countAt + "] = 0.0;";
        }
      }
      rows[at] = row;
      if (capture.empty()) continue;
      // At the top, guarded, because the same shader draws the picture: without
      // this every pixel of every frame would be racing to write the trace.
      const std::string wrapped = top ? " if (sbMode == 1) {" + capture + " }" : capture;
      if (spot == 2) {
        text = wrapped + " " + text;
      } else if (const std::size_t comment = CommentAt(text); comment != std::string::npos) {
        // Before a comment on the line, which would otherwise swallow it.
        text.insert(comment, wrapped.substr(1) + " ");
      } else {
        text += wrapped;
      }
    }
    if (top) continue;
    functionEnd_[static_cast<std::size_t>(region.function)] = row;
    const std::string& name = functions_[static_cast<std::size_t>(region.function)].name;
    if (!copy.empty() && RenameFirst(&copy.front(), name, "sbTraced_" + name)) {
      for (const std::string& line : copy) copies += line + "\n";
    }
  }
  traceGlobals += "\n";
  if (!bodyResets.empty()) seed += "  if (sbMode == 1) {" + bodyResets + " }\n";
  std::string exampleRuns = functionResets;
  for (const auto& [function, call] : exampleCalls) exampleRuns += " sbTraced_" + call + ";";

  std::string traced;
  for (const std::string& line : bodyText) traced += line + "\n";

  const std::string head =
      ShaderPrologue(variables, signature, algebraTypes,
                     vizglsl::Stubs() + imports, functions + copies,
                     seed, functionNames_, functions_, complex, colour, canvas, importedSource_,
                     traceGlobals, &prologueLines, &functionsAt, &sharedAt);
  // The box's lines appear twice: hoisted above main, and again inside it. The
  // traced copies come after its functions, outside both: a mistake in one is
  // the same mistake already reported on the box's own line.
  glslLines_ = {functionsAt, prologueLines, static_cast<int>(lines.size()), sharedAt,
                functionsAt};

  glsl_ = head + traced + ProbeEpilogue(probed_, functions_, signature, exampleRuns);
  if (!vizOf.empty() && !assembleViz()) return;

  variables_ = std::move(variables);
  // **A number typed in is not a reason to compile.** Every number a variable is
  // given is a uniform, so an edit that changed only those numbers assembles
  // exactly the shader already running -- and the new numbers reach it as
  // uniforms on the next frame, which is what a knob does too. Compiling it
  // again would be a fifth of a second of nothing on a box with an algebra in it.
  if (running && glsl_ == runningGlsl && vizGlsl_ == runningViz) {
    state_ = State::ShaderReady;
    error_ = {};
    return;
  }
  // There is one language. A box is GLSL, and the host compiles it on the
  // thread that owns the graphics context -- which is what Shading means.
  state_ = State::Shading;
  error_ = {};
}

int Program::FunctionAt(int line) const {
  if (functions_.empty()) return -1;
  // Out of range means the end -- which is where a box nobody has touched is
  // read from, and for a box that is nothing but a definition that is inside it.
  const int at = (line < 0) ? std::max(0, tracedLines_ - 1) : line;
  for (std::size_t i = 0; i < functions_.size(); ++i) {
    if (functions_[i].Spans(at)) return static_cast<int>(i);
  }
  return -1;
}

void Program::ShaderCompiled(bool ok, const std::string& log, bool viz) {
  if (state_ != State::Shading) return;
  if (ok) {
    state_ = State::ShaderReady;
    error_ = {};
    return;
  }

  state_ = State::Failed;
  error_ = compiler::ParseGlslLog(log, viz ? vizLines_ : glslLines_);

  // **A derived value is not shared**, and the driver can only say the name is
  // undeclared -- true, and no help. So a complaint about a name another box
  // works out says why it is missing.
  const auto missing = [](const std::string& message, const std::string& name) {
    std::string lower = message;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower.find("undeclared") == std::string::npos &&
        lower.find("undefined") == std::string::npos) {
      return false;
    }
    for (std::size_t at = message.find(name); at != std::string::npos;
         at = message.find(name, at + 1)) {
      const std::size_t after = at + name.size();
      const auto word = [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
      };
      if ((at == 0 || !word(message[at - 1])) &&
          (after >= message.size() || !word(message[after]))) {
        return true;
      }
    }
    return false;
  };
  for (const std::string& name : derivedElsewhere_) {
    if (!missing(error_.message, name)) continue;
    error_.message = "`" + name +
                     "` is not shared: its box works it out by running -- it is assigned again, "
                     "or given inside an `if` or a loop, or from something that is -- and only "
                     "a definition, a value given once where it is declared, is shared";
    if (std::find(circularElsewhere_.begin(), circularElsewhere_.end(), name) !=
        circularElsewhere_.end()) {
      error_.message = "`" + name + "` is defined, through other boxes, in terms of itself";
    }
    break;
  }
}

void Program::SetProbedValues(const std::vector<float>& values) {
  if (state_ != State::ShaderReady) return;
  // Walked in the same order probed_ was built in, so the n-th pixel is the
  // n-th derived real.
  std::size_t index = 0;
  for (Variable& variable : variables_) {
    if (variable.free || variable.local || variable.kind != Kind::Real) continue;
    if (index >= values.size()) break;
    if (std::isfinite(values[index])) {
      variable.value = values[index];
      variable.known = true;
    }
    ++index;
  }
}

void Program::Restore(std::vector<std::pair<std::string, float>> values) {
  restore_ = std::move(values);
}

const Literal* Program::FindLiteral(const std::string& uniform) const {
  for (const Variable& variable : variables_) {
    for (const Literal& literal : variable.literals) {
      if (literal.uniform == uniform) return &literal;
    }
  }
  // A knob another box owns, read here because this box uses what it moves.
  for (const Literal& literal : imported_) {
    if (literal.uniform == uniform) return &literal;
  }
  return nullptr;
}

void Program::SetValue(std::size_t index, float value, int atLine) {
  if (index >= variables_.size()) return;
  Variable& variable = variables_[index];
  if (variable.kind != Kind::Real && variable.kind != Kind::Bool) return;

  // The literal responsible for what is being looked at is the one that moves.
  const int which = variable.GoverningLiteral(atLine);
  if (which < 0) return;
  variable.literals[static_cast<std::size_t>(which)].value = value;
  variable.value = value;
}

void Program::SetComponents(std::size_t index, const std::vector<float>& parts, int atLine) {
  if (index >= variables_.size()) return;
  Variable& variable = variables_[index];
  if (variable.kind != Kind::Color && variable.kind != Kind::Multivector &&
      variable.kind != Kind::Point) {
    return;
  }
  const int which = variable.GoverningLiteral(atLine);
  if (which < 0) return;
  Literal& literal = variable.literals[static_cast<std::size_t>(which)];
  if (literal.components.size() != parts.size()) return;
  literal.components = parts;
  variable.components = parts;
}

int Program::TraceFloats(int passes) const {
  if (tracedSlots_.empty() && passLines_.empty()) return 0;
  return passesAt_ + std::clamp(passes, 0, kMaxPasses) * passSlots_;
}

void Program::TakeTrace(std::vector<float> values) { trace_ = std::move(values); }

void Program::ApplyTrace(int line, int passes, bool functionsWithoutCaret, int peek,
                         int peekLine) {
  for (Variable& variable : variables_) variable.passes.clear();
  const int slots = static_cast<int>(tracedSlots_.size());
  const int width = slots + 2;   // and whether the row ran, at the top and in a function
  if (slots == 0 || tracedLines_ == 0) return;
  if (static_cast<int>(trace_.size()) < tracedLines_ * width) return;
  if (static_cast<int>(slotVariable_.size()) != slots ||
      static_cast<int>(slotOnce_.size()) != slots ||
      readFrom_.size() != static_cast<std::size_t>(slots) * static_cast<std::size_t>(tracedLines_) ||
      static_cast<int>(mainRow_.size()) != tracedLines_) {
    return;
  }

  // Off the end -- and a box nobody has touched -- is read at the end, which is
  // what the whole block came to. A function is read where the caret is in it,
  // and with no caret at its return. A name being pointed at is read where it is
  // pointed at, and nothing else is.
  const auto lineOf = [&](int variable) { return peek >= 0 && variable == peek ? peekLine : line; };
  const auto caretAt = [&](int readLine) { return readLine >= 0 && readLine < tracedLines_; };
  const auto rowOf = [&](int function, int readLine) {
    const bool caret = caretAt(readLine);
    if (function < 0) return mainRow_[static_cast<std::size_t>(caret ? readLine : tracedLines_ - 1)];
    if (function >= static_cast<int>(functions_.size())) return -1;
    if (caret) {
      return functions_[static_cast<std::size_t>(function)].Spans(readLine)
                 ? functionRow_[static_cast<std::size_t>(readLine)]
                 : -1;
    }
    return functionsWithoutCaret ? functionEnd_[static_cast<std::size_t>(function)] : -1;
  };
  const auto variableOf = [&](int slot) -> Variable* {
    const int index = slotVariable_[static_cast<std::size_t>(slot)];
    if (index < 0 || index >= static_cast<int>(variables_.size())) return nullptr;
    Variable& variable = variables_[static_cast<std::size_t>(index)];
    return variable.Spelled() == tracedSlots_[static_cast<std::size_t>(slot)].first ? &variable
                                                                                    : nullptr;
  };
  // The row a slot is read from at a row: its own, or the one a value given
  // once was kept on for it.
  const auto sourceOf = [&](int slot, int row) {
    if (row < 0 || row >= tracedLines_) return row;
    const int from = readFrom_[static_cast<std::size_t>(slot) * static_cast<std::size_t>(tracedLines_) +
                               static_cast<std::size_t>(row)];
    return from >= 0 ? from : row;
  };
  for (int i = 0; i < slots; ++i) {
    Variable* variable = variableOf(i);
    if (variable == nullptr) continue;
    const int function = slotFunction_[static_cast<std::size_t>(i)];
    const int row = rowOf(function, lineOf(slotVariable_[static_cast<std::size_t>(i)]));
    // A value given once is read from the row it was kept on.
    const int from = sourceOf(i, row);
    float     value = std::numeric_limits<float>::quiet_NaN();
    const bool inScope = variable->scopeEnd < 0 || row <= variable->scopeEnd;
    const int  ran = row * width + slots + (function < 0 ? 0 : 1);
    if (row >= 0 && from <= row && inScope && std::isfinite(trace_[static_cast<std::size_t>(ran)])) {
      value = trace_[static_cast<std::size_t>(from * width + i)];
    }
    if (!std::isfinite(value)) {
      // A derived local of a function not being read, or not reached, has
      // nothing to show. A knob still has its own number.
      if (function >= 0 && !variable->free) variable->known = false;
      continue;
    }
    const int component = tracedSlots_[static_cast<std::size_t>(i)].second;
    if (component < 0) {
      variable->value = value;
    } else {
      // A multivector is a fixed, short list of numbers rather than one.
      if (static_cast<int>(variable->components.size()) <= component) {
        variable->components.resize(static_cast<std::size_t>(component) + 1, 0.0f);
      }
      variable->components[static_cast<std::size_t>(component)] = value;
    }
    variable->known = true;
  }

  // **Every pass of a loop**, at the line being read, in the order they ran: a
  // real's numbers, or a multivector's or colour's, one pass after another.
  if (passes <= 1) return;
  // A value given once in the loop has its passes on the line it was given on.
  for (const PassLine& pass : passLines_) {
    const std::size_t countAt = static_cast<std::size_t>(tracedLines_ * width + pass.count);
    if (countAt >= trace_.size() || !std::isfinite(trace_[countAt])) continue;
    const int count = std::min({static_cast<int>(trace_[countAt]), passes, kMaxPasses});
    const std::size_t numberAt = static_cast<std::size_t>(passesAt_ + pass.first) + pass.slots.size();
    if (numberAt + static_cast<std::size_t>(std::max(count - 1, 0) * passSlots_) >= trace_.size()) continue;
    // Kept where the sampling put them, so sorted back into the order they ran.
    std::vector<int> order(static_cast<std::size_t>(count));
    for (int p = 0; p < count; ++p) order[static_cast<std::size_t>(p)] = p;
    std::sort(order.begin(), order.end(), [&](int a, int b) {
      return trace_[numberAt + static_cast<std::size_t>(a * passSlots_)] <
             trace_[numberAt + static_cast<std::size_t>(b * passSlots_)];
    });
    for (std::size_t j = 0; j < pass.slots.size(); ++j) {
      const int slot = pass.slots[j];
      const int readLine = lineOf(slotVariable_[static_cast<std::size_t>(slot)]);
      if (!caretAt(readLine)) continue;
      const int row = rowOf(pass.function, readLine);
      if (row < pass.line || sourceOf(slot, row) != pass.line) continue;
      Variable* variable = variableOf(slot);
      if (variable == nullptr || !variable->known) continue;
      if (variable->scopeEnd >= 0 && row > variable->scopeEnd) continue;
      const auto passAt = [&](int p) {
        return trace_[static_cast<std::size_t>(passesAt_ + p * passSlots_ + pass.first) + j];
      };
      const int component = tracedSlots_[static_cast<std::size_t>(slot)].second;
      if (component < 0) {
        for (const int p : order) variable->passes.push_back(passAt(p));
        continue;
      }
      const std::size_t parts = variable->components.size();
      if (static_cast<std::size_t>(component) >= parts) continue;
      if (variable->passes.size() != order.size() * parts) {
        variable->passes.assign(order.size() * parts, std::numeric_limits<float>::quiet_NaN());
      }
      for (std::size_t q = 0; q < order.size(); ++q) {
        variable->passes[q * parts + static_cast<std::size_t>(component)] = passAt(order[q]);
      }
    }
  }
}

const std::string& Program::glslVertexSource() const {
  static const std::string source = kVertexShader;
  return source;
}

}  // namespace sb::mathprogram
