// Lid runtime T3 (src/native/ufc_lid_blend.cpp, native renderer only): a fighter's eyelids drawn from open / half /
// shut vertex keys (any number of keys, 2..8) instead of lid-bone skinning. --ufc3_lid_blend=<fighter id>, default 0
// = off; more fighters with ufc3_lid_blend_more, sidecars with ufc3_lid_blend_file.
//
// Keyed by identity, not by order: the lidkeys sidecar (format: ufc_lid_keys.h) lists each moving vertex once by its
// route-B manifest identity (EA vertex id / donor vertex id), and the manifest (face-tools routeb_build.py
// manifest.json, read as written) gives every final sub-piece's index count, vertex count, palette and per-vertex
// identities. So every copy of a vertex in every sub-piece (7.0-8.1) gets the same delta, and a rebuild with other
// weights / another split still resolves. Extra stock meshes (lashes) come as 'piece' blocks by local index.
//
// Per indexed draw (before the geometry is bound): index count + vertex count pick candidate pieces; the buffer's
// rest positions must equal the sidecar's open positions times one uniform load scale (median <= 0.1 mm, max
// <= 0.5 mm) or the buffer is left alone: stock heads, other fighters, the opponent and every other mesh are never
// written (on = off for them). For a matched piece: the game's lid pose this frame (lid skinning matrix relative to
// Bip Head's, as a rotation, projected on the sidecar's closed pose) gives w per lid bone; positions become live +
// scale * delta(w), normal and tangent (10:11:11 in stream 0) are turned by the rotation n0 -> n(w) of the welded
// head's normals in the sidecar; w = 0 writes the game's own bytes back. Swelling stays additive (its arrays are
// deltas in other streams). ride_head 1 (stock lids) puts Bip Head's matrix into the lid slots for that draw only.
#pragma once

#include <cstdint>
#include <string>

namespace bd::gpu {
// hooks/draw.cpp, D3DDevice_DrawIndexedVertices_hook, before SvrBindDrawGeometry.
void UfcLidBlendBeforeDraw(uint32_t device_guest, uint32_t index_count);
// After the draw is recorded: puts back the palette slots BeforeDraw overwrote (ride_head).
void UfcLidBlendAfterDraw(uint32_t device_guest);

// Photo-mode commands (ufc_photo.cpp): mode 0 = off (the game's own bytes and skinning), 1 = on (game signal),
// 2 = forced w (every lid) for shape checks in a frozen frame.
void UfcLidBlendSetMode(int mode, float forced_w);
// 'lidblend arm': at the next real blink (upper lid from under 0.3 past 0.5) photo mode enters and freezes.
void UfcLidBlendArmBlinkFreeze();
// 'lidblend armswell': at the first frame the primary fighter's head draws with a swell constant (c227) over 0.05.
void UfcLidBlendArmSwellFreeze();
// 'lidblend view <n>': lidcam looks at fighter #n (0 = ufc3_lid_blend, 1.. = ufc3_lid_blend_more).
void UfcLidBlendViewFighter(int index);
// 'lidblend test <bits>': ufc3_lid_blend_test bits at run time (A/B in one frozen frame).
void UfcLidBlendSetTest(int bits);
// The target fighter's eye midpoint and face forward in world space this frame (false = not drawn yet).
bool UfcLidBlendEyeView(float eye[3], float forward[3], float up[3]);
}  // namespace bd::gpu
