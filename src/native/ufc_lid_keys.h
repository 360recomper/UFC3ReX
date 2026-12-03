// Lid runtime T3, data side (no game / renderer dependencies: tools/lid_runtime/lidkeys_unit.cpp builds it alone for
// the offline checks). ufc_lid_blend.cpp is the game side.
//
// SIDECAR FORMAT "lidkeys 1" (text, one item per line, '#' starts a comment; written by face-tools T4 or
// tools/lid_runtime/lidkeys.py, which also documents how each field is made):
//
//   lidkeys 1
//   fighter <id>                     label for logs
//   manifest <path>                  route-B manifest.json (relative to this file; default: manifest.json beside it;
//                                    'manifest none' = no manifest, only 'piece' blocks below)
//   scale <s>                        expected load scale pac -> vertex buffer (the runtime fits its own per buffer and
//                                    only logs this one beside it)
//   keys <K> <w0> .. <wK-1>          key count and each key's blend weight, ascending; key 0 = open = the rest mesh
//   interp linear|quadratic          between keys: piecewise linear, or (K = 3 only) the parabola through all three
//   wrange <lo> <hi>                 clamp of the game's blend weight (default 0 1)
//   drive eye|lid                  eye (default): every vertex of an eye follows that eye's TOP lid bone, so the lids
//                                    always meet when shut; lid: upper-lid vertices follow the top bone, lower-lid
//                                    vertices the low bone (the game moves them in other ratios; a gap can open)
//   normals keep|turn                keep (default): normal / tangent bytes untouched, as the game's own lid skinning
//                                    leaves them (measured); turn: turned by the key frames (n, t below)
//   ride_head 0|1                    1: in matched draws the lid bones' palette slots carry Bip Head's matrix (the
//                                    shapes replace lid-bone skinning, e.g. stock heads); restored after the draw
//   bone head <name>                 palette name of the head bone (default "Bip Head")
//   bone <0..3> <name>               lid bones: 0 l_top_eye, 1 l_low_eye, 2 r_top_eye, 3 r_low_eye (defaults)
//   closed <0..3> <rx> <ry> <rz>     the game's closed pose of that lid bone: rotation vector (degrees) of
//                                    S_head^-1 S_lid. The game's w for a bone = its rotation vector this frame
//                                    projected on this one (1 = closed)
//   view <c xyz> <f xyz> <u xyz>     eye midpoint, face forward, face up (pac space) for photo-mode cameras
//   k <ns> <id> <side> <part> <open xyz> <n0 xyz> <t0 xyz> { <d xyz> <n xyz> <t xyz> } x (K - 1)
//                                    one vertex identity: ns 'e' = manifest ea_vertex id, 'd' = donor_vertex id.
//                                    side 0 = fighter's left eye (l_*), 1 = right; part 0 = upper lid (driven by
//                                    the top bone), 1 = lower lid (low bone). open = rest position (pac space, the
//                                    runtime's fingerprint), n0 / t0 = normal and UV tangent of the welded head at
//                                    rest, then per key k >= 1 the position delta (pac space) and the welded normal
//                                    and tangent at that key (the frame (n, t) gives the surface's turn).
//                                    Every copy of the identity in every sub-piece gets this one entry.
//   piece <name> <index count> <vertex count> <palette names, comma separated>
//                                    an extra mesh addressed by local vertex index (lashes, stock heads without a
//                                    manifest); its vertices follow as
//   pv <local index> <side> <part> <open xyz> <n0 xyz> <t0 xyz> { <d xyz> <n xyz> <t xyz> } x (K - 1)
//
// Vertex normals and tangents in the buffer are turned by the rotation of the frame (n0, t0) -> (n(w), t(w)), so
// at w = 0 every byte equals the game's own (on = off), and copies with equal inputs get equal outputs.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ufc_lid {

constexpr int kMaxKeys = 8;

struct KeyEntry {
  int side = 0, part = 0;
  float open[3]{};
  float n[kMaxKeys][3]{};  // n[0] = rest normal
  float t[kMaxKeys][3]{};  // reference tangent carried with the surface (t[0] at rest): with n it fixes the frame
  float d[kMaxKeys][3]{};  // d[0] = 0
};

struct PieceVert {
  uint32_t local = 0;  // vertex index in the mesh
  int key = 0;         // index into Sidecar::keys
};

struct Piece {
  std::string name;  // "7.0" (stock piece.sub-piece, manifest) or a 'piece' block's name
  uint32_t index_count = 0, nverts = 0;
  std::vector<std::string> palette;
  int head_slot = -1;
  int lid_slot[4] = {-1, -1, -1, -1};
  std::vector<PieceVert> verts;
};

