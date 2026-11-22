#include "calibrate.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace sb::calibrate {
namespace {

using M3 = std::array<double, 9>;

// --- small linear algebra ------------------------------------------------------

// The eigenvector of a symmetric n-by-n matrix with the smallest eigenvalue, by
// Jacobi's rotations: slow in n, and n is 12.
std::vector<double> SmallestEigenvector(std::vector<double> a, int n) {
  std::vector<double> v(static_cast<std::size_t>(n * n), 0.0);
  for (int i = 0; i < n; ++i) v[static_cast<std::size_t>(i * n + i)] = 1.0;
  const auto at = [n](std::vector<double>& m, int r, int c) -> double& {
    return m[static_cast<std::size_t>(r * n + c)];
  };
  for (int sweep = 0; sweep < 100; ++sweep) {
    double off = 0.0;
    for (int p = 0; p < n; ++p) {
      for (int q = p + 1; q < n; ++q) off += at(a, p, q) * at(a, p, q);
    }
    if (off < 1e-22) break;
    for (int p = 0; p < n; ++p) {
      for (int q = p + 1; q < n; ++q) {
        const double apq = at(a, p, q);
        if (std::fabs(apq) < 1e-300) continue;
        const double theta = (at(a, q, q) - at(a, p, p)) / (2.0 * apq);
        const double t = (theta >= 0.0 ? 1.0 : -1.0) /
                         (std::fabs(theta) + std::sqrt(theta * theta + 1.0));
        const double c = 1.0 / std::sqrt(t * t + 1.0);
        const double s = t * c;
        for (int k = 0; k < n; ++k) {
          const double akp = at(a, k, p), akq = at(a, k, q);
          at(a, k, p) = c * akp - s * akq;
          at(a, k, q) = s * akp + c * akq;
        }
        for (int k = 0; k < n; ++k) {
          const double apk = at(a, p, k), aqk = at(a, q, k);
          at(a, p, k) = c * apk - s * aqk;
          at(a, q, k) = s * apk + c * aqk;
        }
        for (int k = 0; k < n; ++k) {
          const double vkp = at(v, k, p), vkq = at(v, k, q);
          at(v, k, p) = c * vkp - s * vkq;
          at(v, k, q) = s * vkp + c * vkq;
        }
      }
    }
  }
  int smallest = 0;
  for (int i = 1; i < n; ++i) {
    if (at(a, i, i) < at(a, smallest, smallest)) smallest = i;
  }
  std::vector<double> out(static_cast<std::size_t>(n));
  for (int k = 0; k < n; ++k) out[static_cast<std::size_t>(k)] = at(v, k, smallest);
  return out;
}

// Solves the n-by-n system a x = b in place, by elimination with pivoting.
bool SolveLinear(std::vector<double> a, std::vector<double>* b, int n) {
  std::vector<double>& x = *b;
  for (int c = 0; c < n; ++c) {
    int pivot = c;
    for (int r = c + 1; r < n; ++r) {
      if (std::fabs(a[static_cast<std::size_t>(r * n + c)]) >
          std::fabs(a[static_cast<std::size_t>(pivot * n + c)])) {
        pivot = r;
      }
    }
    if (std::fabs(a[static_cast<std::size_t>(pivot * n + c)]) < 1e-300) return false;
    for (int k = 0; k < n; ++k) std::swap(a[static_cast<std::size_t>(c * n + k)], a[static_cast<std::size_t>(pivot * n + k)]);
    std::swap(x[static_cast<std::size_t>(c)], x[static_cast<std::size_t>(pivot)]);
    for (int r = c + 1; r < n; ++r) {
      const double f = a[static_cast<std::size_t>(r * n + c)] / a[static_cast<std::size_t>(c * n + c)];
      for (int k = c; k < n; ++k) a[static_cast<std::size_t>(r * n + k)] -= f * a[static_cast<std::size_t>(c * n + k)];
      x[static_cast<std::size_t>(r)] -= f * x[static_cast<std::size_t>(c)];
    }
  }
  for (int r = n - 1; r >= 0; --r) {
    double sum = x[static_cast<std::size_t>(r)];
    for (int k = r + 1; k < n; ++k) sum -= a[static_cast<std::size_t>(r * n + k)] * x[static_cast<std::size_t>(k)];
    x[static_cast<std::size_t>(r)] = sum / a[static_cast<std::size_t>(r * n + r)];
  }
  return true;
}

M3 Multiply(const M3& a, const M3& b) {
  M3 r{};
  for (int i = 0; i < 3; ++i) {
    for (int j = 0; j < 3; ++j) {
      for (int k = 0; k < 3; ++k) r[static_cast<std::size_t>(i * 3 + j)] += a[static_cast<std::size_t>(i * 3 + k)] * b[static_cast<std::size_t>(k * 3 + j)];
    }
  }
  return r;
}

double Determinant(const M3& m) {
  return m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) +
         m[2] * (m[3] * m[7] - m[4] * m[6]);
}

