// ufc3 - a fighter's name for the PRIDE stage screens and the opening ceremony, whose lettering has A-Z, 0-9, - and ' only.
// Other names fell back to the fighter's number (v1.4.0: 121 for a name with an n-tilde, 345 / 346 for "Gracie (Gi)").
#pragma once

#include <cstdint>
#include <string>

namespace gp_open {
inline std::string Plain(const std::string& s) {
  static constexpr char kFold[] = "AAAAAAACEEEEIIIIDNOOOOO*OUUUUY**aaaaaaaceeeeiiiidnooooo*ouuuuy*y";  // Latin-1 C0..FF
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    uint8_t c = static_cast<uint8_t>(s[i]);
    if (c == 0xC3 && i + 1 < s.size() && (static_cast<uint8_t>(s[i + 1]) & 0xC0) == 0x80)
      c = 0xC0 | (static_cast<uint8_t>(s[++i]) & 0x3F);  // the same letters in UTF-8
    out += c >= 0xC0 && kFold[c - 0xC0] != '*' ? kFold[c - 0xC0] : static_cast<char>(c);
  }
  const size_t note = out.find(" (");  // "Gracie (Gi)": the outfit, not the name
  if (note != std::string::npos && note) out.resize(note);
  return out;
}
}  // namespace gp_open