struct Sidecar {
  int version = 0;
  std::string fighter, path, manifest_path;
  float scale = 1.0f;
  int nkeys = 0;
  float keyw[kMaxKeys]{};
  bool quadratic = false;
  float wlo = 0.0f, whi = 1.0f;
  bool ride_head = false;
  bool drive_lid = false;  // 'drive lid'
  // 'normals keep' (default): the game's own normal / tangent bytes stay; 'normals turn': turned by the key frames.
  // Measured (runs lidrt_n1 MGM / lidrt_n2 PRIDE, stock 312, keys = its own lid skinning): the game does NOT turn lid
  // normals with the lid bones. Eye strip vs the game's own frame: positions only 2.68 / 1.45 mean levels, turned
  // normals 10.46 / 4.84 (lid up to +7 luma lighter). DHEN3N pack checked against the shader decode (x q/512, y z
  // q/1024): not the cause.
  bool turn_normals = false;
  std::string head_bone = "Bip Head";
  std::string lid_bone[4] = {"l_top_eye", "l_low_eye", "r_top_eye", "r_low_eye"};
  float closed[4][3]{};
  bool have_view = false;
  float view[9]{};
  std::vector<KeyEntry> keys;
  std::vector<Piece> pieces;
  // load report
  size_t manifest_pieces = 0, manifest_dropped = 0, ids_ea = 0, ids_donor = 0, ids_unused = 0;
};

// Reads the sidecar and its manifest. False + err on any format error (the runtime then leaves the fighter alone).
bool LoadSidecar(const std::string &path, Sidecar &out, std::string &err);

// Blend weights of each key at w (clamped to wrange): out[k], sum 1 for linear / quadratic.
void KeyWeights(const Sidecar &s, float w, float out[kMaxKeys]);

// Position delta (pac space) and blended (unnormalised) normal of one entry for given key weights.
void Eval(const Sidecar &s, const KeyEntry &e, const float kw[kMaxKeys], float d[3], float n[3], float t[3] = nullptr);

// Rotation taking the frame (n0, t0) to (n, t) (each orthonormalised, t projected off n), applied to v. This is the
// surface's own turn: a normal-only (minimal) rotation turned the tangents differently from the game's skinning and
// the normal map shaded the moving lid lighter (run lidrt_a, blink on vs off).
void RotateFrame(const float n0[3], const float t0[3], const float n[3], const float t[3], const float v[3],
                 float out[3]);

// Minimal rotation taking unit a to unit b, applied to v.
void RotateLike(const float a[3], const float b[3], const float v[3], float out[3]);

// 10:11:11 signed normalised (x bits 0-9, y 10-20, z 21-31), the head vertex buffers' normal / tangent.
void Unpack1011(uint32_t w, float v[3]);
uint32_t Pack1011(const float v[3]);

// Rotation vector (degrees) of a 3x3 (row-major in a 3x4) matrix's rotation part.
void RotVec(const float m[3][4], float rv[3]);

// ---- vertex-buffer side, shared by the runtime and the offline unit check (big-endian 32-bit words, as the
// game's physical vertex buffers hold them)
struct Layout {
  uint32_t stride = 0;
  int pos = 0;    // float3 position offset in stream 0
  int nrm = -1;   // 10:11:11 normal offset (-1 = none / not touched)
  int tan = -1;   // 10:11:11 tangent offset (-1 = none / not touched)
};
constexpr int kLiveBytes = 20;  // per listed vertex: position 12, normal 4, tangent 4 (raw buffer bytes)

float LoadBE(const uint8_t *p);
void StoreBE(uint8_t *p, float f);
uint32_t LoadBE32(const uint8_t *p);
void StoreBE32(uint8_t *p, uint32_t w);

// The piece's listed vertices' raw bytes (kLiveBytes each) from the buffer.
void CaptureLive(const Piece &pc, const Layout &lay, const uint8_t *vb, std::vector<uint8_t> &live);

// Uniform scale live = s * open (least squares) and the residual median / max / p90 (pac units, cm). Every piece of
// one head must use the SAME scale (each piece's own fit differs in the last bits, and copies in two pieces then moved
// apart by an ulp: unit check U1), so the fit snaps to a value in 'known' (scales already used for this fighter) within
// 2e-5, else to the sidecar's 'scale' within 2e-5, else it is rounded to 1e-6. (A snap tolerance of 2e-4 was too
// loose: heads sit ~175 cm from the origin, 1.2e-4 off = 0.2 mm everywhere and the fingerprint failed, run lidrt_d.)
void FitScale(const Sidecar &s, const Piece &pc, const std::vector<uint8_t> &live, float &scale, float &med,
              float &mx, float *p90 = nullptr, const std::vector<float> *known = nullptr);

// True when every listed vertex's live normal (and tangent) decodes to unit length within 10 %.
bool UnitNormals(const Piece &pc, const Layout &lay, const std::vector<uint8_t> &live);

// Writes the piece's listed vertices for lid-bone weights bw[0..3] (l top, l low, r top, r low): position = live +
// scale * delta(w), normal / tangent = live turned by n0 -> n(w). w = 0 (after wrange) writes the live bytes back.
// 'wrote' gets the bytes written (kLiveBytes per vertex). normals = false leaves normal / tangent bytes alone.
void WriteVerts(const Sidecar &s, const Piece &pc, const float bw[4], float scale, const Layout &lay, bool normals,
                const std::vector<uint8_t> &live, uint8_t *vb, std::vector<uint8_t> &wrote, bool positions = true);

}  // namespace ufc_lid