// A turn by the vector `w`: about its direction, by its length (Rodrigues).
M3 Turn(const double w[3]) {
  const double angle = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
  if (angle < 1e-12) return {1, -w[2], w[1], w[2], 1, -w[0], -w[1], w[0], 1};
  const double x = w[0] / angle, y = w[1] / angle, z = w[2] / angle;
  const double c = std::cos(angle), s = std::sin(angle), C = 1.0 - c;
  return {c + x * x * C,     x * y * C - z * s, x * z * C + y * s,
          y * x * C + z * s, c + y * y * C,     y * z * C - x * s,
          z * x * C - y * s, z * y * C + x * s, c + z * z * C};
}

// --- the first guess: the direct linear transform --------------------------------

// The 3-by-4 matrix taking the room to the picture, near enough, from the pairs
// alone -- each point and its mark normalised first, about their middle and to
// a common size, which is what keeps it from being swamped by rounding.
bool DirectLinear(const std::vector<Pair>& pairs, std::array<double, 12>* projection) {
  const std::size_t n = pairs.size();
  double centre3[3] = {0, 0, 0}, centre2[2] = {0, 0};
  for (const Pair& p : pairs) {
    for (int k = 0; k < 3; ++k) centre3[k] += p.room[k] / static_cast<double>(n);
    centre2[0] += p.u / static_cast<double>(n);
    centre2[1] += p.v / static_cast<double>(n);
  }
  double spread3 = 0.0, spread2 = 0.0;
  for (const Pair& p : pairs) {
    spread3 += std::sqrt(std::pow(p.room[0] - centre3[0], 2) + std::pow(p.room[1] - centre3[1], 2) +
                         std::pow(p.room[2] - centre3[2], 2)) / static_cast<double>(n);
    spread2 += std::hypot(p.u - centre2[0], p.v - centre2[1]) / static_cast<double>(n);
  }
  if (spread3 < 1e-6 || spread2 < 1e-9) return false;
  const double s3 = std::sqrt(3.0) / spread3, s2 = std::sqrt(2.0) / spread2;

  std::vector<double> ata(144, 0.0);
  for (const Pair& p : pairs) {
    const double X[4] = {(p.room[0] - centre3[0]) * s3, (p.room[1] - centre3[1]) * s3,
                         (p.room[2] - centre3[2]) * s3, 1.0};
    const double u = (p.u - centre2[0]) * s2, v = (p.v - centre2[1]) * s2;
    double rows[2][12] = {};
    for (int k = 0; k < 4; ++k) {
      rows[0][k] = X[k];
      rows[0][8 + k] = -u * X[k];
      rows[1][4 + k] = X[k];
      rows[1][8 + k] = -v * X[k];
    }
    for (const auto& row : rows) {
      for (int i = 0; i < 12; ++i) {
        for (int j = 0; j < 12; ++j) ata[static_cast<std::size_t>(i * 12 + j)] += row[i] * row[j];
      }
    }
  }
  const std::vector<double> h = SmallestEigenvector(ata, 12);

  // Undo the normalising: P = T2^-1 * H * T3.
  const double t2inv[9] = {1.0 / s2, 0.0, centre2[0], 0.0, 1.0 / s2, centre2[1], 0.0, 0.0, 1.0};
  const double t3[16] = {s3, 0, 0, -s3 * centre3[0], 0, s3, 0, -s3 * centre3[1],
                         0,  0, s3, -s3 * centre3[2], 0, 0, 0, 1};
  double ht3[12] = {};
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 4; ++c) {
      for (int k = 0; k < 4; ++k) ht3[r * 4 + c] += h[static_cast<std::size_t>(r * 4 + k)] * t3[k * 4 + c];
    }
  }
  projection->fill(0.0);
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 4; ++c) {
      for (int k = 0; k < 3; ++k) (*projection)[static_cast<std::size_t>(r * 4 + c)] += t2inv[r * 3 + k] * ht3[k * 4 + c];
    }
  }
  return true;
}

