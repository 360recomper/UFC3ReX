// Lid runtime T3, data side: see ufc_lid_keys.h for the sidecar format.
#include "ufc_lid_keys.h"

// No fused multiply-add: a vertex's copies sit at different places in different pieces' loops, and FMA in one code
// path but not another (vector body / scalar tail) moved copies apart by one float ulp (unit check U1).
#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <unordered_map>

namespace ufc_lid {
namespace {

// ---- minimal JSON reader (objects, arrays, numbers, strings, true / false / null): the route-B manifest
struct Json {
  enum Kind { kNull, kBool, kNum, kStr, kArr, kObj } kind = kNull;
  double num = 0;
  std::string str;
  std::vector<Json> arr;
  std::vector<std::pair<std::string, Json>> obj;
  const Json *get(const char *key) const {
    for (const auto &kv : obj)
      if (kv.first == key)
        return &kv.second;
    return nullptr;
  }
};

struct JsonParser {
  const char *p, *end;
  std::string err;
  void ws() {
    while (p < end && std::isspace(static_cast<unsigned char>(*p)))
      ++p;
  }
  bool fail(const char *what) {
    if (err.empty())
      err = what;
    return false;
  }
  bool str(std::string &out) {
    if (p >= end || *p != '"')
      return fail("string expected");
    ++p;
    while (p < end && *p != '"') {
      if (*p == '\\' && p + 1 < end) {
        ++p;
        switch (*p) {
        case 'n': out += '\n'; break;
        case 't': out += '\t'; break;
        case 'u':  // manifest names are ASCII; keep the escape's low byte
          if (end - p >= 5) {
            out += char(std::strtol(std::string(p + 1, p + 5).c_str(), nullptr, 16) & 0x7F);
            p += 4;
          }
          break;
        default: out += *p;
        }
        ++p;
      } else {
        out += *p++;
      }
    }
    if (p >= end)
      return fail("unterminated string");
    ++p;
    return true;
  }
  bool value(Json &v, int depth = 0) {
    if (depth > 64)
      return fail("too deep");
    ws();
    if (p >= end)
      return fail("value expected");
    if (*p == '{') {
      v.kind = Json::kObj;
      ++p;
      ws();
      if (p < end && *p == '}') {
        ++p;
        return true;
      }
      for (;;) {
        ws();
        std::string k;
        if (!str(k))
          return false;
        ws();
        if (p >= end || *p != ':')
          return fail("':' expected");
        ++p;
        v.obj.emplace_back(std::move(k), Json{});
        if (!value(v.obj.back().second, depth + 1))
          return false;
        ws();
        if (p < end && *p == ',') {
          ++p;
          continue;
        }
        if (p < end && *p == '}') {
          ++p;
          return true;
        }
        return fail("',' or '}' expected");
      }
    }
    if (*p == '[') {
      v.kind = Json::kArr;
      ++p;
      ws();
      if (p < end && *p == ']') {
        ++p;
        return true;
      }
      for (;;) {
        v.arr.emplace_back();
        if (!value(v.arr.back(), depth + 1))
          return false;
        ws();
        if (p < end && *p == ',') {
          ++p;
          continue;
        }
        if (p < end && *p == ']') {
          ++p;
          return true;
        }
        return fail("',' or ']' expected");
      }
    }
    if (*p == '"') {
      v.kind = Json::kStr;
      return str(v.str);
    }
    if (end - p >= 4 && !std::strncmp(p, "true", 4)) {
      v.kind = Json::kBool, v.num = 1, p += 4;
      return true;
    }
    if (end - p >= 5 && !std::strncmp(p, "false", 5)) {
      v.kind = Json::kBool, v.num = 0, p += 5;
      return true;
    }
    if (end - p >= 4 && !std::strncmp(p, "null", 4)) {
      v.kind = Json::kNull, p += 4;
      return true;
    }
    char *e = nullptr;
    const std::string tok(p, std::min<size_t>(size_t(end - p), 64));
    v.num = std::strtod(tok.c_str(), &e);
    if (e == tok.c_str())
      return fail("bad token");
    v.kind = Json::kNum;
    p += e - tok.c_str();
    return true;
  }
};

bool ReadFile(const std::string &path, std::string &out) {
  std::ifstream f(path, std::ios::binary);
  if (!f)
    return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return true;
}

bool ReadFloats(std::istringstream &in, float *v, int n) {
  for (int i = 0; i < n; ++i)
    if (!(in >> v[i]))
      return false;
  return true;
}

// open + n0 + (d, n) x (K - 1)
bool ReadEntryBody(std::istringstream &in, int nkeys, KeyEntry &e) {
  if (!ReadFloats(in, e.open, 3) || !ReadFloats(in, e.n[0], 3) || !ReadFloats(in, e.t[0], 3))
    return false;
  for (int k = 1; k < nkeys; ++k)
    if (!ReadFloats(in, e.d[k], 3) || !ReadFloats(in, e.n[k], 3) || !ReadFloats(in, e.t[k], 3))
      return false;
  return true;
}

void ResolveSlots(const Sidecar &s, Piece &pc) {
  for (size_t i = 0; i < pc.palette.size(); ++i) {
    if (pc.palette[i] == s.head_bone)
      pc.head_slot = int(i);
    for (int b = 0; b < 4; ++b)
      if (pc.palette[i] == s.lid_bone[b])
        pc.lid_slot[b] = int(i);
  }
}

}  // namespace

bool LoadSidecar(const std::string &path, Sidecar &out, std::string &err) {
  Sidecar s;
  s.path = path;
  std::ifstream f(path);
  if (!f) {
    err = "cannot open " + path;
    return false;
  }
  std::unordered_map<long long, int> ea_key, donor_key;  // identity -> keys index
  std::string line;
  int lineno = 0;
  Piece *extra = nullptr;
  bool have_manifest_line = false;
  while (std::getline(f, line)) {
    ++lineno;
    const size_t hash = line.find('#');
    if (hash != std::string::npos)
      line.resize(hash);
    std::istringstream in(line);
    std::string k;
    if (!(in >> k))
      continue;
    auto bad = [&](const char *what) {
      err = path + ":" + std::to_string(lineno) + ": " + what;
      return false;
    };
    if (lineno == 1 || s.version == 0) {
      if (k != "lidkeys" || !(in >> s.version) || s.version != 1)
        return bad("not a 'lidkeys 1' file");
      continue;
    }
    if (k == "fighter") {
      in >> s.fighter;
    } else if (k == "manifest") {
      std::getline(in >> std::ws, s.manifest_path);
      have_manifest_line = true;
    } else if (k == "scale") {
      in >> s.scale;
    } else if (k == "keys") {
      if (!(in >> s.nkeys) || s.nkeys < 2 || s.nkeys > kMaxKeys || !ReadFloats(in, s.keyw, s.nkeys))
        return bad("keys: 2..8 key weights expected");
      if (s.keyw[0] != 0.0f)
        return bad("keys: key 0 must be w 0 (the open rest mesh)");
      for (int i = 1; i < s.nkeys; ++i)
        if (!(s.keyw[i] > s.keyw[i - 1]))
          return bad("keys: weights must ascend");
    } else if (k == "interp") {
      std::string m;
      in >> m;
      if (m != "linear" && m != "quadratic")
        return bad("interp: linear or quadratic");
      s.quadratic = m == "quadratic";
    } else if (k == "wrange") {
      in >> s.wlo >> s.whi;
    } else if (k == "drive") {
      std::string m;
      in >> m;
      if (m != "eye" && m != "lid")
        return bad("drive: eye or lid");
      s.drive_lid = m == "lid";
    } else if (k == "normals") {
      std::string m;
      in >> m;
      if (m != "keep" && m != "turn")
        return bad("normals: keep or turn");
      s.turn_normals = m == "turn";
    } else if (k == "ride_head") {
      int v = 0;
      in >> v;
      s.ride_head = v != 0;
    } else if (k == "bone") {
      std::string which, name;
      in >> which;
      std::getline(in >> std::ws, name);
      while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back())))
        name.pop_back();
      if (which == "head")
        s.head_bone = name;
      else if (which.size() == 1 && which[0] >= '0' && which[0] <= '3')
        s.lid_bone[which[0] - '0'] = name;
      else
        return bad("bone: head or 0..3");
    } else if (k == "closed") {
      int b = -1;
      in >> b;
      if (b < 0 || b > 3 || !ReadFloats(in, s.closed[b], 3))
        return bad("closed <0..3> rx ry rz");
    } else if (k == "view") {
      if (!ReadFloats(in, s.view, 9))
        return bad("view: 9 numbers");
      s.have_view = true;
    } else if (k == "k") {
      if (!s.nkeys)
        return bad("'k' before 'keys'");
      std::string ns;
      long long id = -1;
      KeyEntry e;
      if (!(in >> ns >> id >> e.side >> e.part) || (ns != "e" && ns != "d") || !ReadEntryBody(in, s.nkeys, e))
        return bad("k <e|d> <id> <side> <part> <open> <n0> {<d> <n>}");
      auto &map = ns == "e" ? ea_key : donor_key;
      if (map.count(id))
        return bad("identity listed twice");
      map[id] = int(s.keys.size());
      s.keys.push_back(e);
    } else if (k == "piece") {
      if (!s.nkeys)
        return bad("'piece' before 'keys'");
      s.pieces.emplace_back();
      extra = &s.pieces.back();
      std::string pal;
      if (!(in >> extra->name >> extra->index_count >> extra->nverts))
        return bad("piece <name> <index count> <vertex count> <palette>");
      std::getline(in >> std::ws, pal);
      std::istringstream ps(pal);
      std::string nm;
      while (std::getline(ps, nm, ',')) {
        while (!nm.empty() && std::isspace(static_cast<unsigned char>(nm.back())))
          nm.pop_back();
        size_t a = 0;
        while (a < nm.size() && std::isspace(static_cast<unsigned char>(nm[a])))
          ++a;
        extra->palette.push_back(nm.substr(a));
      }
    } else if (k == "pv") {
      if (!extra)
        return bad("'pv' before 'piece'");
      KeyEntry e;
      uint32_t local = 0;
      if (!(in >> local >> e.side >> e.part) || !ReadEntryBody(in, s.nkeys, e))
        return bad("pv <local> <side> <part> <open> <n0> {<d> <n>}");
      if (local >= extra->nverts)
        return bad("pv: local index past the vertex count");
      extra->verts.push_back({local, int(s.keys.size())});
      s.keys.push_back(e);
    } else {
      return bad("unknown item");
    }
  }
  if (!s.version) {
    err = path + ": empty";
    return false;
  }
  if (!s.nkeys) {
    err = path + ": no 'keys' line";
    return false;
  }
  if (s.quadratic && s.nkeys != 3) {
    err = path + ": interp quadratic needs exactly 3 keys";
    return false;
  }
  for (auto &e : s.keys)
    e.side = e.side ? 1 : 0, e.part = e.part ? 1 : 0;
  // the manifest: one Piece per final sub-piece that holds at least one listed identity
  if (!have_manifest_line)
    s.manifest_path = "manifest.json";
  if (s.manifest_path != "none") {
    std::filesystem::path mp(s.manifest_path);
    if (mp.is_relative())
      mp = std::filesystem::path(path).parent_path() / mp;
    s.manifest_path = mp.string();
    std::string text;
    if (!ReadFile(s.manifest_path, text)) {
      err = "cannot open manifest " + s.manifest_path;
      return false;
    }
    JsonParser jp{text.data(), text.data() + text.size(), {}};
    Json root;
    if (!jp.value(root)) {
      err = "manifest " + s.manifest_path + ": " + jp.err;
      return false;
    }
    const Json *pieces = root.get("pieces");
    if (!pieces || pieces->kind != Json::kArr) {
      err = "manifest " + s.manifest_path + ": no 'pieces' array";
      return false;
    }
    std::vector<char> used_ea(s.keys.size(), 0);
    for (const Json &pj : pieces->arr) {
      const Json *ic = pj.get("index_count"), *nv = pj.get("vertices"), *ea = pj.get("ea_vertex"),
                 *dv = pj.get("donor_vertex"), *pal = pj.get("palette"), *sp = pj.get("stock_piece"),
                 *sub = pj.get("sub_piece");
      if (!ic || !nv || !ea || ea->kind != Json::kArr || !pal || pal->kind != Json::kArr) {
        err = "manifest " + s.manifest_path + ": piece without index_count / vertices / ea_vertex / palette";
        return false;
      }
      ++s.manifest_pieces;
      Piece pc;
      pc.name = (sp ? std::to_string(int(sp->num)) : std::string("?")) + "." +
                (sub ? std::to_string(int(sub->num)) : std::string("?"));
      pc.index_count = uint32_t(ic->num);
      pc.nverts = uint32_t(nv->num);
      if (ea->arr.size() != pc.nverts || (dv && dv->kind == Json::kArr && dv->arr.size() != pc.nverts)) {
        err = "manifest " + s.manifest_path + ": piece " + pc.name + " ea_vertex / donor_vertex length != vertices";
        return false;
      }
      for (const Json &n : pal->arr)
        pc.palette.push_back(n.str);
      for (uint32_t i = 0; i < pc.nverts; ++i) {
        const long long e_id = (long long)ea->arr[i].num;
        int key = -1;
        if (e_id >= 0) {
          auto it = ea_key.find(e_id);
          if (it != ea_key.end())
            key = it->second;
        } else if (dv && dv->kind == Json::kArr) {
          const long long d_id = (long long)dv->arr[i].num;
          auto it = donor_key.find(d_id);
          if (d_id >= 0 && it != donor_key.end())
            key = it->second;
        }
        if (key >= 0) {
          pc.verts.push_back({i, key});
          used_ea[size_t(key)] = 1;
        }
      }
      if (pc.verts.empty()) {
        ++s.manifest_dropped;
        continue;
      }
      s.pieces.push_back(std::move(pc));
    }
    for (const auto &kv : ea_key)
      s.ids_ea += 1, s.ids_unused += used_ea[size_t(kv.second)] ? 0 : 1;
    for (const auto &kv : donor_key)
      s.ids_donor += 1, s.ids_unused += used_ea[size_t(kv.second)] ? 0 : 1;
  }
  for (auto &pc : s.pieces)
    ResolveSlots(s, pc);
  out = std::move(s);
  return true;
}

