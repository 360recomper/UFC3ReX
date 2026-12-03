#pragma once
// ---- fighter card record label per venue (claude/venue-record-label; FINDINGS-pancrase-look.md) ----
// The PRIDE fighter card's third stat label "PRIDE RECORD:" (generic.ytx group 0x687720AC #99, key hash 0x305F8C86,
// UTF-16BE, 13 characters at file offset 0x1271C) is fetched once per card build by sub_82D36660 through the text
// manager lookup sub_82B29CB0(text manager, 0x305F8C86, 0) - the only code that uses that hash, call returning to
// 0x82D36C68 - and copied into the card's text widget. A venue with stage/venue_<id>_recordlabel.txt (written by
// build_venues.py from the spec key "record_label", e.g. venue 75 PANCRASE 1995: "RECORD:") gets its own label in that
// lookup's result. Nothing in the loaded ytx buffer is written: the lookup's answer is swapped for our own UTF-16BE
// string, and only when the call site, the hash and the stock text the lookup returned ("PRIDE RECORD:", checked in
// full up to its terminator) all match. Every other venue, lookup and language gets the stock answer, so there is
// nothing to put back when the venue changes (each card build looks the label up again).
// sub_82B29CB0 already has one hook (titles.h, venue header + titles screen texts through ufc3_titles::g_text_override);
// this chains onto that override rather than adding a second hook on the function.
namespace ufc3_venue_text {
constexpr uint32_t kRecordLabelHash = 0x305F8C86;   // FNV-1 of the ytx key; generic.ytx group 0x687720AC #99
constexpr uint32_t kRecordLabelLr = 0x82D36C68;     // return address of sub_82D36660's lookup of that hash
constexpr char kStockRecordLabel[] = "PRIDE RECORD:";

inline void (*g_prev_text)(PPCContext& ctx, uint8_t* base, uint32_t hash) = nullptr;

// UTF-16BE string at guest address a equals the ASCII text s, terminator included.
inline bool GuestTextIs(uint8_t* base, uint32_t a, const char* s) {
  size_t n = std::strlen(s);
  if (a < 0x10000 || !ufc3_venues::GuestReadable(a, uint32_t(2 * (n + 1)))) return false;
  for (size_t i = 0; i <= n; ++i) {
    uint16_t ch = uint16_t(base[a + 2 * i] << 8 | base[a + 2 * i + 1]);
    if (ch != uint16_t(uint8_t(s[i]))) return false;   // s[n] = 0 checks the terminator
  }
  return true;
}

inline void OnText(PPCContext& ctx, uint8_t* base, uint32_t hash) {
  if (g_prev_text) g_prev_text(ctx, base, hash);
  if (hash != kRecordLabelHash || uint32_t(ctx.lr) != kRecordLabelLr) return;
  using namespace ufc3_venues;
  std::string dir = VenueMediaDir(base);   // "v<id>" while an extra venue is active on its base stage, else ""
  const std::string* label = nullptr;
  if (!dir.empty() && g_active >= 0 && !Venues()[g_active].record_label.empty())
    label = &Venues()[g_active].record_label;
  if (!label) {
    REXLOG_INFO("[venues] fighter card label: stock (venue {})", dir.empty() ? "stock" : dir);
    return;
  }
  if (!GuestTextIs(base, ctx.r3.u32, kStockRecordLabel)) {
    REXLOG_WARN("[venues] fighter card label ({}): lookup gave {:08X}, not the stock '{}', left alone", dir,
                ctx.r3.u32, kStockRecordLabel);
    return;
  }
  uint32_t g = ufc3_tscreen::GuestW(base, *label);   // UTF-16BE, NUL-terminated, kept for the session
  if (!g) return;
  ctx.r3.u64 = g;
  REXLOG_INFO("[venues] fighter card label ({}): '{}' -> '{}'", dir, kStockRecordLabel, *label);
}
inline const bool kVenueTextHook = (g_prev_text = ufc3_titles::g_text_override, ufc3_titles::g_text_override = &OnText,
                                    true);
}  // namespace ufc3_venue_text