// That matrix as a camera: K [R | t], taken apart from the bottom row up.
bool Decompose(std::array<double, 12> p, Camera* camera) {
  M3 m = {p[0], p[1], p[2], p[4], p[5], p[6], p[8], p[9], p[10]};
  // The sign that puts the points in front of the camera.
  if (Determinant(m) < 0.0) {
    for (double& x : p) x = -x;
    for (double& x : m) x = -x;
  }
  const auto row = [&m](int r) { return std::array<double, 3>{m[static_cast<std::size_t>(r * 3)], m[static_cast<std::size_t>(r * 3 + 1)], m[static_cast<std::size_t>(r * 3 + 2)]}; };
  const auto dot = [](const std::array<double, 3>& a, const std::array<double, 3>& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
  };
  const auto norm = [&dot](const std::array<double, 3>& a) { return std::sqrt(dot(a, a)); };
  std::array<double, 3> m1 = row(0), m2 = row(1), m3 = row(2);
  const double k33 = norm(m3);
  if (k33 < 1e-12) return false;
  std::array<double, 3> r3 = {m3[0] / k33, m3[1] / k33, m3[2] / k33};
  const double k23 = dot(m2, r3);
  std::array<double, 3> e2 = {m2[0] - k23 * r3[0], m2[1] - k23 * r3[1], m2[2] - k23 * r3[2]};
  const double k22 = norm(e2);
  if (k22 < 1e-12) return false;
  std::array<double, 3> r2 = {e2[0] / k22, e2[1] / k22, e2[2] / k22};
  const double k13 = dot(m1, r3), k12 = dot(m1, r2);
  std::array<double, 3> e1 = {m1[0] - k13 * r3[0] - k12 * r2[0], m1[1] - k13 * r3[1] - k12 * r2[1],
                              m1[2] - k13 * r3[2] - k12 * r2[2]};
  const double k11 = norm(e1);
  if (k11 < 1e-12) return false;
  std::array<double, 3> r1 = {e1[0] / k11, e1[1] / k11, e1[2] / k11};

  // K, scaled so its corner is 1; t = K^-1 times the last column, the same.
  const double fx = k11 / k33, skew = k12 / k33, cx = k13 / k33, fy = k22 / k33, cy = k23 / k33;
  const double b0 = p[3] / k33, b1 = p[7] / k33, b2 = p[11] / k33;
  const double t2 = b2;
  const double t1 = (b1 - cy * t2) / fy;
  const double t0 = (b0 - skew * t1 - cx * t2) / fx;
  const M3 rotation = {r1[0], r1[1], r1[2], r2[0], r2[1], r2[2], r3[0], r3[1], r3[2]};
  std::copy(rotation.begin(), rotation.end(), camera->rotation);
  camera->translation[0] = t0;
  camera->translation[1] = t1;
  camera->translation[2] = t2;
  camera->fx = fx;
  camera->fy = fy;
  camera->cx = cx;
  camera->cy = cy;
  return std::isfinite(fx) && std::isfinite(fy) && fx > 0.0 && fy > 0.0;
}