void KeyWeights(const Sidecar &s, float w, float out[kMaxKeys]) {
  for (int k = 0; k < kMaxKeys; ++k)
    out[k] = 0.0f;
  w = std::clamp(w, s.wlo, s.whi);
  const int K = s.nkeys;
  const float *x = s.keyw;
  if (s.quadratic && K == 3) {
    out[0] = (w - x[1]) * (w - x[2]) / ((x[0] - x[1]) * (x[0] - x[2]));
    out[1] = (w - x[0]) * (w - x[2]) / ((x[1] - x[0]) * (x[1] - x[2]));
    out[2] = (w - x[0]) * (w - x[1]) / ((x[2] - x[0]) * (x[2] - x[1]));
    return;
  }
  // piecewise linear; outside [x0, xK-1] the end segment is extended
  int j = 0;
  while (j < K - 2 && w > x[j + 1])
    ++j;
  const float t = (w - x[j]) / (x[j + 1] - x[j]);
  out[j] = 1.0f - t;
  out[j + 1] = t;
}

void Eval(const Sidecar &s, const KeyEntry &e, const float kw[kMaxKeys], float d[3], float n[3], float t[3]) {
  for (int c = 0; c < 3; ++c) {
    d[c] = 0.0f;
    n[c] = 0.0f;
    if (t)
      t[c] = 0.0f;
  }
  for (int k = 0; k < s.nkeys; ++k) {
    if (kw[k] == 0.0f)
      continue;
    for (int c = 0; c < 3; ++c) {
      d[c] += kw[k] * e.d[k][c];
      n[c] += kw[k] * e.n[k][c];
      if (t)
        t[c] += kw[k] * e.t[k][c];
    }
  }
}

