// SPDX-License-Identifier: MIT
// StepRender.cpp: ShellThumbs thumbnail and preview renderer for step formats.
#include "StepRender.h"
#include "../model/mesh.h"
#include "../model3d/Model3DRender.h"
#include "earcut.hpp"
#include <shlwapi.h>
#include <wrl/client.h>
#include <vector>
#include <string>
#include <string_view>
#include <utility>
#include <array>
#include <unordered_map>
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include <unordered_set>

#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "gdi32.lib")

using Microsoft::WRL::ComPtr;

namespace {

static bool IsHostDarkMode() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
                      KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD val = 1;
        DWORD cb = sizeof(val);
        if (RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr, reinterpret_cast<LPBYTE>(&val), &cb) ==
            ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return val == 0;
        }
        RegCloseKey(hKey);
    }
    return false;
}

struct Point3D {
    float x, y, z;
};
struct Segment3D {
    Point3D p0, p1;
};

// ============================================================================
//  STEP B-rep tessellator (std-only, no Windows dependencies)
// ============================================================================
constexpr double ST_PI = 3.14159265358979323846;

struct SV3 {
    double x = 0, y = 0, z = 0;
};
inline SV3 operator+(const SV3& a, const SV3& b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
inline SV3 operator-(const SV3& a, const SV3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
inline SV3 operator*(const SV3& a, double s) {
    return {a.x * s, a.y * s, a.z * s};
}
inline double sdot(const SV3& a, const SV3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline SV3 scross(const SV3& a, const SV3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double slen(const SV3& a) {
    return std::sqrt(sdot(a, a));
}
inline SV3 snorm(const SV3& a) {
    double l = slen(a);
    return l > 1e-300 ? a * (1.0 / l) : SV3{0, 0, 0};
}
inline double sdist(const SV3& a, const SV3& b) {
    return slen(a - b);
}

// ---------------------------------------------------------------- parameters
struct StVal {
    enum K : uint8_t { None, Num, Ref, Str, Enum, List } k = None;
    double n = 0;
    int ref = 0;
    std::string s;
    std::vector<StVal> l;
};
struct StPart {
    std::string name;
    std::vector<StVal> a;
};
struct StEnt {
    std::vector<StPart> parts;
    const StPart* find(const char* nm) const {
        for (auto& p : parts)
            if (p.name == nm) return &p;
        return nullptr;
    }
};

static inline void StSkipWs(const char*& p, const char* e) {
    while (p < e && (unsigned char)*p <= ' ')
        ++p;
}
static bool StParseVal(const char*& p, const char* e, StVal& v, int depth);
static void StParseList(const char*& p, const char* e, std::vector<StVal>& out, int depth) {
    while (p < e) {
        StSkipWs(p, e);
        if (p >= e || *p == ';') return; // the statement ends here, even with a bracket left open
        if (*p == ')') {
            ++p;
            return;
        }
        if (*p == ',') {
            ++p;
            continue;
        }
        StVal v;
        if (!StParseVal(p, e, v, depth + 1)) {
            ++p;
            continue;
        }
        out.push_back(std::move(v));
    }
}
// A number from the file that arithmetic can be done with: NaN, infinity and absurd sizes read as 0
static double FiniteNumber(const char* s, char** end) {
    const double v = strtod(s, end);
    return std::fabs(v) < 1e30 ? v : 0.0;
}

static bool StParseVal(const char*& p, const char* e, StVal& v, int depth) {
    StSkipWs(p, e);
    if (p >= e || depth > 12) return false;
    char c = *p;
    if (c == '#') {
        ++p;
        char* nx = nullptr;
        v.k = StVal::Ref;
        v.ref = (int)strtol(p, &nx, 10);
        p = nx ? nx : p + 1;
        return true;
    }
    if (c == '\'') {
        ++p;
        v.k = StVal::Str;
        while (p < e) {
            if (*p == '\'') {
                if (p + 1 < e && p[1] == '\'') {
                    v.s += '\'';
                    p += 2;
                    continue;
                }
                ++p;
                break;
            }
            v.s += *p++;
        }
        return true;
    }
    if (c == '.') {
        ++p;
        v.k = StVal::Enum;
        while (p < e && *p != '.')
            v.s += *p++;
        if (p < e) ++p;
        return true;
    }
    if (c == '$' || c == '*') {
        ++p;
        v.k = StVal::None;
        return true;
    }
    if (c == '(') {
        ++p;
        v.k = StVal::List;
        StParseList(p, e, v.l, depth);
        return true;
    }
    if ((c >= '0' && c <= '9') || c == '-' || c == '+') {
        char* nx = nullptr;
        v.k = StVal::Num;
        v.n = FiniteNumber(p, &nx);
        if (!nx || nx == p) return false;
        p = nx;
        return true;
    }
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
        while (p < e && (isalnum((unsigned char)*p) || *p == '_'))
            ++p;
        StSkipWs(p, e);
        v.k = StVal::List;
        if (p < e && *p == '(') {
            ++p;
            StParseList(p, e, v.l, depth);
        }
        return true;
    }
    return false;
}

// ----------------------------------------------------------------- file index
struct StFrame {
    SV3 o{0, 0, 0}, x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
};

struct StCurve {
    enum T { Unknown, Line, Circle, Ellipse, BSpline } t = Unknown;
    StFrame f;
    double r1 = 0, r2 = 0;
    int deg = 0;
    std::vector<SV3> cp;
    std::vector<double> w, knots;
    bool closed = false;
};

static int StFindSpan(int n, int p, double u, const std::vector<double>& U) {
    if (u >= U[n + 1]) return n;
    if (u <= U[p]) return p;
    int lo = p, hi = n + 1, mid = (lo + hi) / 2;
    while (hi - lo > 1 && (u < U[mid] || u >= U[mid + 1])) { // the first test ends it when knots are out of order
        if (u < U[mid])
            hi = mid;
        else
            lo = mid;
        mid = (lo + hi) / 2;
    }
    return mid;
}
static void StBasis(int span, double u, int p, const std::vector<double>& U, double* N) {
    double left[40], right[40];
    N[0] = 1.0;
    for (int j = 1; j <= p; ++j) {
        left[j] = u - U[span + 1 - j];
        right[j] = U[span + j] - u;
        double saved = 0.0;
        for (int r = 0; r < j; ++r) {
            double d = right[r + 1] + left[j - r];
            double temp = (std::fabs(d) > 1e-300) ? N[r] / d : 0.0;
            N[r] = saved + right[r + 1] * temp;
            saved = left[j - r] * temp;
        }
        N[j] = saved;
    }
}
static SV3 StEvalBSplineCurve(const StCurve& c, double t) {
    int n = (int)c.cp.size() - 1, p = c.deg;
    int span = StFindSpan(n, p, t, c.knots);
    double N[40];
    StBasis(span, t, p, c.knots, N);
    SV3 acc{0, 0, 0};
    double W = 0;
    for (int j = 0; j <= p; ++j) {
        int i = span - p + j;
        double w = c.w.empty() ? 1.0 : c.w[i];
        acc = acc + c.cp[i] * (N[j] * w);
        W += N[j] * w;
    }
    return W != 0 ? acc * (1.0 / W) : acc;
}

struct StSurf {
    enum T { Unknown, Plane, Cyl, Cone, Sphere, Torus, BSpl, Extr, Rev } t = Unknown;
    StFrame f;
    double r = 0, r2 = 0, tanA = 0, cosA = 1, sinA = 0;
    int pu = 0, pv = 0, nu = 0, nv = 0;
    std::vector<SV3> cp;
    std::vector<double> w, Ku, Kv;
    double u0 = 0, u1 = 1, v0 = 0, v1 = 1;
    std::vector<SV3> grid;
    std::vector<std::array<double, 2>> gridUV; // bspline lookup
    double offset = 0; // OFFSET_SURFACE: this far along the normal

    // Extr, Rev: a curve moved along f.z or turned around it. The curve is kept as short straight pieces, in the axes
    // of f; for Rev as distance from the axis, height, and angle. at: how far along, the whole being 2 pi.
    struct Knot {
        SV3 p;
        double at;
    };
    std::vector<Knot> profile;
    bool profileClosed = false;

    bool perU() const {
        return t == Cyl || t == Cone || t == Sphere || t == Torus || t == Rev || (t == Extr && profileClosed);
    }
    bool perV() const { return t == Torus || (t == Rev && profileClosed); }

    bool setProfile(const std::vector<SV3>& points, bool closed) {
        profile.clear();
        profileClosed = closed;
        double sum = 0;
        if (t == Rev)
            for (auto& p : points) // measure angles from the first point off the axis
                if (SV3 d = p - f.o, flat = d - f.z * sdot(d, f.z); slen(flat) > 1e-9 * (1 + slen(d))) {
                    f.x = snorm(flat);
                    f.y = scross(f.z, f.x);
                    break;
                }
        for (auto& p : points) {
            const SV3 d = p - f.o;
            SV3 q{sdot(d, f.x), sdot(d, f.y), sdot(d, f.z)};
            if (t == Rev) q = {std::hypot(q.x, q.y), q.z, std::hypot(q.x, q.y) > 1e-9 ? std::atan2(q.y, q.x) : 0.0};
            if (!profile.empty()) {
                const double step = std::hypot(q.x - profile.back().p.x, q.y - profile.back().p.y);
                if (step < 1e-12) continue;
                sum += step;
            }
            profile.push_back({q, sum});
        }
        if (profile.size() < 2 || !(sum > 0)) return false;
        for (auto& k : profile)
            k.at *= 2 * ST_PI / sum;
        return true;
    }
    SV3 profileAt(double a) const {
        if (profileClosed) {
            a = std::fmod(a, 2 * ST_PI);
            if (a < 0) a += 2 * ST_PI;
        }
        auto hi = std::upper_bound(profile.begin(), profile.end(), a, [](double x, const Knot& k) { return x < k.at; });
        size_t i = (size_t)(hi - profile.begin());
        i = (std::min)((std::max)(i, (size_t)1), profile.size() - 1);
        const Knot &p = profile[i - 1], &q = profile[i];
        return p.p + (q.p - p.p) * ((a - p.at) / (q.at - p.at));
    }
    double nearestOnProfile(double x, double y) const {
        double best = 1e300, at = 0;
        for (size_t i = 1; i < profile.size(); ++i) {
            const Knot &p = profile[i - 1], &q = profile[i];
            const double dx = q.p.x - p.p.x, dy = q.p.y - p.p.y;
            const double k =
                (std::min)(1.0, (std::max)(0.0, ((x - p.p.x) * dx + (y - p.p.y) * dy) / (dx * dx + dy * dy)));
            const double ex = p.p.x + dx * k - x, ey = p.p.y + dy * k - y, d = ex * ex + ey * ey;
            if (d < best) {
                best = d;
                at = p.at + (q.at - p.at) * k;
            }
        }
        return at;
    }

    SV3 eval(double u, double v) const { return offset == 0 ? evalBase(u, v) : evalBase(u, v) + normal(u, v) * offset; }
    SV3 evalBase(double u, double v) const {
        double cu = std::cos(u), su = std::sin(u);
        switch (t) {
        case Extr: {
            const SV3 p = profileAt(u);
            return f.o + f.x * p.x + f.y * p.y + f.z * (p.z + v);
        }
        case Rev: {
            const SV3 p = profileAt(v);
            return f.o + (f.x * std::cos(u + p.z) + f.y * std::sin(u + p.z)) * p.x + f.z * p.y;
        }
        case Plane:
            return f.o + f.x * u + f.y * v;
        case Cyl:
            return f.o + (f.x * cu + f.y * su) * r + f.z * v;
        case Cone:
            return f.o + (f.x * cu + f.y * su) * (r + v * tanA) + f.z * v;
        case Sphere: {
            double cv = std::cos(v), sv = std::sin(v);
            return f.o + (f.x * cu + f.y * su) * (r * cv) + f.z * (r * sv);
        }
        case Torus: {
            double cv = std::cos(v), sv = std::sin(v);
            return f.o + (f.x * cu + f.y * su) * (r + r2 * cv) + f.z * (r2 * sv);
        }
        case BSpl: {
            u = (std::min)((std::max)(u, u0), u1);
            v = (std::min)((std::max)(v, v0), v1);
            int su_ = StFindSpan(nu - 1, pu, u, Ku), sv_ = StFindSpan(nv - 1, pv, v, Kv);
            double Nu[40], Nv[40];
            StBasis(su_, u, pu, Ku, Nu);
            StBasis(sv_, v, pv, Kv, Nv);
            SV3 acc{0, 0, 0};
            double W = 0;
            for (int a = 0; a <= pu; ++a)
                for (int b = 0; b <= pv; ++b) {
                    int i = su_ - pu + a, j = sv_ - pv + b;
                    size_t id = (size_t)i * nv + j;
                    double wt = (w.empty() ? 1.0 : w[id]) * Nu[a] * Nv[b];
                    acc = acc + cp[id] * wt;
                    W += wt;
                }
            return W != 0 ? acc * (1.0 / W) : acc;
        }
        default:
            return {0, 0, 0};
        }
    }
    // Outward-ish surface normal (STEP convention) before same_sense flip
    SV3 normal(double u, double v) const {
        double cu = std::cos(u), su = std::sin(u);
        switch (t) {
        case Plane:
            return f.z;
        case Cyl:
            return f.x * cu + f.y * su;
        case Cone:
            return (f.x * cu + f.y * su) * cosA - f.z * sinA;
        case Sphere: {
            double cv = std::cos(v), sv = std::sin(v);
            return (f.x * cu + f.y * su) * cv + f.z * sv;
        }
        case Torus: {
            double cv = std::cos(v), sv = std::sin(v);
            return (f.x * cu + f.y * su) * cv + f.z * sv;
        }
        case BSpl: {
            double hu = (u1 - u0) * 1e-4, hv = (v1 - v0) * 1e-4;
            SV3 a = evalBase(u + hu, v) - evalBase(u - hu, v), b = evalBase(u, v + hv) - evalBase(u, v - hv);
            return snorm(scross(a, b));
        }
        case Extr:
            return snorm(scross(evalBase(u + 1e-3, v) - evalBase(u - 1e-3, v), f.z));
        case Rev:
            return snorm(scross(evalBase(u + 1e-3, v) - evalBase(u - 1e-3, v),
                                evalBase(u, v + 1e-3) - evalBase(u, v - 1e-3)));
        default:
            return {0, 0, 1};
        }
    }
    // returns false if u is undefined (pole/apex)
    bool toUV(const SV3& p, double& u, double& v) const {
        SV3 d = p - f.o;
        double dx = sdot(d, f.x), dy = sdot(d, f.y), dz = sdot(d, f.z);
        switch (t) {
        case Extr:
            u = nearestOnProfile(dx, dy);
            v = dz - profileAt(u).z;
            return true;
        case Rev:
            v = nearestOnProfile(std::hypot(dx, dy), dz);
            u = std::atan2(dy, dx) - profileAt(v).z;
            return std::hypot(dx, dy) > 1e-9;
        case Plane:
            u = dx;
            v = dy;
            return true;
        case Cyl:
            u = std::atan2(dy, dx);
            v = dz;
            return true;
        case Cone:
            u = std::atan2(dy, dx);
            v = dz;
            return std::hypot(dx, dy) > 1e-9 * (1 + r);
        case Sphere: {
            double rr = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (rr < 1e-300) rr = 1;
            u = std::atan2(dy, dx);
            v = std::asin((std::max)(-1.0, (std::min)(1.0, dz / rr)));
            return std::hypot(dx, dy) > 1e-9 * (1 + r);
        }
        case Torus:
            u = std::atan2(dy, dx);
            v = std::atan2(dz, std::hypot(dx, dy) - r);
            return true;
        case BSpl: {
            size_t best = 0;
            double bd = 1e300;
            for (size_t i = 0; i < grid.size(); ++i) {
                SV3 q = grid[i] - p;
                double dd = sdot(q, q);
                if (dd < bd) {
                    bd = dd;
                    best = i;
                }
            }
            u = gridUV[best][0];
            v = gridUV[best][1];
            for (int it = 0; it < 8; ++it) {
                double hu = (u1 - u0) * 1e-5, hv = (v1 - v0) * 1e-5;
                SV3 S = eval(u, v), Su = (eval(u + hu, v) - eval(u - hu, v)) * (0.5 / hu),
                    Sv = (eval(u, v + hv) - eval(u, v - hv)) * (0.5 / hv);
                SV3 rr = S - p;
                double a = sdot(Su, Su), b = sdot(Su, Sv), c = sdot(Sv, Sv), g1 = -sdot(Su, rr), g2 = -sdot(Sv, rr);
                double det = a * c - b * b;
                if (std::fabs(det) < 1e-18) break;
                double du = (g1 * c - g2 * b) / det, dv = (a * g2 - b * g1) / det;
                u = (std::min)((std::max)(u + du, u0), u1);
                v = (std::min)((std::max)(v + dv, v0), v1);
                if (std::fabs(du) < (u1 - u0) * 1e-9 && std::fabs(dv) < (v1 - v0) * 1e-9) break;
            }
            return true;
        }
        default:
            u = v = 0;
            return false;
        }
    }
    void prepare() {
        if (t != BSpl) return;
        const int G = 24;
        grid.clear();
        gridUV.clear();
        for (int i = 0; i <= G; ++i)
            for (int j = 0; j <= G; ++j) {
                double u = u0 + (u1 - u0) * i / G, v = v0 + (v1 - v0) * j / G;
                grid.push_back(eval(u, v));
                gridUV.push_back({u, v});
            }
    }
};

struct StMeshOut {
    std::vector<SV3> P, N;
    std::vector<uint32_t> I;
    SV3 bmin{1e300, 1e300, 1e300}, bmax{-1e300, -1e300, -1e300};
};

class StepTess {
  public:
    StepTess(const char* data, size_t size) : base(data), end(data + size) { build(); }

    bool tessellate(StMeshOut& out);
    // Every part where the assembly puts it, in colour. False when there is nothing to draw.
    bool assemble(mp::Mesh& out, bool& partly);
    // Edge polylines (for wireframe fallback)
    void allEdgeSegments(std::vector<std::pair<SV3, SV3>>& segs, size_t cap);

  private:
    const char* base;
    const char* end;
    std::unordered_map<int, const char*> idx;
    std::vector<int> faces, edgeIds;
    std::vector<int> reps, links, placedLinks, styled, shapeDefs; // for assemble()
    bool degrees = false;
    mutable std::unordered_map<int, SV3> ptCache;
    std::unordered_map<int, std::vector<SV3>> edgeCache;
    std::unordered_map<int, StCurve> curveCache;
    std::unordered_map<int, StSurf> surfCache;
    double diag = 1.0;

    static bool IsName(const char* p, const char* e, const char* nm) {
        size_t n = strlen(nm);
        return p + n <= e && strncmp(p, nm, n) == 0 && !(isalnum((unsigned char)p[n]) || p[n] == '_');
    }

    void skipStmt(const char*& p) const {
        while (p < end) {
            if (*p == '\'') {
                ++p;
                while (p < end) {
                    if (*p == '\'') {
                        if (p + 1 < end && p[1] == '\'') {
                            p += 2;
                            continue;
                        }
                        break;
                    }
                    ++p;
                }
                if (p < end) ++p;
                continue;
            }
            if (*p == ';') {
                ++p;
                return;
            }
            ++p;
        }
    }
    void build() {
        idx.reserve(1 << 16);
        const char* p = base;
        while (p < end) {
            StSkipWs(p, end);
            if (p >= end) break;
            if (*p == '#') {
                ++p;
                char* nx = nullptr;
                long id = strtol(p, &nx, 10);
                p = nx ? nx : p + 1;
                StSkipWs(p, end);
                if (p < end && *p == '=') {
                    ++p;
                    StSkipWs(p, end);
                    idx[(int)id] = p;
                    if (IsName(p, end, "ADVANCED_FACE") || IsName(p, end, "FACE_SURFACE"))
                        faces.push_back((int)id);
                    else if (IsName(p, end, "EDGE_CURVE"))
                        edgeIds.push_back((int)id);
                    else
                        noteStructure((int)id, p);
                }
            } else if (*p == '/' && p + 1 < end && p[1] == '*') {
                p += 2;
                while (p + 1 < end && !(p[0] == '*' && p[1] == '/'))
                    ++p;
                p += 2;
                continue;
            }
            skipStmt(p);
        }
        // angle unit detection (used only by CONICAL_SURFACE semi_angle)
        degrees = false;
        for (const char* q = base; q + 6 < end; ++q) {
            if (*q == 'D' && strncmp(q, "DEGREE", 6) == 0) {
                degrees = true;
                break;
            }
        }
    }
    // Remembers the statements that say how the parts go together.
    void noteStructure(int id, const char* p) {
        if (*p == '(') { // several types in one: only the links with a transformation matter here
            const char* e = p;
            skipStmt(e);
            const std::string_view all(p, (size_t)(e - p));
            if (all.find("REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION") != std::string_view::npos)
                placedLinks.push_back(id);
            else if (all.find("STYLED_ITEM") != std::string_view::npos)
                styled.push_back(id);
            return;
        }
        const char* e = p;
        while (e < end && (isalnum((unsigned char)*e) || *e == '_'))
            ++e;
        const std::string_view name(p, (size_t)(e - p));
        if (name == "SHAPE_REPRESENTATION_RELATIONSHIP")
            links.push_back(id);
        else if (name.ends_with("SHAPE_REPRESENTATION"))
            reps.push_back(id);
        else if (name == "STYLED_ITEM" || name == "OVER_RIDING_STYLED_ITEM")
            styled.push_back(id);
        else if (name == "SHAPE_DEFINITION_REPRESENTATION")
            shapeDefs.push_back(id);
    }
    bool get(int id, StEnt& e) const {
        auto it = idx.find(id);
        if (it == idx.end()) return false;
        const char* p = it->second;
        e.parts.clear();
        StSkipWs(p, end);
        auto readPart = [&]() {
            StPart part;
            while (p < end && (isalnum((unsigned char)*p) || *p == '_'))
                part.name += *p++;
            StSkipWs(p, end);
            if (p < end && *p == '(') {
                ++p;
                StParseList(p, end, part.a, 0);
            }
            e.parts.push_back(std::move(part));
        };
        if (p < end && *p == '(') {
            ++p;
            while (p < end) {
                StSkipWs(p, end);
                if (p >= end || *p == ')' || *p == ';') break;
                const char* before = p;
                readPart();
                if (p == before) break; // not a part: stop instead of adding empty ones for ever
            }
        } else
            readPart();
        return !e.parts.empty() && !e.parts[0].name.empty();
    }
    static bool isT(const StVal& v) { return v.k == StVal::Enum && (v.s == "T" || v.s == "t"); }

    bool point(int id, SV3& p) const {
        auto it = ptCache.find(id);
        if (it != ptCache.end()) {
            p = it->second;
            return true;
        }
        StEnt e;
        if (!get(id, e)) return false;
        const StPart& a = e.parts[0];
        if (a.name != "CARTESIAN_POINT" || a.a.size() < 2 || a.a[1].k != StVal::List || a.a[1].l.size() < 2)
            return false;
        const auto& l = a.a[1].l;
        p = {l[0].n, l[1].n, l.size() > 2 ? l[2].n : 0.0};
        ptCache[id] = p;
        return true;
    }
    bool dirv(int id, SV3& d) const {
        StEnt e;
        if (!get(id, e)) return false;
        const StPart& a = e.parts[0];
        if (a.name != "DIRECTION" || a.a.size() < 2 || a.a[1].k != StVal::List || a.a[1].l.size() < 3) return false;
        d = snorm({a.a[1].l[0].n, a.a[1].l[1].n, a.a[1].l[2].n});
        return true;
    }
    bool frame(int id, StFrame& f) const {
        StEnt e;
        if (!get(id, e)) return false;
        const StPart& a = e.parts[0];
        if (a.name != "AXIS2_PLACEMENT_3D" || a.a.size() < 2) return false;
        if (!point(a.a[1].ref, f.o)) return false;
        SV3 z{0, 0, 1}, x{1, 0, 0};
        if (a.a.size() > 2 && a.a[2].k == StVal::Ref) dirv(a.a[2].ref, z);
        bool hasX = a.a.size() > 3 && a.a[3].k == StVal::Ref && dirv(a.a[3].ref, x);
        z = snorm(z);
        if (!hasX || slen(scross(z, x)) < 1e-9) {
            x = (std::fabs(z.x) < 0.9) ? SV3{1, 0, 0} : SV3{0, 1, 0};
        }
        x = snorm(x - z * sdot(x, z));
        f.z = z;
        f.x = x;
        f.y = scross(z, x);
        return true;
    }

    // ------------------------------------------------------------- curves
    static void expandKnots(const StVal& mult, const StVal& kn, std::vector<double>& out) {
        out.clear();
        for (size_t i = 0; i < kn.l.size() && i < mult.l.size(); ++i)
            for (int m = 0; m < mult.l[i].n; ++m) {
                if (out.size() >= 1000000) return; // too many to match any list of points, so the curve is refused
                out.push_back(kn.l[i].n);
            }
    }
    const StCurve& curve(int id, int depth = 0) {
        auto it = curveCache.find(id);
        if (it != curveCache.end()) return it->second;
        StCurve c;
        StEnt e;
        if (depth < 4 && get(id, e)) {
            const StPart& a = e.parts[0];
            if (a.name == "LINE") {
                c.t = StCurve::Line;
                StEnt v;
                if (a.a.size() >= 3 && point(a.a[1].ref, c.f.o) && get(a.a[2].ref, v) && v.parts[0].a.size() >= 2)
                    dirv(v.parts[0].a[1].ref, c.f.z);
            }
            else if (a.name == "CIRCLE" && a.a.size() >= 3 && frame(a.a[1].ref, c.f)) {
                c.t = StCurve::Circle;
                c.r1 = a.a[2].n;
            } else if (a.name == "ELLIPSE" && a.a.size() >= 4 && frame(a.a[1].ref, c.f)) {
                c.t = StCurve::Ellipse;
                c.r1 = a.a[2].n;
                c.r2 = a.a[3].n;
            } else if ((a.name == "SURFACE_CURVE" || a.name == "SEAM_CURVE" || a.name == "INTERSECTION_CURVE" ||
                        a.name == "TRIMMED_CURVE") &&
                       a.a.size() >= 2 && a.a[1].k == StVal::Ref) {
                StCurve sub = curve(a.a[1].ref, depth + 1);
                c = sub;
            } else {
                const StPart* bc = e.find("B_SPLINE_CURVE_WITH_KNOTS");
                const StPart* base_ = e.find("B_SPLINE_CURVE");
                const StPart* rat = e.find("RATIONAL_B_SPLINE_CURVE");
                const StPart* geo = bc;
                const StVal *deg = nullptr, *ctrl = nullptr, *mult = nullptr, *kn = nullptr, *cl = nullptr;
                if (bc && e.parts.size() == 1 && bc->a.size() >= 9) {
                    deg = &bc->a[1];
                    ctrl = &bc->a[2];
                    cl = &bc->a[4];
                    mult = &bc->a[6];
                    kn = &bc->a[7];
                } else if (bc && base_ && base_->a.size() >= 4 && bc->a.size() >= 2) {
                    deg = &base_->a[0];
                    ctrl = &base_->a[1];
                    cl = &base_->a[3];
                    mult = &bc->a[0];
                    kn = &bc->a[1];
                }
                if (geo && deg && ctrl && mult && kn) {
                    c.deg = (int)deg->n;
                    c.closed = isT(*cl);
                    for (auto& r : ctrl->l) {
                        SV3 p;
                        if (r.k == StVal::Ref && point(r.ref, p)) c.cp.push_back(p);
                    }
                    expandKnots(*mult, *kn, c.knots);
                    if (rat && !rat->a.empty())
                        for (auto& w : rat->a[0].l)
                            c.w.push_back(w.n);
                    if (c.deg >= 1 && c.deg < 30 && c.cp.size() > (size_t)c.deg &&
                        c.knots.size() == c.cp.size() + c.deg + 1 && (c.w.empty() || c.w.size() == c.cp.size()))
                        c.t = StCurve::BSpline;
                }
            }
        }
        return curveCache.emplace(id, std::move(c)).first->second;
    }
    static double wrap2pi(double a) {
        a = std::fmod(a, 2 * ST_PI);
        return a < 0 ? a + 2 * ST_PI : a;
    }

    // polyline from vertex1 to vertex2 following the edge's own direction
    const std::vector<SV3>& sampleEdge(int edgeId) {
        auto it = edgeCache.find(edgeId);
        if (it != edgeCache.end()) return it->second;
        std::vector<SV3> out;
        StEnt e;
        if (get(edgeId, e) && e.parts[0].name == "EDGE_CURVE" && e.parts[0].a.size() >= 5) {
            const StPart& a = e.parts[0];
            SV3 P1, P2;
            bool ok = false;
            StEnt v1, v2;
            if (get(a.a[1].ref, v1) && get(a.a[2].ref, v2) && v1.parts[0].a.size() >= 2 && v2.parts[0].a.size() >= 2)
                ok = point(v1.parts[0].a[1].ref, P1) && point(v2.parts[0].a[1].ref, P2);
            if (ok) {
                bool same = isT(a.a[4]);
                const StCurve& c = curve(a.a[3].ref);
                bool coincide = slen(P2 - P1) < 1e-7 * (1.0 + slen(P1));
                out.push_back(P1);
                if (c.t == StCurve::Circle || c.t == StCurve::Ellipse) {
                    double ra = c.r1, rb = (c.t == StCurve::Circle) ? c.r1 : c.r2;
                    auto ang = [&](const SV3& p) {
                        SV3 d = p - c.f.o;
                        return std::atan2(sdot(d, c.f.y) / rb, sdot(d, c.f.x) / ra);
                    };
                    double a1 = ang(P1), a2 = ang(P2), sweep;
                    if (same) {
                        sweep = wrap2pi(a2 - a1);
                        if (coincide || sweep < 1e-9) sweep = coincide ? 2 * ST_PI : sweep;
                    } else {
                        sweep = -wrap2pi(a1 - a2);
                        if (coincide || -sweep < 1e-9) sweep = coincide ? -2 * ST_PI : sweep;
                    }
                    int n = (std::max)(2, (int)std::ceil(std::fabs(sweep) / (ST_PI / 24.0)));
                    for (int k = 1; k < n; ++k) {
                        double th = a1 + sweep * k / n;
                        out.push_back(c.f.o + c.f.x * (ra * std::cos(th)) + c.f.y * (rb * std::sin(th)));
                    }
                } else if (c.t == StCurve::BSpline) {
                    int n = (std::max)(24, (std::min)(400, (int)c.cp.size() * 8));
                    double t0 = c.knots[c.deg], t1 = c.knots[c.cp.size()];
                    std::vector<SV3> S(n + 1);
                    for (int k = 0; k <= n; ++k)
                        S[k] = StEvalBSplineCurve(c, t0 + (t1 - t0) * k / n);
                    auto nearest = [&](const SV3& p) {
                        int b = 0;
                        double bd = 1e300;
                        for (int k = 0; k <= n; ++k) {
                            double d = sdot(S[k] - p, S[k] - p);
                            if (d < bd) {
                                bd = d;
                                b = k;
                            }
                        }
                        return b;
                    };
                    int i1 = nearest(P1), i2 = nearest(P2);
                    bool closedLike = c.closed || slen(S[0] - S[n]) < 1e-7 * (1.0 + slen(S[0]));
                    if (!closedLike || (!coincide && ((same && i1 < i2) || (!same && i1 > i2)))) {
                        int step = (i2 >= i1) ? 1 : -1;
                        for (int k = i1 + step; i1 != i2 && k != i2; k += step)
                            out.push_back(S[k]);
                    } else {
                        int step = same ? 1 : -1;
                        int cnt = 0, k = i1;
                        for (;;) {
                            k += step;
                            if (k > n) k = 1;
                            if (k < 0) k = n - 1;
                            if (++cnt > n + 1) break;
                            if (!coincide && k == i2) break;
                            if (coincide && cnt >= n - 1) break;
                            out.push_back(S[k]);
                        }
                    }
                }
                out.push_back(P2);
            }
        }
        return edgeCache.emplace(edgeId, std::move(out)).first->second;
    }
    bool buildLoop(int loopId, std::vector<SV3>& ring) {
        ring.clear();
        StEnt le;
        if (!get(loopId, le) || le.parts[0].name != "EDGE_LOOP" || le.parts[0].a.size() < 2) return false;
        for (const StVal& oeRef : le.parts[0].a[1].l) {
            StEnt oe;
            if (oeRef.k != StVal::Ref || !get(oeRef.ref, oe) || oe.parts[0].name != "ORIENTED_EDGE" ||
                oe.parts[0].a.size() < 5)
                continue;
            const auto& poly = sampleEdge(oe.parts[0].a[3].ref);
            if (poly.size() < 2) continue;
            bool fwd = isT(oe.parts[0].a[4]);
            size_t n = poly.size();
            for (size_t k = 0; k < n; ++k) {
                const SV3& pt = fwd ? poly[k] : poly[n - 1 - k];
                if (!ring.empty() && slen(pt - ring.back()) < 1e-9 * (1.0 + slen(pt))) continue;
                ring.push_back(pt);
            }
        }
        while (ring.size() > 1 && slen(ring.front() - ring.back()) < 1e-9 * (1.0 + slen(ring.front())))
            ring.pop_back();
        return ring.size() >= 3;
    }

    // ------------------------------------------------------------ surfaces
    // The curve that a surface is swept from
    std::vector<SV3> sampleCurve(int id, bool& closed) {
        std::vector<SV3> out;
        const StCurve c = curve(id);
        closed = c.t == StCurve::Circle || c.t == StCurve::Ellipse;
        if (closed) {
            const double r2 = c.t == StCurve::Circle ? c.r1 : c.r2;
            for (int k = 0; k <= 96; ++k)
                out.push_back(c.f.o + c.f.x * (c.r1 * std::cos(k * ST_PI / 48)) + c.f.y * (r2 * std::sin(k * ST_PI / 48)));
        } else if (c.t == StCurve::BSpline) {
            const int n = (std::max)(24, (std::min)(400, (int)c.cp.size() * 8));
            const double t0 = c.knots[c.deg], t1 = c.knots[c.cp.size()];
            for (int k = 0; k <= n; ++k)
                out.push_back(StEvalBSplineCurve(c, t0 + (t1 - t0) * k / n));
            closed = c.closed || slen(out.front() - out.back()) < 1e-7 * (1.0 + slen(out.front()));
        } else if (c.t == StCurve::Line) { // it has no ends: long enough for any part
            out = {c.f.o - c.f.z * 1e5, c.f.o + c.f.z * 1e5};
        }
        return out;
    }
    StSurf* surface(int id, int depth = 0) {
        auto it = surfCache.find(id);
        if (it != surfCache.end()) return &it->second;
        StSurf s;
        StEnt e;
        if (get(id, e)) {
            const StPart& a = e.parts[0];
            if (a.name == "PLANE" && a.a.size() >= 2 && frame(a.a[1].ref, s.f))
                s.t = StSurf::Plane;
            else if (a.name == "CYLINDRICAL_SURFACE" && a.a.size() >= 3 && frame(a.a[1].ref, s.f)) {
                s.t = StSurf::Cyl;
                s.r = a.a[2].n;
            } else if (a.name == "CONICAL_SURFACE" && a.a.size() >= 4 && frame(a.a[1].ref, s.f)) {
                s.t = StSurf::Cone;
                s.r = a.a[2].n;
                double ang = a.a[3].n;
                if (degrees || std::fabs(ang) > 6.2832) ang = ang * ST_PI / 180.0;
                s.tanA = std::tan(ang);
                s.cosA = std::cos(ang);
                s.sinA = std::sin(ang);
            } else if (a.name == "SPHERICAL_SURFACE" && a.a.size() >= 3 && frame(a.a[1].ref, s.f)) {
                s.t = StSurf::Sphere;
                s.r = a.a[2].n;
            } else if (a.name == "TOROIDAL_SURFACE" && a.a.size() >= 4 && frame(a.a[1].ref, s.f)) {
                s.t = StSurf::Torus;
                s.r = a.a[2].n;
                s.r2 = a.a[3].n;
            } else if ((a.name == "SURFACE_OF_LINEAR_EXTRUSION" || a.name == "SURFACE_OF_REVOLUTION") && a.a.size() >= 3) {
                const bool turned = a.name == "SURFACE_OF_REVOLUTION";
                StEnt axis; // VECTOR(name, direction, length) or AXIS1_PLACEMENT(name, point, direction)
                bool closed = false;
                const std::vector<SV3> points = sampleCurve(a.a[1].ref, closed);
                if (!points.empty() && get(a.a[2].ref, axis) && axis.parts[0].a.size() >= 3 &&
                    dirv(axis.parts[0].a[turned ? 2 : 1].ref, s.f.z) && slen(s.f.z) > 0.5 &&
                    (!turned || point(axis.parts[0].a[1].ref, s.f.o))) {
                    if (!turned) s.f.o = points[0];
                    const SV3 side = std::fabs(s.f.z.x) < 0.9 ? SV3{1, 0, 0} : SV3{0, 1, 0};
                    s.f.x = snorm(side - s.f.z * sdot(side, s.f.z));
                    s.f.y = scross(s.f.z, s.f.x);
                    s.t = turned ? StSurf::Rev : StSurf::Extr;
                    if (!s.setProfile(points, closed)) s.t = StSurf::Unknown;
                }
            } else if (a.name == "OFFSET_SURFACE" && a.a.size() >= 3 && depth < 4) {
                const StSurf base_ = *surface(a.a[1].ref, depth + 1);
                s = base_;
                s.offset += a.a[2].n;
            } else {
                const StPart* bs = e.find("B_SPLINE_SURFACE_WITH_KNOTS");
                const StPart* base_ = e.find("B_SPLINE_SURFACE");
                const StPart* rat = e.find("RATIONAL_B_SPLINE_SURFACE");
                const StVal *du = nullptr, *dv = nullptr, *ctrl = nullptr, *mu = nullptr, *mv = nullptr, *ku = nullptr,
                            *kv = nullptr;
                if (bs && e.parts.size() == 1 && bs->a.size() >= 13) {
                    du = &bs->a[1];
                    dv = &bs->a[2];
                    ctrl = &bs->a[3];
                    mu = &bs->a[8];
                    mv = &bs->a[9];
                    ku = &bs->a[10];
                    kv = &bs->a[11];
                } else if (bs && base_ && base_->a.size() >= 3 && bs->a.size() >= 4) {
                    du = &base_->a[0];
                    dv = &base_->a[1];
                    ctrl = &base_->a[2];
                    mu = &bs->a[0];
                    mv = &bs->a[1];
                    ku = &bs->a[2];
                    kv = &bs->a[3];
                }
                if (du && ctrl) {
                    s.pu = (int)du->n;
                    s.pv = (int)dv->n;
                    s.nu = (int)ctrl->l.size();
                    s.nv = s.nu ? (int)ctrl->l[0].l.size() : 0;
                    bool ok = s.pu >= 1 && s.pv >= 1 && s.pu < 30 && s.pv < 30 && s.nu > s.pu && s.nv > s.pv;
                    for (size_t i = 0; ok && i < ctrl->l.size(); ++i) {
                        if ((int)ctrl->l[i].l.size() != s.nv) {
                            ok = false;
                            break;
                        }
                        for (auto& r : ctrl->l[i].l) {
                            SV3 p;
                            if (r.k == StVal::Ref && point(r.ref, p))
                                s.cp.push_back(p);
                            else
                                ok = false;
                        }
                    }
                    if (ok) {
                        expandKnots(*mu, *ku, s.Ku);
                        expandKnots(*mv, *kv, s.Kv);
                        if (rat && !rat->a.empty())
                            for (auto& row : rat->a[0].l)
                                for (auto& w : row.l)
                                    s.w.push_back(w.n);
                        if ((int)s.Ku.size() == s.nu + s.pu + 1 && (int)s.Kv.size() == s.nv + s.pv + 1 &&
                            (s.w.empty() || s.w.size() == s.cp.size())) {
                            s.t = StSurf::BSpl;
                            s.u0 = s.Ku[s.pu];
                            s.u1 = s.Ku[s.nu];
                            s.v0 = s.Kv[s.pv];
                            s.v1 = s.Kv[s.nv];
                            s.prepare();
                        }
                    }
                }
            }
        }
        return &surfCache.emplace(id, std::move(s)).first->second;
    }

    // ---------------------------------------------------------- emit helpers
    void addVert(StMeshOut& m, const SV3& p, const SV3& n) {
        m.P.push_back(p);
        m.N.push_back(n);
        m.bmin.x = (std::min)(m.bmin.x, p.x);
        m.bmin.y = (std::min)(m.bmin.y, p.y);
        m.bmin.z = (std::min)(m.bmin.z, p.z);
        m.bmax.x = (std::max)(m.bmax.x, p.x);
        m.bmax.y = (std::max)(m.bmax.y, p.y);
        m.bmax.z = (std::max)(m.bmax.z, p.z);
    }
    void emitTri(StMeshOut& m, uint32_t a, uint32_t b, uint32_t c) {
        SV3 g = scross(m.P[b] - m.P[a], m.P[c] - m.P[a]);
        SV3 n = m.N[a] + m.N[b] + m.N[c];
        if (sdot(g, n) < 0) std::swap(b, c);
        m.I.push_back(a);
        m.I.push_back(b);
        m.I.push_back(c);
    }
    static double ringArea2D(const std::vector<std::array<double, 2>>& r) {
        double a = 0;
        for (size_t i = 0; i < r.size(); ++i) {
            const auto& p = r[i];
            const auto& q = r[(i + 1) % r.size()];
            a += p[0] * q[1] - q[0] * p[1];
        }
        return 0.5 * a;
    }

    void tessFlat(StMeshOut& m, const std::vector<std::vector<SV3>>& rings, int outerIdx, const SV3* forcedN) {
        const auto& outer = rings[outerIdx];
        SV3 N{0, 0, 0};
        for (size_t k = 0; k < outer.size(); ++k) {
            const SV3& p = outer[k];
            const SV3& q = outer[(k + 1) % outer.size()];
            N.x += (p.y - q.y) * (p.z + q.z);
            N.y += (p.z - q.z) * (p.x + q.x);
            N.z += (p.x - q.x) * (p.y + q.y);
        }
        N = snorm(N);
        if (forcedN) N = *forcedN;
        if (slen(N) < 1e-9) return;
        SV3 U = std::fabs(N.z) < 0.9 ? snorm(SV3{-N.y, N.x, 0}) : snorm(SV3{0, -N.z, N.y});
        SV3 V = scross(N, U);
        std::vector<std::vector<std::array<double, 2>>> poly;
        std::vector<SV3> all;
        auto addRing = [&](const std::vector<SV3>& r) {
            std::vector<std::array<double, 2>> q;
            for (auto& p : r) {
                q.push_back({sdot(p, U), sdot(p, V)});
                all.push_back(p);
            }
            poly.push_back(std::move(q));
        };
        addRing(outer);
        for (size_t i = 0; i < rings.size(); ++i)
            if ((int)i != outerIdx) addRing(rings[i]);
        auto tri = mapbox::earcut<uint32_t>(poly);
        if (tri.empty()) return;
        uint32_t base_ = (uint32_t)m.P.size();
        for (auto& p : all)
            addVert(m, p, N);
        for (size_t i = 0; i + 2 < tri.size(); i += 3)
            emitTri(m, base_ + tri[i], base_ + tri[i + 1], base_ + tri[i + 2]);
    }

    // earcut fills the outline with any triangles that fit, often long ones that cut straight across a curve. Swapping
    // the shared side of two neighbours until every triangle is as round as it can be (Delaunay) keeps them short.
    static void roundOut(std::vector<std::array<uint32_t, 3>>& T, const std::vector<std::array<double, 2>>& uv, double su,
                         double sv) {
        auto area = [&](uint32_t a, uint32_t b, uint32_t c) {
            return ((uv[b][0] - uv[a][0]) * (uv[c][1] - uv[a][1]) - (uv[b][1] - uv[a][1]) * (uv[c][0] - uv[a][0])) * su *
                   sv;
        };
        auto side = [](uint32_t a, uint32_t b) { return a < b ? ((uint64_t)a << 32) | b : ((uint64_t)b << 32) | a; };
        std::unordered_map<uint64_t, std::array<int, 2>> at; // side -> its triangles, -1 = none, -2 = more than two
        for (size_t i = 0; i < T.size(); ++i) {
            if (area(T[i][0], T[i][1], T[i][2]) < 0) std::swap(T[i][1], T[i][2]);
            for (int e = 0; e < 3; ++e) {
                auto [it, isNew] = at.try_emplace(side(T[i][e], T[i][(e + 1) % 3]), std::array<int, 2>{(int)i, -1});
                if (!isNew) it->second[1] = it->second[1] == -1 ? (int)i : -2;
            }
        }
        std::vector<uint64_t> todo;
        for (auto& t : T)
            for (int e = 0; e < 3; ++e)
                todo.push_back(side(t[e], t[(e + 1) % 3]));
        auto third = [&](const std::array<uint32_t, 3>& t, uint32_t a, uint32_t b) {
            for (uint32_t v : t)
                if (v != a && v != b) return v;
            return a;
        };
        auto cotangent = [&](uint32_t at_, uint32_t a, uint32_t b) { // of the angle at at_
            const double ax = (uv[a][0] - uv[at_][0]) * su, ay = (uv[a][1] - uv[at_][1]) * sv;
            const double bx = (uv[b][0] - uv[at_][0]) * su, by = (uv[b][1] - uv[at_][1]) * sv;
            const double cross = std::fabs(ax * by - ay * bx), dot = ax * bx + ay * by;
            return cross > 1e-300 ? dot / cross : (dot > 0 ? 1e300 : -1e300);
        };
        // Always ends in exact arithmetic; the limit is for rounding
        for (size_t steps = 0, limit = T.size() * 200; !todo.empty() && steps < limit; ++steps) {
            const uint64_t s = todo.back();
            todo.pop_back();
            auto it = at.find(s);
            if (it == at.end() || it->second[0] < 0 || it->second[1] < 0) continue;
            const int i = it->second[0], j = it->second[1];
            uint32_t a = (uint32_t)(s >> 32), b = (uint32_t)s;
            const uint32_t c = third(T[i], a, b), d = third(T[j], a, b);
            if (c == d || c == a || d == a) continue;
            if (!(cotangent(c, a, b) + cotangent(d, a, b) < -1e-9)) continue; // the angles add up to 180 or less
            if (area(a, b, c) < 0) std::swap(a, b);                           // now a, d, b, c goes round the four
            const double one = area(a, d, c), two = area(d, b, c);
            if (!(one > 0 && two > 0) || at.contains(side(c, d))) continue;
            at.erase(it);
            T[i] = {a, d, c};
            T[j] = {d, b, c};
            at[side(c, d)] = {i, j};
            auto move = [&](uint32_t p, uint32_t q, int from, int to) {
                auto& two_ = at[side(p, q)];
                for (int& t : two_)
                    if (t == from) {
                        t = to;
                        break;
                    }
            };
            move(a, d, j, i);
            move(b, c, i, j);
            for (uint64_t k : {side(a, d), side(d, b), side(b, c), side(c, a)})
                todo.push_back(k);
        }
    }

    void tessParam(StMeshOut& m, StSurf& S, const std::vector<std::vector<SV3>>& rings, int outerIdx, bool sameSense) {
        const double sgn = sameSense ? 1.0 : -1.0;
        auto wrapPi = [](double d) {
            return std::remainder(d, 2 * ST_PI);
        };
        std::vector<std::vector<std::array<double, 2>>> uvr(rings.size());
        std::vector<int> windU(rings.size(), 0), windV(rings.size(), 0);
        bool anyWind = false;
        for (size_t r = 0; r < rings.size(); ++r) {
            auto& q = uvr[r];
            q.reserve(rings[r].size());
            double pu = 0, pv = 0;
            for (size_t i = 0; i < rings[r].size(); ++i) {
                double u, v;
                bool ud = S.toUV(rings[r][i], u, v);
                if (i == 0) {
                    if (!ud) u = 0;
                } else {
                    if (!ud) u = pu;
                    if (S.perU()) u = pu + wrapPi(u - pu);
                    if (S.perV()) v = pv + wrapPi(v - pv);
                }
                q.push_back({u, v});
                pu = u;
                pv = v;
            }
            if (S.perU())
                windU[r] =
                    (int)std::lround((q.back()[0] + wrapPi(q.front()[0] - q.back()[0]) - q.front()[0]) / (2 * ST_PI));
            if (S.perV())
                windV[r] =
                    (int)std::lround((q.back()[1] + wrapPi(q.front()[1] - q.back()[1]) - q.front()[1]) / (2 * ST_PI));
            if (windU[r] || windV[r]) anyWind = true;
        }
        double target = diag / 28.0;
        if (anyWind) {
            // Full-revolution band/cap (no seam edge in the loops): build a regular grid
            int around = 0;
            for (size_t r = 0; r < rings.size(); ++r)
                if (windU[r]) ++around;
            const bool swept = (S.t == StSurf::Extr || S.t == StSurf::Rev) && around > 1;
            if (!(S.t == StSurf::Cyl || S.t == StSurf::Cone || S.t == StSurf::Sphere || swept)) {
                tessFlat(m, rings, outerIdx, nullptr);
                return;
            }
            double vmin = 1e300, vmax = -1e300;
            for (auto& q : uvr)
                for (auto& p : q) {
                    vmin = (std::min)(vmin, p[1]);
                    vmax = (std::max)(vmax, p[1]);
                }
            int wr = 0;
            for (size_t r = 0; r < rings.size(); ++r)
                if (windU[r]) ++wr;
            if (wr == 1) {
                if (S.t == StSurf::Cone && std::fabs(S.tanA) > 1e-9) {
                    double ap = -S.r / S.tanA;
                    if (std::fabs(ap - vmin) > std::fabs(ap - vmax))
                        vmin = ap;
                    else
                        vmax = ap;
                } else if (S.t == StSurf::Sphere) {
                    if (vmax + vmin >= 0)
                        vmax = ST_PI / 2;
                    else
                        vmin = -ST_PI / 2;
                } else
                    return;
            }
            if (vmax - vmin < 1e-9) return;
            int nu = 48, nv = 1;
            double ext = std::fabs(slen(S.eval(0, vmax) - S.eval(0, vmin)));
            nv = (std::max)(1, (std::min)(48, (int)std::ceil(ext / target)));
            if (S.t == StSurf::Sphere || S.t == StSurf::Rev) nv = (std::max)(nv, 12);
            if (S.t == StSurf::Extr) nu = 96;
            // Start where the edge's own points start, so that the two meet
            double u0 = 0;
            for (size_t r = 0; r < rings.size(); ++r)
                if (windU[r]) u0 = uvr[r][0][0];
            uint32_t b0 = (uint32_t)m.P.size();
            for (int j = 0; j <= nv; ++j)
                for (int i = 0; i <= nu; ++i) {
                    double u = u0 + 2 * ST_PI * i / nu, v = vmin + (vmax - vmin) * j / nv;
                    SV3 n = S.normal(u, v) * sgn;
                    if (slen(n) < 1e-9) n = S.f.z * sgn;
                    addVert(m, S.eval(u, v), n);
                }
            for (int j = 0; j < nv; ++j)
                for (int i = 0; i < nu; ++i) {
                    uint32_t a = b0 + j * (nu + 1) + i, b = a + 1, c = a + (nu + 1), d = c + 1;
                    emitTri(m, a, b, d);
                    emitTri(m, a, d, c);
                }
            return;
        }
        // bring holes next to the outer ring in periodic parameter space
        auto meanOf = [](const std::vector<std::array<double, 2>>& q, int k) {
            double s = 0;
            for (auto& p : q)
                s += p[k];
            return s / q.size();
        };
        for (size_t r = 0; r < rings.size(); ++r) {
            if ((int)r == outerIdx) continue;
            if (S.perU()) {
                double d = meanOf(uvr[outerIdx], 0) - meanOf(uvr[r], 0);
                double sh = 2 * ST_PI * std::round(d / (2 * ST_PI));
                for (auto& p : uvr[r])
                    p[0] += sh;
            }
            if (S.perV()) {
                double d = meanOf(uvr[outerIdx], 1) - meanOf(uvr[r], 1);
                double sh = 2 * ST_PI * std::round(d / (2 * ST_PI));
                for (auto& p : uvr[r])
                    p[1] += sh;
            }
        }
        // metric scale of parameter space
        double cu = meanOf(uvr[outerIdx], 0), cv = meanOf(uvr[outerIdx], 1);
        double hu = (S.t == StSurf::BSpl) ? (S.u1 - S.u0) * 1e-3 : 1e-3,
               hv = (S.t == StSurf::BSpl) ? (S.v1 - S.v0) * 1e-3 : 1e-3;
        double su = slen(S.eval(cu + hu, cv) - S.eval(cu, cv)) / hu,
               sv = slen(S.eval(cu, cv + hv) - S.eval(cu, cv)) / hv;
        if (su < 1e-9) su = 1;
        if (sv < 1e-9) sv = 1;
        std::vector<std::vector<std::array<double, 2>>> poly;
        std::vector<std::array<double, 2>> uvAll;
        auto addRing = [&](size_t r) {
            std::vector<std::array<double, 2>> q;
            for (auto& p : uvr[r]) {
                q.push_back({p[0] * su, p[1] * sv});
                uvAll.push_back(p);
            }
            poly.push_back(std::move(q));
        };
        addRing(outerIdx);
        for (size_t r = 0; r < rings.size(); ++r)
            if ((int)r != outerIdx) addRing(r);
        auto tri = mapbox::earcut<uint32_t>(poly);
        if (tri.empty()) {
            tessFlat(m, rings, outerIdx, nullptr);
            return;
        }

        // working vertices (uv + 3D)
        struct WV {
            double u, v;
            SV3 p;
        };
        std::vector<WV> W;
        W.reserve(uvAll.size());
        {
            size_t k = 0;
            auto fill = [&](const std::vector<SV3>& r) {
                for (auto& p : r) {
                    W.push_back({uvAll[k][0], uvAll[k][1], p});
                    ++k;
                }
            };
            fill(rings[outerIdx]);
            for (size_t r = 0; r < rings.size(); ++r)
                if ((int)r != outerIdx) fill(rings[r]);
        }
        std::vector<std::array<uint32_t, 3>> T;
        for (size_t i = 0; i + 2 < tri.size(); i += 3)
            T.push_back({tri[i], tri[i + 1], tri[i + 2]});
        auto key = [](uint32_t a, uint32_t b) {
            if (a > b) std::swap(a, b);
            return ((uint64_t)a << 32) | b;
        };
        // Straight along the axis, curved around it: only the distance around matters much
        const bool ruled = S.t == StSurf::Cyl || S.t == StSurf::Cone || S.t == StSurf::Extr;
        roundOut(T, uvAll, su, ruled ? sv * 0.1 : sv);
        std::unordered_map<uint64_t, int> use;
        for (auto& t : T)
            for (int e = 0; e < 3; ++e)
                use[key(t[e], t[(e + 1) % 3])]++;
        std::unordered_set<uint64_t> bnd;
        for (auto& kv : use)
            if (kv.second == 1) bnd.insert(kv.first);
        // Split every triangle in four until none of the inside edges cuts across the surface by more than can be seen.
        // The outline stays as it is: the face next to this one uses the same points.
        const double tolerance = diag * 5e-4;
        auto cutsAcross = [&] {
            for (auto& t : T)
                for (int e = 0; e < 3; ++e) {
                    const uint32_t a = t[e], b = t[(e + 1) % 3];
                    if (a > b || bnd.contains(key(a, b))) continue;
                    for (double k : {0.25, 0.5, 0.75}) {
                        const SV3 on = S.eval(W[a].u + (W[b].u - W[a].u) * k, W[a].v + (W[b].v - W[a].v) * k);
                        if (slen(on - (W[a].p + (W[b].p - W[a].p) * k)) > tolerance) return true;
                    }
                }
            return false;
        };
        for (int lev = 0; lev < 6 && T.size() * 4 < 30000 && cutsAcross(); ++lev) {
            std::unordered_map<uint64_t, uint32_t> mid;
            std::vector<std::array<uint32_t, 3>> NT;
            NT.reserve(T.size() * 4);
            std::unordered_set<uint64_t> nb;
            auto getMid = [&](uint32_t a, uint32_t b) -> uint32_t {
                uint64_t k = key(a, b);
                auto it = mid.find(k);
                if (it != mid.end()) return it->second;
                WV w;
                w.u = 0.5 * (W[a].u + W[b].u);
                w.v = 0.5 * (W[a].v + W[b].v);
                w.p = bnd.count(k) ? (W[a].p + W[b].p) * 0.5 : S.eval(w.u, w.v);
                uint32_t id = (uint32_t)W.size();
                W.push_back(w);
                mid[k] = id;
                if (bnd.count(k)) {
                    nb.insert(key(a, id));
                    nb.insert(key(id, b));
                }
                return id;
            };
            for (auto& t : T) {
                uint32_t a = t[0], b = t[1], c = t[2], ab = getMid(a, b), bc = getMid(b, c), ca = getMid(c, a);
                NT.push_back({a, ab, ca});
                NT.push_back({ab, b, bc});
                NT.push_back({ca, bc, c});
                NT.push_back({ab, bc, ca});
            }
            T.swap(NT);
            bnd.swap(nb);
        }
        uint32_t b0 = (uint32_t)m.P.size();
        for (auto& w : W) {
            SV3 n = S.normal(w.u, w.v) * sgn;
            if (slen(n) < 1e-6) {
                n = S.normal(w.u + 1e-3, w.v + 1e-3) * sgn;
            }
            addVert(m, w.p, n);
        }
        for (auto& t : T)
            emitTri(m, b0 + t[0], b0 + t[1], b0 + t[2]);
    }

    void tessFace(StMeshOut& m, int faceId) {
        StEnt fe;
        if (!get(faceId, fe)) return;
        const StPart& a = fe.parts[0];
        if (a.a.size() < 4) return;
        bool sameSense = isT(a.a[3]);
        std::vector<std::vector<SV3>> rings;
        int outerIdx = -1;
        double bestArea = -1;
        std::vector<SV3> ring;
        for (const StVal& bref : a.a[1].l) {
            StEnt be;
            if (bref.k != StVal::Ref || !get(bref.ref, be)) continue;
            const StPart& b = be.parts[0];
            if ((b.name != "FACE_OUTER_BOUND" && b.name != "FACE_BOUND") || b.a.size() < 3) continue;
            if (!buildLoop(b.a[1].ref, ring)) continue;
            if (!isT(b.a[2])) std::reverse(ring.begin(), ring.end());
            rings.push_back(ring);
            if (b.name == "FACE_OUTER_BOUND" && outerIdx < 0) outerIdx = (int)rings.size() - 1;
        }
        if (rings.empty()) return;
        if (outerIdx < 0) { // pick the ring with the largest extent
            outerIdx = 0; // stays when no size can be compared (not a number)
            for (size_t r = 0; r < rings.size(); ++r) {
                SV3 lo = rings[r][0], hi = rings[r][0];
                for (auto& p : rings[r]) {
                    lo = {(std::min)(lo.x, p.x), (std::min)(lo.y, p.y), (std::min)(lo.z, p.z)};
                    hi = {(std::max)(hi.x, p.x), (std::max)(hi.y, p.y), (std::max)(hi.z, p.z)};
                }
                double ar = slen(hi - lo);
                if (ar > bestArea) {
                    bestArea = ar;
                    outerIdx = (int)r;
                }
            }
        }
        StSurf* S = surface(a.a[2].ref);
        if (!S || S->t == StSurf::Unknown) {
            tessFlat(m, rings, outerIdx, nullptr);
            return;
        }
        if (S->t == StSurf::Plane) {
            SV3 n = S->f.z * (sameSense ? 1.0 : -1.0);
            tessFlat(m, rings, outerIdx, &n);
            return;
        }
        tessParam(m, *S, rings, outerIdx, sameSense);
    }
};

bool StepTess::tessellate(StMeshOut& out) {
    if (faces.empty()) return false;
    // model size from the vertex points (cheap)
    SV3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
    size_t cnt = 0;
    for (int id : edgeIds) {
        auto& poly = sampleEdge(id);
        for (auto& p : poly) {
            lo = {(std::min)(lo.x, p.x), (std::min)(lo.y, p.y), (std::min)(lo.z, p.z)};
            hi = {(std::max)(hi.x, p.x), (std::max)(hi.y, p.y), (std::max)(hi.z, p.z)};
            ++cnt;
        }
    }
    if (!cnt) return false;
    diag = (std::max)(1e-9, slen(hi - lo));
    for (int f : faces) {
        tessFace(out, f);
        if (out.I.size() > 6000000) break;
    }
    return !out.I.empty();
}
namespace {

// A position and turn: p -> x * p.x + y * p.y + z * p.z + o
struct StPlace {
    SV3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, o;
    SV3 turn(const SV3& p) const { return x * p.x + y * p.y + z * p.z; }
    SV3 at(const SV3& p) const { return turn(p) + o; }
    StPlace after(const StPlace& b) const { return {turn(b.x), turn(b.y), turn(b.z), at(b.o)}; } // b first, then this
    StPlace inverse() const { // the axes are at right angles and of length one
        StPlace r;
        r.x = {x.x, y.x, z.x};
        r.y = {x.y, y.y, z.y};
        r.z = {x.z, y.z, z.z};
        r.o = r.turn(o) * -1.0;
        return r;
    }
};

StPlace PlaceOf(const StFrame& f, double mm) {
    return {f.x, f.y, f.z, f.o * mm};
}

} // namespace

// How a STEP assembly hangs together: a representation holds solids. SHAPE_REPRESENTATION_RELATIONSHIP says two of
// them are the same part. The same with a transformation, or a MAPPED_ITEM, puts one inside another. A part can be
// used many times. The file is untrusted, so what is followed is limited in depth, number and time.
bool StepTess::assemble(mp::Mesh& out, bool& partly) {
    partly = false;
    if (faces.empty()) return false;
    const ULONGLONG started = GetTickCount64();
    constexpr ULONGLONG MAX_MS = 8000;
    constexpr size_t MAX_TRIANGLES = 2000000, MAX_PLACED = 200000;
    constexpr int MAX_DEPTH = 32;
    auto late = [&] { return GetTickCount64() - started > MAX_MS; };

    // ---- colours: 0 = none
    std::unordered_map<int, uint32_t> colourMemo, colourOf;
    auto styleColour = [&](auto&& self, int id, int depth) -> uint32_t {
        auto known = colourMemo.find(id);
        if (known != colourMemo.end()) return known->second;
        colourMemo[id] = 0; // also ends a circle
        StEnt e;
        if (depth > 10 || !get(id, e)) return 0;
        const StPart& a = e.parts[0];
        uint32_t c = 0;
        if (a.name == "COLOUR_RGB" && a.a.size() >= 4) {
            auto ch = [&](size_t i) { return (uint32_t)std::lround((std::min)(1.0, (std::max)(0.0, a.a[i].n)) * 255); };
            c = 0xFF000000u | (ch(1) << 16) | (ch(2) << 8) | ch(3);
        } else if (a.name == "DRAUGHTING_PRE_DEFINED_COLOUR" && !a.a.empty()) {
            static const std::pair<const char*, uint32_t> named[] = {
                {"red", 0xFFFF0000},    {"green", 0xFF00FF00},   {"blue", 0xFF0000FF},  {"yellow", 0xFFFFFF00},
                {"magenta", 0xFFFF00FF}, {"cyan", 0xFF00FFFF},   {"black", 0xFF000000}, {"white", 0xFFFFFFFF}};
            for (auto& n : named)
                if (a.a[0].s == n.first) c = n.second;
        } else if (a.name == "PRESENTATION_STYLE_ASSIGNMENT" || a.name.starts_with("SURFACE_") ||
                   a.name.starts_with("FILL_AREA_STYLE")) {
            for (const StVal& v : a.a) {
                if (v.k == StVal::Ref) c = self(self, v.ref, depth + 1);
                for (size_t i = 0; !c && i < v.l.size(); ++i)
                    if (v.l[i].k == StVal::Ref) c = self(self, v.l[i].ref, depth + 1);
                if (c) break;
            }
        }
        return colourMemo[id] = c;
    };
    for (int id : styled) {
        StEnt e;
        if (!get(id, e)) continue;
        const StPart* s = nullptr;
        for (auto& p : e.parts)
            if (p.name.ends_with("STYLED_ITEM") && p.a.size() >= 2) s = &p;
        if (!s) continue;
        const size_t at = s->a.size() >= 3 ? 1 : 0; // the name is left out in the form with several types
        if (s->a[at + 1].k != StVal::Ref) continue;
        for (const StVal& v : s->a[at].l)
            if (uint32_t c = v.k == StVal::Ref ? styleColour(styleColour, v.ref, 0) : 0) {
                // An overriding style is about the same item more precisely, so it wins
                if (s->name == "OVER_RIDING_STYLED_ITEM")
                    colourOf[s->a[at + 1].ref] = c;
                else
                    colourOf.emplace(s->a[at + 1].ref, c);
                break;
            }
    }

    // ---- parts
    struct Child {
        int rep;
        StPlace place;
    };
    struct Part {
        std::vector<int> items;
        std::vector<Child> children;
        double mm = 1;
        bool inside = false; // used by another part
    };
    std::unordered_map<int, int> same; // union-find over representation ids
    auto root = [&](int id) {
        int r = id;
        for (auto it = same.find(r); it != same.end() && it->second != r; it = same.find(r))
            r = it->second;
        while (id != r) {
            int& up = same[id];
            id = std::exchange(up, r);
        }
        return r;
    };
    for (int id : links) {
        StEnt e;
        if (!get(id, e) || e.parts[0].a.size() < 4) continue;
        const int a = root(e.parts[0].a[2].ref), b = root(e.parts[0].a[3].ref);
        if (a != b && a && b) same[a] = b;
    }

    std::unordered_map<int, double> unitMemo; // context -> millimetres per unit
    auto unitOf = [&](int context) {
        auto known = unitMemo.find(context);
        if (known != unitMemo.end()) return known->second;
        auto prefix = [](const StVal& v) {
            static const std::pair<const char*, double> p[] = {{"MILLI", 1},  {"CENTI", 10},    {"DECI", 100},
                                                               {"KILO", 1e6}, {"MICRO", 0.001}, {"NANO", 1e-6}};
            for (auto& n : p)
                if (v.k == StVal::Enum && v.s == n.first) return n.second;
            return 1000.0;
        };
        double mm = 1;
        StEnt c;
        if (get(context, c))
            if (const StPart* u = c.find("GLOBAL_UNIT_ASSIGNED_CONTEXT"); u && !u->a.empty())
                for (const StVal& v : u->a[0].l) {
                    StEnt e, m, base_;
                    if (v.k != StVal::Ref || !get(v.ref, e) || !e.find("LENGTH_UNIT")) continue;
                    if (const StPart* si = e.find("SI_UNIT"); si && si->a.size() >= 2) {
                        mm = prefix(si->a[0]);
                    } else if (const StPart* by = e.find("CONVERSION_BASED_UNIT"); by && by->a.size() >= 2) {
                        // 'INCH' = so many of another unit
                        if (get(by->a[1].ref, m) && m.parts[0].a.size() >= 2) {
                            const StVal& n = m.parts[0].a[0];
                            mm = n.k == StVal::List && !n.l.empty() ? n.l[0].n : n.n;
                            const StPart* si2 = get(m.parts[0].a[1].ref, base_) ? base_.find("SI_UNIT") : nullptr;
                            mm *= si2 && si2->a.size() >= 2 ? prefix(si2->a[0]) : 1;
                        }
                    }
                    break;
                }
        if (!(mm > 1e-9 && mm < 1e9)) mm = 1;
        return unitMemo[context] = mm;
    };

    std::unordered_map<int, Part> parts;
    std::vector<int> order; // file order, so that the same file always gives the same mesh
    std::unordered_map<int, double> repUnit;
    std::vector<std::pair<int, StVal>> mapped; // part, MAPPED_ITEM arguments
    for (int id : reps) {
        StEnt e;
        if (!get(id, e) || e.parts[0].a.size() < 2) continue;
        const StPart& a = e.parts[0];
        const int r = root(id);
        auto [it, added] = parts.try_emplace(r);
        if (added) order.push_back(r);
        const double mm = a.a.size() >= 3 ? unitOf(a.a[2].ref) : 1;
        repUnit[id] = mm;
        if (added || !a.a[1].l.empty()) it->second.mm = mm;
        for (const StVal& v : a.a[1].l)
            if (v.k == StVal::Ref) it->second.items.push_back(v.ref);
    }
    auto mmOf = [&](int rep) {
        auto it = repUnit.find(rep);
        return it != repUnit.end() ? it->second : 1.0;
    };
    auto addChild = [&](int parent, int child, const StPlace& place) {
        auto p = parts.find(root(parent)), c = parts.find(root(child));
        if (p == parts.end() || c == parts.end() || p == c) return;
        p->second.children.push_back({c->first, place});
        c->second.inside = true;
    };

    // Which product a representation shows, to tell the part from the assembly in a link
    std::unordered_map<int, int> productOf;
    for (int id : shapeDefs) {
        StEnt e, d;
        if (get(id, e) && e.parts[0].a.size() >= 2 && get(e.parts[0].a[0].ref, d) && d.parts[0].a.size() >= 3)
            productOf[root(e.parts[0].a[1].ref)] = d.parts[0].a[2].ref;
    }
    std::unordered_map<int, std::pair<int, int>> usage; // link -> assembly's product, part's product
    if (!placedLinks.empty())
        for (const auto& [id, text] : idx) {
            if (!IsName(text, end, "CONTEXT_DEPENDENT_SHAPE_REPRESENTATION")) continue;
            StEnt e, d, u;
            if (get(id, e) && e.parts[0].a.size() >= 2 && get(e.parts[0].a[1].ref, d) && d.parts[0].a.size() >= 3 &&
                get(d.parts[0].a[2].ref, u) && u.parts[0].name == "NEXT_ASSEMBLY_USAGE_OCCURRENCE" &&
                u.parts[0].a.size() >= 5)
                usage[e.parts[0].a[0].ref] = {u.parts[0].a[3].ref, u.parts[0].a[4].ref};
        }
    for (int id : placedLinks) {
        StEnt e, t;
        if (!get(id, e)) continue;
        const StPart *rel = e.find("REPRESENTATION_RELATIONSHIP"),
                     *with = e.find("REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION");
        if (!rel || !with || rel->a.size() < 4 || with->a.empty() || !get(with->a[0].ref, t)) continue;
        if (t.parts[0].name != "ITEM_DEFINED_TRANSFORMATION" || t.parts[0].a.size() < 4) continue;
        const int r1 = rel->a[2].ref, r2 = rel->a[3].ref;
        StFrame f1, f2;
        if (!frame(t.parts[0].a[2].ref, f1) || !frame(t.parts[0].a[3].ref, f2)) continue;
        const StPlace p1 = PlaceOf(f1, mmOf(r1)), p2 = PlaceOf(f2, mmOf(r2));
        // The first is the part and the second the assembly, but some programs write them the other way round
        bool swapped = false;
        if (auto u = usage.find(id); u != usage.end()) {
            auto a = productOf.find(root(r1)), b = productOf.find(root(r2));
            swapped = a != productOf.end() && b != productOf.end() && a->second == u->second.first &&
                      b->second == u->second.second && u->second.first != u->second.second;
        }
        if (swapped)
            addChild(r1, r2, p1.after(p2.inverse()));
        else
            addChild(r2, r1, p2.after(p1.inverse()));
    }

    // ---- what each part's items are: faces, or another part put here by a MAPPED_ITEM
    struct Face {
        int id;
        uint32_t colour;
    };
    std::unordered_map<int, std::vector<Face>> partFaces;
    std::unordered_set<int> owned;
    auto shellFaces = [&](int shell, uint32_t colour, std::vector<Face>& to) {
        StEnt e;
        if (!get(shell, e)) return;
        if (e.parts[0].name == "ORIENTED_CLOSED_SHELL" && e.parts[0].a.size() >= 3) {
            shell = e.parts[0].a[2].ref;
            if (!get(shell, e)) return;
        }
        if (e.parts[0].a.size() < 2) return;
        if (auto c = colourOf.find(shell); c != colourOf.end()) colour = c->second;
        for (const StVal& v : e.parts[0].a[1].l) {
            if (v.k != StVal::Ref) continue;
            auto c = colourOf.find(v.ref);
            to.push_back({v.ref, c != colourOf.end() ? c->second : colour});
            owned.insert(v.ref);
        }
    };
    size_t links2 = 0;
    for (int r : order) {
        const std::vector<int> items = parts[r].items;
        std::vector<Face>& to = partFaces[r];
        for (int item : items) {
            StEnt e;
            if (!get(item, e) || e.parts[0].a.size() < 2) continue;
            const StPart& a = e.parts[0];
            auto c = colourOf.find(item);
            const uint32_t colour = c != colourOf.end() ? c->second : 0;
            if (a.name == "MANIFOLD_SOLID_BREP" || a.name == "FACETED_BREP") {
                shellFaces(a.a[1].ref, colour, to);
            } else if (a.name == "BREP_WITH_VOIDS" && a.a.size() >= 3) {
                shellFaces(a.a[1].ref, colour, to);
                for (const StVal& v : a.a[2].l)
                    if (v.k == StVal::Ref) shellFaces(v.ref, colour, to);
            } else if (a.name == "SHELL_BASED_SURFACE_MODEL") {
                for (const StVal& v : a.a[1].l)
                    if (v.k == StVal::Ref) shellFaces(v.ref, colour, to);
            } else if (a.name == "MAPPED_ITEM" && a.a.size() >= 3 && ++links2 < MAX_PLACED) {
                StEnt m;
                StFrame from, onto;
                if (!get(a.a[1].ref, m) || m.parts[0].a.size() < 2) continue;
                const int rep = m.parts[0].a[1].ref;
                if (frame(m.parts[0].a[0].ref, from) && frame(a.a[2].ref, onto))
                    addChild(r, rep, PlaceOf(onto, parts[r].mm).after(PlaceOf(from, mmOf(rep)).inverse()));
            }
            if (late()) break;
        }
    }

    // ---- tessellate each face once, then copy it to every place
    SV3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
    for (int id : edgeIds) {
        for (auto& p : sampleEdge(id)) {
            lo = {(std::min)(lo.x, p.x), (std::min)(lo.y, p.y), (std::min)(lo.z, p.z)};
            hi = {(std::max)(hi.x, p.x), (std::max)(hi.y, p.y), (std::max)(hi.z, p.z)};
        }
        if (late()) break;
    }
    if (hi.x < lo.x) return false;
    diag = (std::max)(1e-9, slen(hi - lo));

    struct Range {
        size_t v0 = 0, v1 = 0, i0 = 0, i1 = 0;
    };
    StMeshOut all;
    std::unordered_map<int, Range> done;
    bool coloured = false;
    auto put = [&](const Face& f, const StPlace& at, double mm) {
        if (late() || out.idx.size() / 3 > MAX_TRIANGLES || all.I.size() / 3 > MAX_TRIANGLES) {
            partly = true;
            return false;
        }
        auto [it, isNew] = done.try_emplace(f.id);
        Range& r = it->second;
        if (isNew) {
            r.v0 = all.P.size();
            r.i0 = all.I.size();
            tessFace(all, f.id);
            r.v1 = all.P.size();
            r.i1 = all.I.size();
        }
        const uint32_t base_ = (uint32_t)out.verts.size();
        for (size_t v = r.v0; v < r.v1; ++v) {
            const SV3 p = at.at(all.P[v] * mm);
            out.verts.push_back({(float)p.x, (float)p.y, (float)p.z});
        }
        for (size_t i = r.i0; i < r.i1; ++i)
            out.idx.push_back(base_ + (all.I[i] - (uint32_t)r.v0));
        out.triColor.insert(out.triColor.end(), (r.i1 - r.i0) / 3, f.colour ? f.colour : 0xFF8FA8C4);
        coloured |= f.colour != 0;
        return true;
    };

    size_t placed = 0;
    auto place = [&](auto&& self, int part, const StPlace& at, int depth) -> bool {
        if (depth > MAX_DEPTH || ++placed > MAX_PLACED) {
            partly = true;
            return depth > MAX_DEPTH;
        }
        const Part& p = parts[part];
        for (const Face& f : partFaces[part])
            if (!put(f, at, p.mm)) return false;
        for (const Child& c : p.children)
            if (!self(self, c.rep, at.after(c.place), depth + 1)) return false;
        return true;
    };
    bool going = true;
    for (int r : order)
        if (going && !parts[r].inside) going = place(place, r, StPlace{}, 0);
    // Faces no part claims, and everything when the parts only point at each other
    if (going) {
        const double mm = order.empty() ? 1 : parts[order[0]].mm;
        const bool nothing = out.idx.empty();
        for (int f : faces) {
            if (!nothing && owned.contains(f)) continue;
            auto c = colourOf.find(f);
            if (!put({f, c != colourOf.end() ? c->second : 0}, StPlace{}, mm)) break;
        }
    }
    if (!coloured) out.triColor.clear();
    return !out.idx.empty();
}

void StepTess::allEdgeSegments(std::vector<std::pair<SV3, SV3>>& segs, size_t cap) {
    for (int id : edgeIds) {
        auto& poly = sampleEdge(id);
        for (size_t k = 0; k + 1 < poly.size(); ++k) {
            segs.push_back({poly[k], poly[k + 1]});
            if (segs.size() >= cap) return;
        }
    }
}

bool RenderSegmentsToBitmap(const std::vector<Segment3D>& segments, Point3D bMin, Point3D bMax, UINT width, UINT height,
                            HBITMAP* outBitmap);

bool ParseStepToMesh(const char* data, size_t size, MeshData& outMesh) {
    if (!data || size < 32) return false;
    std::string_view view(data, size);
    if (view.compare(0, 9, "ISO-10303") != 0 && view.find("ISO-10303-21") == std::string_view::npos) {
        return false;
    }

    StepTess tess(data, size);
    StMeshOut sm;
    if (tess.tessellate(sm) && sm.P.size() >= 3) {
        outMesh.vertices.clear();
        outMesh.indices.clear();
        outMesh.vertices.reserve(sm.P.size());
        outMesh.indices.reserve(sm.I.size());
        for (size_t i = 0; i < sm.P.size(); ++i) {
            float px = (float)sm.P[i].x, py = (float)sm.P[i].y, pz = (float)sm.P[i].z;
            float nx = (float)sm.N[i].x, ny = (float)sm.N[i].y, nz = (float)sm.N[i].z;
            outMesh.vertices.push_back({{px, py, pz}, {nx, ny, nz}});
        }
        outMesh.indices.assign(sm.I.begin(), sm.I.end());
        outMesh.bMin = {(float)sm.bmin.x, (float)sm.bmin.y, (float)sm.bmin.z};
        outMesh.bMax = {(float)sm.bmax.x, (float)sm.bmax.y, (float)sm.bmax.z};
        return true;
    }
    return false;
}

bool ParseStep(const char* data, size_t size, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!data || size < 32 || width == 0 || height == 0 || !outBitmap) return false;
    *outBitmap = nullptr;

    std::string_view view(data, size);
    if (view.compare(0, 9, "ISO-10303") != 0 && view.find("ISO-10303-21") == std::string_view::npos) {
        return false;
    }

    StepTess tess(data, size);
    StMeshOut sm;
    if (tess.tessellate(sm) && sm.P.size() >= 3) {
        MeshData mesh;
        mesh.vertices.reserve(sm.P.size());
        mesh.indices.assign(sm.I.begin(), sm.I.end());
        for (size_t i = 0; i < sm.P.size(); ++i) {
            mesh.vertices.push_back({{(float)sm.P[i].x, (float)sm.P[i].y, (float)sm.P[i].z},
                                     {(float)sm.N[i].x, (float)sm.N[i].y, (float)sm.N[i].z}});
        }
        mesh.bMin = {(float)sm.bmin.x, (float)sm.bmin.y, (float)sm.bmin.z};
        mesh.bMax = {(float)sm.bmax.x, (float)sm.bmax.y, (float)sm.bmax.z};
        if (SUCCEEDED(RenderMeshDataToBitmap(mesh, width, height, outBitmap))) {
            return true;
        }
    }

    // Fallback: wireframe of the (curve-sampled) edges using the already-parsed StepTess instance
    std::vector<std::pair<SV3, SV3>> edgeSegs;
    tess.allEdgeSegments(edgeSegs, 60000);

    std::vector<Segment3D> segments;
    segments.reserve(edgeSegs.size());
    Point3D bMin{1e9f, 1e9f, 1e9f};
    Point3D bMax{-1e9f, -1e9f, -1e9f};
    auto AddPtToBounds = [&](const Point3D& pt) {
        bMin.x = (std::min)(bMin.x, pt.x);
        bMax.x = (std::max)(bMax.x, pt.x);
        bMin.y = (std::min)(bMin.y, pt.y);
        bMax.y = (std::max)(bMax.y, pt.y);
        bMin.z = (std::min)(bMin.z, pt.z);
        bMax.z = (std::max)(bMax.z, pt.z);
    };
    for (const auto& s : edgeSegs) {
        Point3D p0{(float)s.first.x, (float)s.first.y, (float)s.first.z};
        Point3D p1{(float)s.second.x, (float)s.second.y, (float)s.second.z};
        segments.push_back({p0, p1});
        AddPtToBounds(p0);
        AddPtToBounds(p1);
    }

    if (segments.empty() || bMin.x > bMax.x) return false;
    return RenderSegmentsToBitmap(segments, bMin, bMax, width, height, outBitmap);
}

bool RenderSegmentsToBitmap(const std::vector<Segment3D>& segments, Point3D bMin, Point3D bMax, UINT width, UINT height,
                            HBITMAP* outBitmap) {
    if (segments.empty() || bMin.x > bMax.x || !outBitmap) return false;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = (LONG)width;
    bi.bmiHeader.biHeight = -(LONG)height;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HDC memDC = CreateCompatibleDC(screenDC);
    ReleaseDC(nullptr, screenDC);

    HGDIOBJ oldBmp = SelectObject(memDC, hBmp);

    HBRUSH bgBrush = CreateSolidBrush(IsHostDarkMode() ? RGB(32, 32, 32) : RGB(243, 243, 243));
    RECT rc{0, 0, (LONG)width, (LONG)height};
    FillRect(memDC, &rc, bgBrush);
    DeleteObject(bgBrush);

    float centerX = (bMin.x + bMax.x) * 0.5f;
    float centerY = (bMin.y + bMax.y) * 0.5f;
    float centerZ = (bMin.z + bMax.z) * 0.5f;
    float extentX = bMax.x - bMin.x;
    float extentY = bMax.y - bMin.y;
    float extentZ = bMax.z - bMin.z;

    const float cosA = cosf(35.0f * 3.14159265f / 180.0f);
    const float sinA = sinf(35.0f * 3.14159265f / 180.0f);
    const float cosB = cosf(22.0f * 3.14159265f / 180.0f);
    const float sinB = sinf(22.0f * 3.14159265f / 180.0f);

    auto ProjectPt = [&](const Point3D& pt) -> POINT {
        float dx = pt.x - centerX;
        float dy = pt.y - centerY;
        float dz = pt.z - centerZ;

        float px = dx * cosA - dy * sinA;
        float py = -((dx * sinA + dy * cosA) * sinB + dz * cosB);

        float maxDim = (std::max)(extentX, (std::max)(extentY, extentZ));
        if (maxDim <= 0.001f) maxDim = 1.0f;
        float scale = ((std::min)(width, height) * 0.75f) / maxDim;

        int sx = (int)(width * 0.5f + px * scale);
        int sy = (int)(height * 0.5f + py * scale);
        return {sx, sy};
    };

    float zRange = (std::max)(1.0f, bMax.z - bMin.z);

    HPEN layerPens[16];
    for (int i = 0; i < 16; ++i) {
        float t = (float)i / 15.0f;
        int r = (int)(0 + t * 30.0f);
        int g = (int)(229.0f - t * 84.0f);
        int b = 255;
        layerPens[i] = CreatePen(PS_SOLID, 1, RGB(r, g, b));
    }

    SelectObject(memDC, layerPens[0]);

    for (const auto& seg : segments) {
        POINT s0 = ProjectPt(seg.p0);
        POINT s1 = ProjectPt(seg.p1);

        float zNorm = (seg.p1.z - bMin.z) / zRange;
        int penIdx = (std::clamp)((int)(zNorm * 15.99f), 0, 15);
        SelectObject(memDC, layerPens[penIdx]);

        MoveToEx(memDC, s0.x, s0.y, nullptr);
        LineTo(memDC, s1.x, s1.y);
    }

    for (int i = 0; i < 16; ++i)
        DeleteObject(layerPens[i]);

    SelectObject(memDC, oldBmp);
    DeleteDC(memDC);

    if (bits) {
        uint32_t* px = (uint32_t*)bits;
        size_t total = (size_t)width * height;
        for (size_t i = 0; i < total; ++i) {
            px[i] |= 0xFF000000;
        }
    }

    *outBitmap = hBmp;
    return true;
}

struct IgesDE {
    int type = 0;
    int p_ptr = 0;
    int trans_ptr = 0;
    int blank = 0;
    int subord = 0;
    int use = 0;
};

static std::vector<std::string> IgesSplitComma(const std::string& s) {
    std::vector<std::string> res;
    size_t start = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == ',') {
            res.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    if (start <= s.size()) res.push_back(s.substr(start));
    return res;
}

bool ParseIgesToMesh(const char* data, size_t size, MeshData& outMesh) {
    if (!data || size < 80) return false;

    std::unordered_map<int, IgesDE> deMap;
    std::unordered_map<int, std::string> pStmts;
    std::vector<int> de144;

    const char* p = data;
    const char* end = data + size;
    std::string curPStmt;
    int curPLine = 0;

    std::string l1;
    bool hasL1 = false;
    int l1Seq = 0;

    while (p < end) {
        const char* lineStart = p;
        while (p < end && *p != '\r' && *p != '\n')
            ++p;
        size_t lineLen = p - lineStart;
        if (p < end && *p == '\r') ++p;
        if (p < end && *p == '\n') ++p;

        if (lineLen >= 73) {
            char sec = lineStart[72];
            int seq = (int)strtol(lineStart + 73, nullptr, 10);

            if (sec == 'D') {
                if (!hasL1) {
                    l1.assign(lineStart, lineLen);
                    l1Seq = seq;
                    hasL1 = true;
                } else {
                    IgesDE de;
                    char buf[16]{};
                    auto ReadField = [&](const std::string& l, int start, int len) -> int {
                        if (start + len > (int)l.size()) return 0;
                        memcpy(buf, l.data() + start, len);
                        buf[len] = '\0';
                        return (int)strtol(buf, nullptr, 10);
                    };

                    de.type = ReadField(l1, 0, 8);
                    de.p_ptr = ReadField(l1, 8, 8);
                    de.trans_ptr = ReadField(l1, 48, 8);
                    if (l1.size() >= 72) {
                        de.blank = (l1[64] - '0') * 10 + (l1[65] - '0');
                        de.subord = (l1[66] - '0') * 10 + (l1[67] - '0');
                        de.use = (l1[68] - '0') * 10 + (l1[69] - '0');
                    }

                    deMap[l1Seq] = de;
                    if (de.type == 144) de144.push_back(l1Seq);
                    hasL1 = false;
                }
            } else if (sec == 'P') {
                size_t payloadLen = (std::min)(lineLen, (size_t)64);
                while (payloadLen > 0 && (lineStart[payloadLen - 1] == ' ' || lineStart[payloadLen - 1] == '\t'))
                    payloadLen--;
                if (curPStmt.empty()) curPLine = seq;
                curPStmt.append(lineStart, payloadLen);
                if (!curPStmt.empty() && curPStmt.back() == ';') {
                    curPStmt.pop_back();
                    pStmts[curPLine] = std::move(curPStmt);
                    curPStmt.clear();
                }
            }
        }
    }

    outMesh.vertices.clear();
    outMesh.indices.clear();

    auto AddTriangle = [&](const SV3& p0, const SV3& p1, const SV3& p2) {
        uint32_t b = (uint32_t)outMesh.vertices.size();
        Vertex3D v0{{(float)p0.x, (float)p0.y, (float)p0.z}, {0, 1, 0}};
        Vertex3D v1{{(float)p1.x, (float)p1.y, (float)p1.z}, {0, 1, 0}};
        Vertex3D v2{{(float)p2.x, (float)p2.y, (float)p2.z}, {0, 1, 0}};
        outMesh.vertices.push_back(v0);
        outMesh.vertices.push_back(v1);
        outMesh.vertices.push_back(v2);
        outMesh.indices.push_back(b);
        outMesh.indices.push_back(b + 1);
        outMesh.indices.push_back(b + 2);
    };

    auto ParseIgesFloat = [](const std::string& str) -> double {
        std::string s = str;
        for (char& c : s) {
            if (c == 'D' || c == 'd') c = 'E';
        }
        return FiniteNumber(s.c_str(), nullptr);
    };

    if (de144.empty()) {
        // Fallback: check for B-Rep Solid Topology (514 / 510 / 508 / 504 / 502)
        // 1. Extract Vertex List (502)
        std::unordered_map<int, std::vector<SV3>> vLists;
        for (const auto& [dSeq, de] : deMap) {
            if (de.type == 502) {
                auto pit = pStmts.find(de.p_ptr);
                if (pit != pStmts.end()) {
                    auto parts = IgesSplitComma(pit->second);
                    if (parts.size() >= 2) {
                        int numV = std::clamp((int)strtol(parts[1].c_str(), nullptr, 10), 0, (int)(parts.size() / 3));
                        std::vector<SV3> coords;
                        coords.reserve(numV);
                        for (int v = 0; v < numV; ++v) {
                            size_t idx = 2 + (size_t)v * 3;
                            if (idx + 2 < parts.size()) {
                                coords.push_back({ParseIgesFloat(parts[idx]), ParseIgesFloat(parts[idx + 1]),
                                                  ParseIgesFloat(parts[idx + 2])});
                            }
                        }
                        vLists[dSeq] = std::move(coords);
                    }
                }
            }
        }

        // 2. Extract Edge List (504)
        struct IgesEdge {
            int cPtr;
            int v1List;
            int v1Idx;
            int v2List;
            int v2Idx;
        };
        std::unordered_map<int, std::vector<IgesEdge>> eLists;
        for (const auto& [dSeq, de] : deMap) {
            if (de.type == 504) {
                auto pit = pStmts.find(de.p_ptr);
                if (pit != pStmts.end()) {
                    auto parts = IgesSplitComma(pit->second);
                    if (parts.size() >= 2) {
                        int numE = std::clamp((int)strtol(parts[1].c_str(), nullptr, 10), 0, (int)(parts.size() / 5));
                        std::vector<IgesEdge> edges;
                        edges.reserve(numE);
                        for (int e = 0; e < numE; ++e) {
                            size_t idx = 2 + (size_t)e * 5;
                            if (idx + 4 < parts.size()) {
                                edges.push_back(
                                    {(int)strtol(parts[idx].c_str(), nullptr, 10),
                                     (int)strtol(parts[idx + 1].c_str(), nullptr, 10),
                                     (int)strtol(parts[idx + 2].c_str(), nullptr, 10) - 1, // 1-based in IGES
                                     (int)strtol(parts[idx + 3].c_str(), nullptr, 10),
                                     (int)strtol(parts[idx + 4].c_str(), nullptr, 10) - 1});
                            }
                        }
                        eLists[dSeq] = std::move(edges);
                    }
                }
            }
        }

        // 3. Extract and triangulate Loops (508)
        for (const auto& [dSeq, de] : deMap) {
            if (de.type == 508) {
                auto pit = pStmts.find(de.p_ptr);
                if (pit != pStmts.end()) {
                    auto parts = IgesSplitComma(pit->second);
                    if (parts.size() >= 2) {
                        int numItems = std::clamp((int)strtol(parts[1].c_str(), nullptr, 10), 0, (int)parts.size());
                        std::vector<SV3> loopPts;
                        for (int item = 0; item < numItems; ++item) {
                            size_t idx = 2 + (size_t)item * 5;
                            if (idx + 3 < parts.size()) {
                                int elistPtr = (int)strtol(parts[idx + 1].c_str(), nullptr, 10);
                                int eIdx = (int)strtol(parts[idx + 2].c_str(), nullptr, 10) - 1;
                                int orient = (int)strtol(parts[idx + 3].c_str(), nullptr, 10);
                                auto eit = eLists.find(elistPtr);
                                if (eit != eLists.end() && eIdx >= 0 && (size_t)eIdx < eit->second.size()) {
                                    const auto& edge = eit->second[eIdx];
                                    int vUseList = (orient == 1) ? edge.v1List : edge.v2List;
                                    int vUseIdx = (orient == 1) ? edge.v1Idx : edge.v2Idx;
                                    auto vit = vLists.find(vUseList);
                                    if (vit != vLists.end() && vUseIdx >= 0 && (size_t)vUseIdx < vit->second.size()) {
                                        loopPts.push_back(vit->second[vUseIdx]);
                                    }
                                }
                            }
                        }

                        if (loopPts.size() >= 3) {
                            SV3 N{0, 0, 0};
                            size_t n = loopPts.size();
                            for (size_t k = 0; k < n; ++k) {
                                const auto& p0 = loopPts[k];
                                const auto& p1 = loopPts[(k + 1) % n];
                                N.x += (p0.y - p1.y) * (p0.z + p1.z);
                                N.y += (p0.z - p1.z) * (p0.x + p1.x);
                                N.z += (p0.x - p1.x) * (p0.y + p1.y);
                            }
                            N = snorm(N);
                            if (slen(N) > 1e-6) {
                                SV3 U = std::fabs(N.z) < 0.9 ? snorm(SV3{-N.y, N.x, 0}) : snorm(SV3{0, -N.z, N.y});
                                SV3 V = scross(N, U);

                                std::vector<std::vector<std::array<double, 2>>> poly(1);
                                poly[0].reserve(n);
                                for (const auto& pt : loopPts) {
                                    poly[0].push_back({sdot(pt, U), sdot(pt, V)});
                                }
                                auto triIndices = mapbox::earcut<uint32_t>(poly);
                                for (size_t t = 0; t + 2 < triIndices.size(); t += 3) {
                                    AddTriangle(loopPts[triIndices[t]], loopPts[triIndices[t + 1]],
                                                loopPts[triIndices[t + 2]]);
                                }
                            }
                        }
                    }
                }
            }
        }

        // 4. Fallback: check for B-spline surface grids (128) if no 508 loops produced geometry
        if (outMesh.indices.empty()) {
            for (const auto& [dSeq, de] : deMap) {
                if (de.type == 128) {
                    auto pit = pStmts.find(de.p_ptr);
                    if (pit != pStmts.end()) {
                        auto parts = IgesSplitComma(pit->second);
                        if (parts.size() >= 10) {
                            int k1 = (int)strtol(parts[1].c_str(), nullptr, 10);
                            int k2 = (int)strtol(parts[2].c_str(), nullptr, 10);
                            int m1 = (int)strtol(parts[3].c_str(), nullptr, 10);
                            int m2 = (int)strtol(parts[4].c_str(), nullptr, 10);
                            // Never more points than the record has numbers for.
                            const int most = (int)parts.size();
                            if (k1 < 0 || k2 < 0 || m1 < 0 || m2 < 0 || k1 >= most || k2 >= most || m1 >= most ||
                                m2 >= most || ((int64_t)k1 + 1) * ((int64_t)k2 + 1) > most)
                                continue;
                            int numU = k1 + 1;
                            int numV = k2 + 1;
                            int numUKnots = k1 + m1 + 2;
                            int numVKnots = k2 + m2 + 2;
                            int numCtrl = numU * numV;
                            size_t ctrlStart = 10 + numUKnots + numVKnots + numCtrl;
                            std::vector<std::vector<SV3>> grid;
                            for (int v = 0; v < numV; ++v) {
                                std::vector<SV3> row;
                                for (int u = 0; u < numU; ++u) {
                                    size_t idx = ctrlStart + ((size_t)v * numU + u) * 3;
                                    if (idx + 2 < parts.size()) {
                                        row.push_back({ParseIgesFloat(parts[idx]), ParseIgesFloat(parts[idx + 1]),
                                                       ParseIgesFloat(parts[idx + 2])});
                                    }
                                }
                                if ((int)row.size() == numU) grid.push_back(std::move(row));
                            }
                            if ((int)grid.size() == numV) {
                                for (int v = 0; v < numV - 1; ++v) {
                                    for (int u = 0; u < numU - 1; ++u) {
                                        AddTriangle(grid[v][u], grid[v][u + 1], grid[v + 1][u + 1]);
                                        AddTriangle(grid[v][u], grid[v + 1][u + 1], grid[v + 1][u]);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        if (outMesh.indices.empty()) return false;
    }

    // Build transformation matrices (124)
    std::unordered_map<int, std::array<double, 12>> matrices;
    for (const auto& [dSeq, de] : deMap) {
        if (de.type == 124) {
            auto it = pStmts.find(de.p_ptr);
            if (it != pStmts.end()) {
                auto parts = IgesSplitComma(it->second);
                if (parts.size() >= 13) {
                    std::array<double, 12> m{};
                    for (int i = 0; i < 12; ++i) {
                        m[i] = FiniteNumber(parts[i + 1].c_str(), nullptr);
                    }
                    matrices[dSeq] = m;
                }
            }
        }
    }

    auto ApplyTransform = [&](const SV3& pt, int transId) -> SV3 {
        auto it = matrices.find(transId);
        if (it == matrices.end()) return pt;
        const auto& m = it->second;
        return {m[0] * pt.x + m[1] * pt.y + m[2] * pt.z + m[3], m[4] * pt.x + m[5] * pt.y + m[6] * pt.z + m[7],
                m[8] * pt.x + m[9] * pt.y + m[10] * pt.z + m[11]};
    };

    auto SampleArc = [&](int dSeq, int numPts, std::vector<SV3>& out) {
        auto it = deMap.find(dSeq);
        if (it == deMap.end() || it->second.type != 100) return;
        auto pit = pStmts.find(it->second.p_ptr);
        if (pit == pStmts.end()) return;
        auto parts = IgesSplitComma(pit->second);
        if (parts.size() < 8) return;

        double zt = FiniteNumber(parts[1].c_str(), nullptr);
        double xc = FiniteNumber(parts[2].c_str(), nullptr);
        double yc = FiniteNumber(parts[3].c_str(), nullptr);
        double xs = FiniteNumber(parts[4].c_str(), nullptr);
        double ys = FiniteNumber(parts[5].c_str(), nullptr);
        double xe = FiniteNumber(parts[6].c_str(), nullptr);
        double ye = FiniteNumber(parts[7].c_str(), nullptr);

        double r = std::hypot(xs - xc, ys - yc);
        double a1 = std::atan2(ys - yc, xs - xc);
        double a2 = std::atan2(ye - yc, xe - xc);
        if (a2 <= a1) a2 += 2.0 * ST_PI;

        out.reserve(out.size() + numPts);
        for (int k = 0; k < numPts; ++k) {
            double ang = a1 + (a2 - a1) * (double)k / (double)(numPts - 1);
            SV3 pt{xc + r * std::cos(ang), yc + r * std::sin(ang), zt};
            out.push_back(ApplyTransform(pt, it->second.trans_ptr));
        }
    };

    // Curves are made of curves, and a damaged file can have one that contains itself.
    std::vector<int> curvesOpen;
    int curvesLeft = 200000, faceCurvesLeft = 0;
    auto SampleCurve = [&](auto self, int dSeq, int numPts, std::vector<SV3>& out) -> void {
        if (curvesOpen.size() > 16 || --curvesLeft < 0 || --faceCurvesLeft < 0) return;
        if (std::find(curvesOpen.begin(), curvesOpen.end(), dSeq) != curvesOpen.end()) return;
        curvesOpen.push_back(dSeq);
        struct Leave {
            std::vector<int>& open;
            ~Leave() { open.pop_back(); }
        } leave{curvesOpen};
        auto it = deMap.find(dSeq);
        if (it == deMap.end()) return;
        const auto& de = it->second;
        auto pit = pStmts.find(de.p_ptr);
        if (pit == pStmts.end()) return;
        auto parts = IgesSplitComma(pit->second);

        if (de.type == 110 && parts.size() >= 7) {
            SV3 p1{FiniteNumber(parts[1].c_str(), nullptr), FiniteNumber(parts[2].c_str(), nullptr),
                   FiniteNumber(parts[3].c_str(), nullptr)};
            SV3 p2{FiniteNumber(parts[4].c_str(), nullptr), FiniteNumber(parts[5].c_str(), nullptr),
                   FiniteNumber(parts[6].c_str(), nullptr)};
            out.push_back(ApplyTransform(p1, de.trans_ptr));
            out.push_back(ApplyTransform(p2, de.trans_ptr));
        } else if (de.type == 126 && parts.size() >= 10) {
            int k = (int)strtol(parts[1].c_str(), nullptr, 10);
            int m = (int)strtol(parts[2].c_str(), nullptr, 10);
            if (k < 0 || m < 0 || k >= (int)parts.size() || m >= (int)parts.size()) return;
            int numUKnots = k + m + 2;
            int numCtrl = k + 1;
            size_t ctrlStart = 7 + numUKnots + numCtrl;
            for (int i = 0; i < numCtrl; ++i) {
                size_t idx = ctrlStart + (size_t)i * 3;
                if (idx + 2 < parts.size()) {
                    SV3 cp{FiniteNumber(parts[idx].c_str(), nullptr), FiniteNumber(parts[idx + 1].c_str(), nullptr),
                           FiniteNumber(parts[idx + 2].c_str(), nullptr)};
                    out.push_back(ApplyTransform(cp, de.trans_ptr));
                }
            }
        } else if (de.type == 100) {
            SampleArc(dSeq, numPts, out);
        } else if (de.type == 102 && parts.size() >= 2) {
            int count = (int)strtol(parts[1].c_str(), nullptr, 10);
            for (int i = 0; i < count && i + 2 < (int)parts.size(); ++i) {
                int cId = (int)strtol(parts[i + 2].c_str(), nullptr, 10);
                std::vector<SV3> sub;
                self(self, cId, numPts, sub);
                if (out.empty()) {
                    out = std::move(sub);
                } else if (!sub.empty()) {
                    if (sdist(out.back(), sub.back()) < sdist(out.back(), sub.front())) {
                        std::reverse(sub.begin(), sub.end());
                    }
                    out.insert(out.end(), sub.begin() + 1, sub.end());
                }
            }
        } else if (de.type == 142 && parts.size() >= 5) {
            int cptr = (int)strtol(parts[4].c_str(), nullptr, 10);
            if (cptr > 0) self(self, cptr, numPts, out);
        }
    };

    for (int dSeq : de144) {
        faceCurvesLeft = 5000;
        const auto& de = deMap[dSeq];
        auto pit = pStmts.find(de.p_ptr);
        if (pit == pStmts.end()) continue;
        auto parts = IgesSplitComma(pit->second);
        if (parts.size() < 5) continue;

        int sPtr = (int)strtol(parts[1].c_str(), nullptr, 10);
        int n2 = (int)strtol(parts[3].c_str(), nullptr, 10);
        int outerPtr = (int)strtol(parts[4].c_str(), nullptr, 10);

        auto sit = deMap.find(sPtr);
        if (sit == deMap.end()) continue;
        int sType = sit->second.type;

        // Check if cylinder of revolution (120)
        if (sType == 120 && outerPtr > 0) {
            auto oit = deMap.find(outerPtr);
            if (oit != deMap.end()) {
                auto opit = pStmts.find(oit->second.p_ptr);
                if (opit != pStmts.end()) {
                    auto oParts = IgesSplitComma(opit->second);
                    if (oParts.size() >= 5) {
                        int c3dPtr = (int)strtol(oParts[4].c_str(), nullptr, 10);
                        auto c3dit = deMap.find(c3dPtr);
                        if (c3dit != deMap.end()) {
                            auto c3dpit = pStmts.find(c3dit->second.p_ptr);
                            if (c3dpit != pStmts.end()) {
                                auto compParts = IgesSplitComma(c3dpit->second);
                                std::vector<int> arcPtrs;
                                for (size_t i = 2; i < compParts.size(); ++i) {
                                    int sp = (int)strtol(compParts[i].c_str(), nullptr, 10);
                                    if (deMap[sp].type == 100) arcPtrs.push_back(sp);
                                }
                                if (arcPtrs.size() == 2) {
                                    const int N = 24;
                                    std::vector<SV3> arc1, arc2;
                                    SampleArc(arcPtrs[0], N, arc1);
                                    SampleArc(arcPtrs[1], N, arc2);
                                    if (arc1.size() == N && arc2.size() == N) {
                                        if (sdist(arc1[0], arc2.back()) < sdist(arc1[0], arc2.front())) {
                                            std::reverse(arc2.begin(), arc2.end());
                                        }
                                        for (int i = 0; i < N - 1; ++i) {
                                            AddTriangle(arc1[i], arc1[i + 1], arc2[i + 1]);
                                            AddTriangle(arc1[i], arc2[i + 1], arc2[i]);
                                        }
                                        continue;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // Planar or general surface: tessellate outer loop and holes with earcut
        std::vector<std::vector<SV3>> rings;
        if (outerPtr > 0) {
            std::vector<SV3> outer;
            SampleCurve(SampleCurve, outerPtr, 24, outer);
            if (outer.size() >= 3) {
                if (sdist(outer.front(), outer.back()) < 1e-4) outer.pop_back();
                if (outer.size() >= 3) rings.push_back(std::move(outer));
            }
        }

        for (int i = 0; i < n2 && i + 5 < (int)parts.size(); ++i) {
            int inPtr = (int)strtol(parts[i + 5].c_str(), nullptr, 10);
            if (inPtr > 0) {
                std::vector<SV3> hole;
                SampleCurve(SampleCurve, inPtr, 16, hole);
                if (hole.size() >= 3) {
                    if (sdist(hole.front(), hole.back()) < 1e-4) hole.pop_back();
                    if (hole.size() >= 3) rings.push_back(std::move(hole));
                }
            }
        }

        if (rings.empty()) continue;

        // Compute plane normal via Newell's method on outer ring
        const auto& outer = rings[0];
        SV3 N{0, 0, 0};
        for (size_t k = 0; k < outer.size(); ++k) {
            const SV3& p0 = outer[k];
            const SV3& p1 = outer[(k + 1) % outer.size()];
            N.x += (p0.y - p1.y) * (p0.z + p1.z);
            N.y += (p0.z - p1.z) * (p0.x + p1.x);
            N.z += (p0.x - p1.x) * (p0.y + p1.y);
        }
        N = snorm(N);
        if (slen(N) < 1e-6) continue;

        SV3 U = std::fabs(N.z) < 0.9 ? snorm(SV3{-N.y, N.x, 0}) : snorm(SV3{0, -N.z, N.y});
        SV3 V = scross(N, U);

        std::vector<std::vector<std::array<double, 2>>> poly;
        std::vector<SV3> allPts;
        for (const auto& r : rings) {
            std::vector<std::array<double, 2>> q;
            q.reserve(r.size());
            for (const auto& pt : r) {
                q.push_back({sdot(pt, U), sdot(pt, V)});
                allPts.push_back(pt);
            }
            poly.push_back(std::move(q));
        }

        auto triIndices = mapbox::earcut<uint32_t>(poly);
        if (triIndices.empty()) continue;

        for (size_t i = 0; i + 2 < triIndices.size(); i += 3) {
            AddTriangle(allPts[triIndices[i]], allPts[triIndices[i + 1]], allPts[triIndices[i + 2]]);
        }
    }

    if (outMesh.indices.empty()) return false;

    // Calculate bounds
    outMesh.bMin = {1e9f, 1e9f, 1e9f};
    outMesh.bMax = {-1e9f, -1e9f, -1e9f};
    for (const auto& v : outMesh.vertices) {
        outMesh.bMin.x = (std::min)(outMesh.bMin.x, v.pos.x);
        outMesh.bMin.y = (std::min)(outMesh.bMin.y, v.pos.y);
        outMesh.bMin.z = (std::min)(outMesh.bMin.z, v.pos.z);
        outMesh.bMax.x = (std::max)(outMesh.bMax.x, v.pos.x);
        outMesh.bMax.y = (std::max)(outMesh.bMax.y, v.pos.y);
        outMesh.bMax.z = (std::max)(outMesh.bMax.z, v.pos.z);
    }

    GenerateMeshNormals(outMesh);
    return true;
}

bool ParseIges(const char* data, size_t size, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!data || size < 32 || width == 0 || height == 0 || !outBitmap) return false;
    *outBitmap = nullptr;

    MeshData mesh;
    if (ParseIgesToMesh(data, size, mesh)) {
        if (SUCCEEDED(RenderMeshDataToBitmap(mesh, width, height, outBitmap))) {
            return true;
        }
    }

    std::vector<Segment3D> segments;
    segments.reserve(32768);

    Point3D bMin{1e9f, 1e9f, 1e9f};
    Point3D bMax{-1e9f, -1e9f, -1e9f};

    auto AddPtToBounds = [&](const Point3D& pt) {
        bMin.x = (std::min)(bMin.x, pt.x);
        bMax.x = (std::max)(bMax.x, pt.x);
        bMin.y = (std::min)(bMin.y, pt.y);
        bMax.y = (std::max)(bMax.y, pt.y);
        bMin.z = (std::min)(bMin.z, pt.z);
        bMax.z = (std::max)(bMax.z, pt.z);
    };

    const char* p = data;
    const char* end = data + size;

    std::string stmt;
    stmt.reserve(256);

    while (p < end) {
        const char* lineStart = p;
        while (p < end && *p != '\n' && *p != '\r')
            ++p;
        size_t lineLen = p - lineStart;
        if (p < end && *p == '\r') ++p;
        if (p < end && *p == '\n') ++p;

        if (lineLen >= 73 && lineStart[72] == 'P') {
            size_t payloadLen = (std::min)(lineLen, (size_t)64);
            while (payloadLen > 0 && (lineStart[payloadLen - 1] == ' ' || lineStart[payloadLen - 1] == '\t')) {
                payloadLen--;
            }
            stmt.append(lineStart, payloadLen);
            if (!stmt.empty() && stmt.back() == ';') {
                stmt.pop_back();

                if (stmt.rfind("110,", 0) == 0) {
                    const char* sp = stmt.c_str() + 4;
                    char* nextN = nullptr;
                    float x1 = strtof(sp, &nextN);
                    sp = (*nextN == ',') ? nextN + 1 : nextN;
                    float y1 = strtof(sp, &nextN);
                    sp = (*nextN == ',') ? nextN + 1 : nextN;
                    float z1 = strtof(sp, &nextN);
                    sp = (*nextN == ',') ? nextN + 1 : nextN;
                    float x2 = strtof(sp, &nextN);
                    sp = (*nextN == ',') ? nextN + 1 : nextN;
                    float y2 = strtof(sp, &nextN);
                    sp = (*nextN == ',') ? nextN + 1 : nextN;
                    float z2 = strtof(sp, &nextN);
                    float dx = x2 - x1, dy = y2 - y1, dz = z2 - z1;
                    float len = std::sqrt(dx * dx + dy * dy + dz * dz);
                    if (len > 1e-4f) {
                        segments.push_back({{x1, y1, z1}, {x2, y2, z2}});
                        AddPtToBounds({x1, y1, z1});
                        AddPtToBounds({x2, y2, z2});
                    }
                } else if (stmt.rfind("126,", 0) == 0) {
                    const char* sp = stmt.c_str() + 4;
                    char* nextN = nullptr;
                    long K = strtol(sp, &nextN, 10);
                    sp = (*nextN == ',') ? nextN + 1 : nextN;
                    long M = strtol(sp, &nextN, 10);
                    sp = (*nextN == ',') ? nextN + 1 : nextN;
                    K = std::clamp(K, 0L, (long)stmt.size());
                    M = std::clamp(M, 0L, (long)stmt.size());
                    long numKnots = K + M + 2;
                    long numWeights = K + 1;
                    long skipCount = 4 + numKnots + numWeights;
                    for (long s = 0; s < skipCount && *sp; ++s) {
                        strtof(sp, &nextN);
                        sp = (*nextN == ',') ? nextN + 1 : nextN;
                    }
                    std::vector<Point3D> ctrlPts;
                    ctrlPts.reserve(K + 1);
                    for (long i = 0; i <= K && *sp; ++i) {
                        float cx = strtof(sp, &nextN);
                        sp = (*nextN == ',') ? nextN + 1 : nextN;
                        float cy = strtof(sp, &nextN);
                        sp = (*nextN == ',') ? nextN + 1 : nextN;
                        float cz = strtof(sp, &nextN);
                        sp = (*nextN == ',') ? nextN + 1 : nextN;
                        ctrlPts.push_back({cx, cy, cz});
                    }
                    for (size_t i = 0; i + 1 < ctrlPts.size(); ++i) {
                        segments.push_back({ctrlPts[i], ctrlPts[i + 1]});
                        AddPtToBounds(ctrlPts[i]);
                        AddPtToBounds(ctrlPts[i + 1]);
                    }
                } else if (stmt.rfind("100,", 0) == 0) {
                    const char* sp = stmt.c_str() + 4;
                    char* nextN = nullptr;
                    float zt = strtof(sp, &nextN);
                    sp = (*nextN == ',') ? nextN + 1 : nextN;
                    (void)strtof(sp, &nextN);
                    sp = (*nextN == ',') ? nextN + 1 : nextN;
                    (void)strtof(sp, &nextN);
                    sp = (*nextN == ',') ? nextN + 1 : nextN;
                    float xs = strtof(sp, &nextN);
                    sp = (*nextN == ',') ? nextN + 1 : nextN;
                    float ys = strtof(sp, &nextN);
                    sp = (*nextN == ',') ? nextN + 1 : nextN;
                    float xe = strtof(sp, &nextN);
                    sp = (*nextN == ',') ? nextN + 1 : nextN;
                    float ye = strtof(sp, &nextN);
                    segments.push_back({{xs, ys, zt}, {xe, ye, zt}});
                    AddPtToBounds({xs, ys, zt});
                    AddPtToBounds({xe, ye, zt});
                }

                stmt.clear();
                if (segments.size() >= 50000) break;
            }
        }
    }

    if (segments.empty() || bMin.x > bMax.x) return false;
    return RenderSegmentsToBitmap(segments, bMin, bMax, width, height, outBitmap);
}

bool ReadSourceText(LPCWSTR filePath, IStream* stream, std::vector<char>& outBuf) {
    if (stream) {
        STATSTG stat{};
        if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart > 0) {
            size_t total = (size_t)stat.cbSize.QuadPart;
            size_t readLen = (std::min)(total, (size_t)100 * 1024 * 1024);
            outBuf.resize(readLen + 1);
            LARGE_INTEGER zero{};
            stream->Seek(zero, STREAM_SEEK_SET, nullptr);
            size_t totalRead = 0;
            while (totalRead < readLen) {
                ULONG read = 0;
                HRESULT hr = stream->Read(outBuf.data() + totalRead, (ULONG)(readLen - totalRead), &read);
                if (FAILED(hr) || read == 0) break;
                totalRead += read;
            }
            if (totalRead > 0) {
                outBuf[totalRead] = '\0';
                outBuf.resize(totalRead);
                return true;
            }
        }
    }
    if (filePath && *filePath) {
        HANDLE hFile = CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hFile != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER li;
            if (GetFileSizeEx(hFile, &li) && li.QuadPart > 0) {
                size_t total = (size_t)li.QuadPart;
                size_t readLen = (std::min)(total, (size_t)100 * 1024 * 1024);
                outBuf.resize(readLen + 1);
                DWORD read = 0;
                ReadFile(hFile, outBuf.data(), (DWORD)readLen, &read, nullptr);
                CloseHandle(hFile);
                if (read > 0) {
                    outBuf[read] = '\0';
                    outBuf.resize(read);
                    return true;
                }
            } else {
                CloseHandle(hFile);
            }
        }
    }
    return false;
}

} // namespace

bool StepHasFaces(const char* data, size_t size) {
    const std::string_view all(data, size);
    return all.find("ADVANCED_FACE") != std::string_view::npos || all.find("FACE_SURFACE") != std::string_view::npos;
}

bool ReadStepModel(const char* data, size_t size, mp::LoadedModel& out) {
    if (!data || size < 32 || std::string_view(data, size).find("ISO-10303") == std::string_view::npos) return false;
    // The reader's number functions need the text to end in a zero
    const std::string text(data, size);
    StepTess tess(text.data(), text.size());
    bool partly = false;
    if (!tess.assemble(out.mesh, partly)) return false;
    out.format = "STEP";
    out.note = partly ? "only partly shown" : "";
    out.error.clear();
    return true;
}

HRESULT RenderStepStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<char> buf;
    if (!ReadSourceText(nullptr, stream, buf)) return E_FAIL;
    return ParseStep(buf.data(), buf.size(), width, height, outBitmap) ? S_OK : E_FAIL;
}

HRESULT RenderStepToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<char> buf;
    if (!ReadSourceText(filePath, nullptr, buf)) return E_FAIL;
    return ParseStep(buf.data(), buf.size(), width, height, outBitmap) ? S_OK : E_FAIL;
}

HRESULT RenderStepStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;

    std::vector<char> buf;
    if (ReadSourceText(nullptr, stream, buf)) {
        MeshData mesh;
        if (ParseStepToMesh(buf.data(), buf.size(), mesh)) {
            if (SUCCEEDED(RenderMeshDataToWindow(mesh, hwnd))) {
                return S_OK;
            }
        }
    }

    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderStepStreamToBitmap(stream, width, height, &bitmap);
    if (FAILED(hr)) return hr;

    HDC windowDc = GetDC(hwnd);
    HDC memoryDc = CreateCompatibleDC(windowDc);
    HGDIOBJ old = SelectObject(memoryDc, bitmap);

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);

    HBRUSH bgBrush = CreateSolidBrush(IsHostDarkMode() ? RGB(32, 32, 32) : RGB(243, 243, 243));
    FillRect(windowDc, &rc, bgBrush);
    DeleteObject(bgBrush);

    float scale = (std::min)((float)width / bm.bmWidth, (float)height / bm.bmHeight);
    int destW = (int)(bm.bmWidth * scale);
    int destH = (int)(bm.bmHeight * scale);
    int destX = (int)((width - destW) / 2);
    int destY = (int)((height - destH) / 2);

    SetStretchBltMode(windowDc, HALFTONE);
    StretchBlt(windowDc, destX, destY, destW, destH, memoryDc, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);

    SelectObject(memoryDc, old);
    DeleteDC(memoryDc);
    ReleaseDC(hwnd, windowDc);
    DeleteObject(bitmap);
    return S_OK;
}

HRESULT RenderStepToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;

    std::vector<char> buf;
    if (ReadSourceText(filePath, nullptr, buf)) {
        MeshData mesh;
        if (ParseStepToMesh(buf.data(), buf.size(), mesh)) {
            if (SUCCEEDED(RenderMeshDataToWindow(mesh, hwnd))) {
                return S_OK;
            }
        }
    }

    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderStepStreamToWindow(stream.Get(), hwnd);
}

HRESULT RenderIgesStreamToBitmap(IStream* stream, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!stream || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<char> buf;
    if (!ReadSourceText(nullptr, stream, buf)) return E_FAIL;
    return ParseIges(buf.data(), buf.size(), width, height, outBitmap) ? S_OK : E_FAIL;
}

HRESULT RenderIgesToBitmap(const wchar_t* filePath, UINT width, UINT height, HBITMAP* outBitmap) {
    if (!filePath || !outBitmap) return E_INVALIDARG;
    *outBitmap = nullptr;
    std::vector<char> buf;
    if (!ReadSourceText(filePath, nullptr, buf)) return E_FAIL;
    return ParseIges(buf.data(), buf.size(), width, height, outBitmap) ? S_OK : E_FAIL;
}

HRESULT RenderIgesStreamToWindow(IStream* stream, HWND hwnd) {
    if (!stream || !IsWindow(hwnd)) return E_INVALIDARG;

    std::vector<char> buf;
    if (ReadSourceText(nullptr, stream, buf)) {
        MeshData mesh;
        if (ParseIgesToMesh(buf.data(), buf.size(), mesh)) {
            if (SUCCEEDED(RenderMeshDataToWindow(mesh, hwnd))) {
                return S_OK;
            }
        }
    }

    RECT rc{};
    GetClientRect(hwnd, &rc);
    UINT width = (UINT)(std::max)(1L, rc.right - rc.left);
    UINT height = (UINT)(std::max)(1L, rc.bottom - rc.top);

    HBITMAP bitmap = nullptr;
    HRESULT hr = RenderIgesStreamToBitmap(stream, width, height, &bitmap);
    if (FAILED(hr)) return hr;

    HDC windowDc = GetDC(hwnd);
    HDC memoryDc = CreateCompatibleDC(windowDc);
    HGDIOBJ old = SelectObject(memoryDc, bitmap);

    BITMAP bm{};
    GetObjectW(bitmap, sizeof(bm), &bm);

    HBRUSH bgBrush = CreateSolidBrush(IsHostDarkMode() ? RGB(32, 32, 32) : RGB(243, 243, 243));
    FillRect(windowDc, &rc, bgBrush);
    DeleteObject(bgBrush);

    float scale = (std::min)((float)width / bm.bmWidth, (float)height / bm.bmHeight);
    int destW = (int)(bm.bmWidth * scale);
    int destH = (int)(bm.bmHeight * scale);
    int destX = (int)((width - destW) / 2);
    int destY = (int)((height - destH) / 2);

    SetStretchBltMode(windowDc, HALFTONE);
    StretchBlt(windowDc, destX, destY, destW, destH, memoryDc, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);

    SelectObject(memoryDc, old);
    DeleteDC(memoryDc);
    ReleaseDC(hwnd, windowDc);
    DeleteObject(bitmap);
    return S_OK;
}

HRESULT RenderIgesToWindow(const wchar_t* filePath, HWND hwnd) {
    if (!filePath || !IsWindow(hwnd)) return E_INVALIDARG;

    std::vector<char> buf;
    if (ReadSourceText(filePath, nullptr, buf)) {
        MeshData mesh;
        if (ParseIgesToMesh(buf.data(), buf.size(), mesh)) {
            if (SUCCEEDED(RenderMeshDataToWindow(mesh, hwnd))) {
                return S_OK;
            }
        }
    }

    ComPtr<IStream> stream;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    return RenderIgesStreamToWindow(stream.Get(), hwnd);
}