// How far each pair lands from its mark, across then down -- down in
// fractions of the width too, so both are the same size of miss.
void Misses(const Camera& camera, const std::vector<Pair>& pairs, double aspect,
            std::vector<double>* out) {
  out->clear();
  for (const Pair& p : pairs) {
    double u = 0.0, v = 0.0;
    if (!camera.Project(p.room, &u, &v)) {
      u = p.u + 10.0;   // behind the camera: as wrong as can be
      v = p.v + 10.0;
    }
    out->push_back(u - p.u);
    out->push_back((v - p.v) / aspect);
  }
}

double SquaredSum(const std::vector<double>& r) {
  double sum = 0.0;
  for (const double x : r) sum += x * x;
  return sum;
}

}  // namespace

bool Camera::Project(const double room[3], double* u, double* v) const {
  double c[3];
  for (int i = 0; i < 3; ++i) {
    c[i] = rotation[i * 3] * room[0] + rotation[i * 3 + 1] * room[1] + rotation[i * 3 + 2] * room[2] +
           translation[i];
  }
  if (c[2] <= 1e-6) return false;
  *u = fx * c[0] / c[2] + cx;
  *v = fy * c[1] / c[2] + cy;
  return true;
}

void Camera::Position(double out[3]) const {
  // -R^T t
  for (int i = 0; i < 3; ++i) {
    out[i] = -(rotation[i] * translation[0] + rotation[3 + i] * translation[1] +
               rotation[6 + i] * translation[2]);
  }
}