void RotateLike(const float a_in[3], const float b_in[3], const float v[3], float out[3]) {
  auto unit = [](const float *x, float *o) {
    const float l = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
    for (int c = 0; c < 3; ++c)
      o[c] = l > 1e-12f ? x[c] / l : 0.0f;
    return l > 1e-12f;
  };
  float a[3], b[3];
  if (!unit(a_in, a) || !unit(b_in, b)) {
    std::memcpy(out, v, sizeof(float) * 3);
    return;
  }
  const float ax[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
  const float s = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
  const float c = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
  if (s < 1e-7f) {
    if (c > 0) {
      std::memcpy(out, v, sizeof(float) * 3);
      return;
    }
    // opposite: half turn about any axis normal to a
    float t[3] = {std::fabs(a[0]) < 0.9f ? 1.0f : 0.0f, std::fabs(a[0]) < 0.9f ? 0.0f : 1.0f, 0.0f};
    float k[3] = {a[1] * t[2] - a[2] * t[1], a[2] * t[0] - a[0] * t[2], a[0] * t[1] - a[1] * t[0]};
    unit(k, k);
    const float kv = k[0] * v[0] + k[1] * v[1] + k[2] * v[2];
    for (int i = 0; i < 3; ++i)
      out[i] = 2.0f * kv * k[i] - v[i];
    return;
  }
  const float k[3] = {ax[0] / s, ax[1] / s, ax[2] / s};
  const float kv = k[0] * v[0] + k[1] * v[1] + k[2] * v[2];
  const float kxv[3] = {k[1] * v[2] - k[2] * v[1], k[2] * v[0] - k[0] * v[2], k[0] * v[1] - k[1] * v[0]};
  for (int i = 0; i < 3; ++i)
    out[i] = v[i] * c + kxv[i] * s + k[i] * kv * (1.0f - c);
}

void RotateFrame(const float n0[3], const float t0[3], const float n[3], const float t[3], const float v[3],
                 float out[3]) {
  // orthonormal bases (t', b, n) at rest and at w; R = B1 B0^T
  auto basis = [](const float *nn, const float *tt, float B[3][3]) {
    float l = std::sqrt(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
    if (l < 1e-12f)
      return false;
    float N[3] = {nn[0] / l, nn[1] / l, nn[2] / l};
    const float d = tt[0] * N[0] + tt[1] * N[1] + tt[2] * N[2];
    float T[3] = {tt[0] - d * N[0], tt[1] - d * N[1], tt[2] - d * N[2]};
    l = std::sqrt(T[0] * T[0] + T[1] * T[1] + T[2] * T[2]);
    if (l < 1e-6f)
      return false;
    for (int c = 0; c < 3; ++c)
      T[c] /= l;
    const float Bv[3] = {N[1] * T[2] - N[2] * T[1], N[2] * T[0] - N[0] * T[2], N[0] * T[1] - N[1] * T[0]};
    for (int c = 0; c < 3; ++c)
      B[c][0] = T[c], B[c][1] = Bv[c], B[c][2] = N[c];
    return true;
  };
  float B0[3][3], B1[3][3];
  if (!basis(n0, t0, B0) || !basis(n, t, B1)) {
    RotateLike(n0, n, v, out);
    return;
  }
  float local[3];
  for (int j = 0; j < 3; ++j)
    local[j] = B0[0][j] * v[0] + B0[1][j] * v[1] + B0[2][j] * v[2];
  for (int i = 0; i < 3; ++i)
    out[i] = B1[i][0] * local[0] + B1[i][1] * local[1] + B1[i][2] * local[2];
}

void Unpack1011(uint32_t w, float v[3]) {
  auto field = [](uint32_t bits, int n) {
    const int32_t m = (1 << (n - 1)) - 1;
    int32_t q = int32_t(bits & ((1u << n) - 1));
    if (q & (1 << (n - 1)))
      q -= 1 << n;
    return std::max(-1.0f, float(q) / float(m));
  };
  v[0] = field(w, 10);
  v[1] = field(w >> 10, 11);
  v[2] = field(w >> 21, 11);
}

uint32_t Pack1011(const float v[3]) {
  static const int bits[3] = {10, 11, 11}, shift[3] = {0, 10, 21};
  uint32_t out = 0;
  for (int c = 0; c < 3; ++c) {
    const int32_t m = (1 << (bits[c] - 1)) - 1;
    const int32_t q = int32_t(std::lround(std::clamp(v[c], -1.0f, 1.0f) * float(m)));
    out |= (uint32_t(q) & ((1u << bits[c]) - 1)) << shift[c];
  }
  return out;
}

void RotVec(const float m[3][4], float rv[3]) {
  const float v[3] = {0.5f * (m[2][1] - m[1][2]), 0.5f * (m[0][2] - m[2][0]), 0.5f * (m[1][0] - m[0][1])};
  const float s = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  const float c = 0.5f * (m[0][0] + m[1][1] + m[2][2] - 1.0f);
  if (s < 1e-7f) {
    rv[0] = rv[1] = rv[2] = 0;
    return;
  }
  const float ang = std::atan2(s, c) * 57.29578f;
  for (int k = 0; k < 3; ++k)
    rv[k] = v[k] / s * ang;
}

uint32_t LoadBE32(const uint8_t *p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
void StoreBE32(uint8_t *p, uint32_t w) {
  p[0] = uint8_t(w >> 24), p[1] = uint8_t(w >> 16), p[2] = uint8_t(w >> 8), p[3] = uint8_t(w);
}
float LoadBE(const uint8_t *p) {
  const uint32_t w = LoadBE32(p);
  float f;
  std::memcpy(&f, &w, 4);
  return f;
}
void StoreBE(uint8_t *p, float f) {
  uint32_t w;
  std::memcpy(&w, &f, 4);
  StoreBE32(p, w);
}

void CaptureLive(const Piece &pc, const Layout &lay, const uint8_t *vb, std::vector<uint8_t> &live) {
  live.assign(pc.verts.size() * kLiveBytes, 0);
  for (size_t i = 0; i < pc.verts.size(); ++i) {
    const uint8_t *v = vb + size_t(pc.verts[i].local) * lay.stride;
    uint8_t *o = live.data() + i * kLiveBytes;
    std::memcpy(o, v + lay.pos, 12);
    if (lay.nrm >= 0)
      std::memcpy(o + 12, v + lay.nrm, 4);
    if (lay.tan >= 0)
      std::memcpy(o + 16, v + lay.tan, 4);
  }
}

void FitScale(const Sidecar &s, const Piece &pc, const std::vector<uint8_t> &live, float &scale, float &med,
              float &mx, float *p90, const std::vector<float> *known) {
  double lo = 0, oo = 0;
  for (size_t i = 0; i < pc.verts.size(); ++i) {
    const KeyEntry &e = s.keys[size_t(pc.verts[i].key)];
    for (int c = 0; c < 3; ++c) {
      lo += double(LoadBE(live.data() + i * kLiveBytes + 4 * c)) * e.open[c];
      oo += double(e.open[c]) * e.open[c];
    }
  }
  scale = oo > 0 ? float(lo / oo) : 1.0f;
  bool snapped = false;
  if (known)
    for (float k : *known)
      if (!snapped && std::fabs(scale - k) < 2e-5f)
        scale = k, snapped = true;
  if (!snapped && std::fabs(scale - s.scale) < 2e-5f)
    scale = s.scale, snapped = true;
  if (!snapped)
    scale = float(std::round(double(scale) * 1e6) / 1e6);
  std::vector<float> dist;
  dist.reserve(pc.verts.size());
  for (size_t i = 0; i < pc.verts.size(); ++i) {
    const KeyEntry &e = s.keys[size_t(pc.verts[i].key)];
    float dd = 0;
    for (int c = 0; c < 3; ++c) {
      const float r = LoadBE(live.data() + i * kLiveBytes + 4 * c) / (scale != 0 ? scale : 1.0f) - e.open[c];
      dd += r * r;
    }
    dist.push_back(std::sqrt(dd));
  }
  std::sort(dist.begin(), dist.end());
  med = dist.empty() ? 0 : dist[dist.size() / 2];
  mx = dist.empty() ? 0 : dist.back();
  if (p90)
    *p90 = dist.empty() ? 0 : dist[std::min(dist.size() - 1, dist.size() * 9 / 10)];
}

bool UnitNormals(const Piece &pc, const Layout &lay, const std::vector<uint8_t> &live) {
  for (size_t i = 0; i < pc.verts.size(); ++i) {
    for (int which = 0; which < 2; ++which) {
      if ((which == 0 ? lay.nrm : lay.tan) < 0)
        continue;
      float v[3];
      Unpack1011(LoadBE32(live.data() + i * kLiveBytes + 12 + 4 * which), v);
      const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
      if (l < 0.9f || l > 1.1f)
        return false;
    }
  }
  return true;
}

void WriteVerts(const Sidecar &s, const Piece &pc, const float bw[4], float scale, const Layout &lay, bool normals,
                const std::vector<uint8_t> &live, uint8_t *vb, std::vector<uint8_t> &wrote, bool positions) {
  wrote.assign(live.begin(), live.end());
  for (size_t i = 0; i < pc.verts.size(); ++i) {
    const KeyEntry &e = s.keys[size_t(pc.verts[i].key)];
    const uint8_t *lv = live.data() + i * kLiveBytes;
    uint8_t *out = wrote.data() + i * kLiveBytes;
    const float w = std::clamp(bw[2 * e.side + (s.drive_lid ? e.part : 0)], s.wlo, s.whi);
    if (w != 0.0f) {
      float kw[kMaxKeys], d[3], n[3], t[3];
      KeyWeights(s, w, kw);
      Eval(s, e, kw, d, n, t);
      if (positions)
        for (int c = 0; c < 3; ++c)
          StoreBE(out + 4 * c, LoadBE(lv + 4 * c) + scale * d[c]);
      if (normals) {
        for (int which = 0; which < 2; ++which) {
          if ((which == 0 ? lay.nrm : lay.tan) < 0)
            continue;
          float v[3], r[3];
          Unpack1011(LoadBE32(lv + 12 + 4 * which), v);
          RotateFrame(e.n[0], e.t[0], n, t, v, r);
          const float l = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
          if (l > 1e-6f)
            for (int c = 0; c < 3; ++c)
              r[c] /= l;
          StoreBE32(out + 12 + 4 * which, Pack1011(r));
        }
      }
    }
    uint8_t *v = vb + size_t(pc.verts[i].local) * lay.stride;
    std::memcpy(v + lay.pos, out, 12);
    if (lay.nrm >= 0)
      std::memcpy(v + lay.nrm, out + 12, 4);
    if (lay.tan >= 0)
      std::memcpy(v + lay.tan, out + 16, 4);
  }
}

}  // namespace ufc_lid
