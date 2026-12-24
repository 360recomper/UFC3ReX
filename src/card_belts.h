#pragma once
// Event Mode: the promotion whose belt a bout is for, picked per fight and independent of the venue.
//
// A card has eight 12-byte rows at card+60: u32 red, u32 blue, u16 flags. Flags bits 0-2 are the title kind, 3-5 the
// referee, 6-8 the weight class and 15 our Open Weight mark. Bits 9-11 hold promo+1 here, so 0 (every older card) is
// AUTO. The native save, load and slot copies move the row whole. The choice belongs to the row, not to the fighters:
// a rematch on the same card keeps its own. The event name and its venue tag are not involved.
//
// The game's two card resets keep bits 9-15, so their hooks (career_hot_trace_calls.h) call ClearAll.
// Callers pass a live card (ufc3_event::Card), 0 = none.
#include <cstdint>

#include <rex/ppc/context.h>

namespace ufc3_belt_choice {
constexpr int kAuto = -1, kPromoCount = 4, kRows = 8;  // 0 UFC, 1 PRIDE, 2 WEC, 3 STRIKEFORCE (titles.h Promo)
constexpr int kShift = 9;
constexpr uint16_t kMask = 7u << kShift;
static_assert((kMask & 0x81FFu) == 0, "native fields and the Open Weight mark");
constexpr uint32_t kSettings = 0x83541FE0, kCursor = kSettings + 0x32964, kOrder = 0x820119A0;
constexpr uint32_t kPerBoutLr = 0x82232AA4;

inline uint32_t Load16(const uint8_t* b, uint32_t a) { return uint32_t(b[a]) << 8 | b[a + 1]; }
inline uint32_t Load32(const uint8_t* b, uint32_t a) { return Load16(b, a) << 16 | Load16(b, a + 2); }
inline uint32_t FlagsAt(uint32_t card, int row) {
  return card >= 0x10000 && row >= 0 && row < kRows ? card + 60 + 12 * uint32_t(row) + 8 : 0;
}
inline void Store(uint8_t* b, uint32_t at, uint32_t code) {
  const uint32_t v = (Load16(b, at) & ~uint32_t(kMask)) | code << kShift;
  b[at] = uint8_t(v >> 8);
  b[at + 1] = uint8_t(v);
}

// row = the native row (EVE_MS: scene+304). An unknown promo or row changes nothing.
inline void Set(uint8_t* b, uint32_t card, int row, int promo) {
  const uint32_t at = FlagsAt(card, row);
  if (at && promo >= kAuto && promo < kPromoCount) Store(b, at, uint32_t(promo + 1));
}
inline int Get(uint8_t* b, uint32_t card, int row) {
  const uint32_t at = FlagsAt(card, row);
  if (!at) return kAuto;
  const int code = int((Load16(b, at) & kMask) >> kShift);
  return code <= kPromoCount ? code - 1 : kAuto;
}
inline void ClearAll(uint8_t* b, uint32_t card) {
  for (int row = 0; row < kRows; ++row)
    if (const uint32_t at = FlagsAt(card, row)) Store(b, at, 0);
}

// The choice of the bout being set up. At 0x82232AA4 (every bout) the game still holds its row: r28 = card,
// r24 = card + 12 * row. At Stage (0x8234D3E4) the cursor may still be -1, so that answer is the opener's and only
// provisional. Rows are not in playing order: index -> slot (card+496+8n) -> row (table at 0x820119A0).
inline int Playing(uint8_t* b, uint32_t card, PPCContext& ctx) {
  if (card < 0x10000) return kAuto;
  const uint32_t n = (Load16(b, card + 156) >> 4) & 15;
  if (n < 1 || n > uint32_t(kRows)) return kAuto;
  if (uint32_t(ctx.lr) == kPerBoutLr && ctx.r28.u32 == card) {
    const uint32_t off = ctx.r24.u32 - card;
    if (off % 12 == 0 && off / 12 < n) return Get(b, card, int(off / 12));
  }
  const int cursor = int8_t(b[kCursor]);
  const uint32_t i = cursor < 0 ? 0 : uint32_t(cursor);
  if (i >= n) return kAuto;
  const uint32_t slot = b[card + 496 + 8 * n + i];
  if (slot >= n) return kAuto;
  for (uint32_t row = 0; row < n; ++row)
    if (Load32(b, kOrder + 32 * (n - 1) + 4 * row) == slot) return Get(b, card, int(row));
  return kAuto;
}
}  // namespace ufc3_belt_choice