bool Solve(const std::vector<Pair>& pairs, double aspect, Camera* camera, double* miss,
           std::vector<double>* misses) {
  if (pairs.size() < 6 || aspect <= 0.0) return false;
  std::array<double, 12> projection{};
  Camera guess;
  if (!DirectLinear(pairs, &projection) || !Decompose(projection, &guess)) return false;

  // **Then made exact, as a phone is**: its centre the picture's middle, its
  // pixels square -- seven numbers, a turn, a place and a focal length, moved
  // together until the marks are met as nearly as they can be
  // (Levenberg-Marquardt, the derivatives by differences).
  //
  // **From several starts.** Points that fill only part of the picture say
  // little about how far away the camera is as against how zoomed in, and the
  // straight-line guess can land in the wrong one of two valleys. So the guess
  // is also tried at a range of zooms -- each pushed back or brought forward to
  // keep the points the size they were -- and the best fit kept.
  M3 base;
  std::copy(guess.rotation, guess.rotation + 9, base.begin());
  const auto build = [&](const double* q) {
    Camera c;
    const M3 rotation = Multiply(Turn(q), base);
    std::copy(rotation.begin(), rotation.end(), c.rotation);
    c.translation[0] = q[3];
    c.translation[1] = q[4];
    c.translation[2] = q[5];
    c.fx = q[6];
    c.fy = q[6] * aspect;
    c.cx = 0.5;
    c.cy = 0.5;
    return c;
  };
  const auto refine = [&](double* params, std::vector<double>* residual) {
    Misses(build(params), pairs, aspect, residual);
    double cost = SquaredSum(*residual);
    double damping = 1e-3;
    for (int iteration = 0; iteration < 200; ++iteration) {
      const std::size_t m = residual->size();
      std::vector<double> jacobian(m * 7);
      for (int k = 0; k < 7; ++k) {
        double moved[7];
        std::copy(params, params + 7, moved);
        const double h = 1e-6 * std::max(1.0, std::fabs(params[k]));
        moved[k] += h;
        std::vector<double> plus;
        Misses(build(moved), pairs, aspect, &plus);
        moved[k] -= 2.0 * h;
        std::vector<double> minus;
        Misses(build(moved), pairs, aspect, &minus);
        for (std::size_t i = 0; i < m; ++i) jacobian[i * 7 + static_cast<std::size_t>(k)] = (plus[i] - minus[i]) / (2.0 * h);
      }
      std::vector<double> jtj(49, 0.0), jtr(7, 0.0);
      for (std::size_t i = 0; i < m; ++i) {
        for (int a = 0; a < 7; ++a) {
          jtr[static_cast<std::size_t>(a)] -= jacobian[i * 7 + static_cast<std::size_t>(a)] * (*residual)[i];
          for (int b = 0; b < 7; ++b) jtj[static_cast<std::size_t>(a * 7 + b)] += jacobian[i * 7 + static_cast<std::size_t>(a)] * jacobian[i * 7 + static_cast<std::size_t>(b)];
        }
      }
      bool better = false;
      for (int attempt = 0; attempt < 10 && !better; ++attempt) {
        std::vector<double> damped = jtj;
        for (int a = 0; a < 7; ++a) damped[static_cast<std::size_t>(a * 8)] *= 1.0 + damping;
        std::vector<double> step = jtr;
        if (!SolveLinear(damped, &step, 7)) {
          damping *= 10.0;
          continue;
        }
        double trial[7];
        for (int a = 0; a < 7; ++a) trial[a] = params[a] + step[static_cast<std::size_t>(a)];
        std::vector<double> tried;
        Misses(build(trial), pairs, aspect, &tried);
        const double trialCost = SquaredSum(tried);
        if (trialCost < cost) {
          std::copy(trial, trial + 7, params);
          *residual = std::move(tried);
          const double gain = cost - trialCost;
          cost = trialCost;
          damping = std::max(damping * 0.3, 1e-9);
          better = true;
          if (gain < 1e-16) iteration = 1000;   // as good as it gets
        } else {
          damping *= 10.0;
        }
      }
      if (!better) break;
    }
    return cost;
  };

  // How far the points are from the guessed camera, on average, which is what
  // changes with the zoom to keep them the same size.
  double depth = 0.0;
  for (const Pair& p : pairs) {
    depth += guess.rotation[6] * p.room[0] + guess.rotation[7] * p.room[1] +
             guess.rotation[8] * p.room[2] + guess.translation[2];
  }
  depth /= static_cast<double>(pairs.size());
  const double guessed = 0.5 * (guess.fx + guess.fy / aspect);
  std::vector<double> zooms = {guessed};
  for (double degrees = 30.0; degrees <= 100.0; degrees += 10.0) {
    zooms.push_back(0.5 / std::tan(degrees * 3.14159265358979 / 360.0));
  }
  double              params[7] = {};
  std::vector<double> residual;
  double              cost = -1.0;
  for (const double zoom : zooms) {
    if (!(zoom > 0.0)) continue;
    const double k = zoom / guessed;
    double start[7] = {0.0, 0.0, 0.0, guess.translation[0], guess.translation[1],
                       guess.translation[2] + (k - 1.0) * depth, zoom};
    std::vector<double> fitted;
    const double found = refine(start, &fitted);
    if (start[6] > 0.0 && (cost < 0.0 || found < cost)) {
      std::copy(start, start + 7, params);
      residual = std::move(fitted);
      cost = found;
    }
  }
  if (cost < 0.0) return false;

  *camera = build(params);
  if (camera->fx <= 0.0) return false;
  if (miss != nullptr) *miss = std::sqrt(cost / static_cast<double>(pairs.size()));
  if (misses != nullptr) {
    misses->clear();
    for (std::size_t i = 0; i + 1 < residual.size(); i += 2) {
      misses->push_back(std::hypot(residual[i], residual[i + 1]));
    }
  }
  return true;
}

std::string Write(const Camera& camera) {
  std::ostringstream out;
  out.precision(9);
  out << camera.fx << ' ' << camera.fy << ' ' << camera.cx << ' ' << camera.cy;
  for (const double r : camera.rotation) out << ' ' << r;
  for (const double t : camera.translation) out << ' ' << t;
  return out.str();
}

bool Read(const std::string& text, Camera* camera) {
  std::istringstream in(text);
  Camera c;
  in >> c.fx >> c.fy >> c.cx >> c.cy;
  for (double& r : c.rotation) in >> r;
  for (double& t : c.translation) in >> t;
  if (in.fail() || c.fx <= 0.0 || c.fy <= 0.0) return false;
  *camera = c;
  return true;
}

}  // namespace sb::calibrate
