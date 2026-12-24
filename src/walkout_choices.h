#pragma once
#include <array>
#include <charconv>
#include <cstdint>
#include <random>
#include <string_view>

namespace bd::gpu::walkout {
inline constexpr std::array<std::string_view, 9> colors{
  "auto","ice","indigo","red","emerald","amber","cyan","crimson","white"
};
inline constexpr std::array<std::string_view, 3> effects{"none","sparks","flames"};
struct Look {
  int color = 0;
  int pyro = -1;
  bool shells = false;
};
struct Pair {
  Look blue, red;
  int rejected = 0;
  bool conflict = false;
};

inline std::string_view trim(std::string_view s) {
  const auto first=s.find_first_not_of(" \t\r\n");
  return first==s.npos ? std::string_view{} : s.substr(first,s.find_last_not_of(" \t\r\n")-first+1);
}
template<size_t N>
inline int indexOf(const std::array<std::string_view,N>& values, std::string_view s) {
  for (size_t i=0;i<N;i++) if (values[i]==s) return int(i);
  return -1;
}
// Comma-separated slot=palette[:pyro]. Parse only on the first entrance.
// Unknown entries are independent, and the last valid rule for a slot wins.
inline Pair parse(std::string_view config, uint32_t blue, uint32_t red) {
  Pair pair;
  while (!config.empty()) {
    const auto comma=config.find(',');
    auto token=trim(config.substr(0,comma));
    config.remove_prefix(comma==config.npos ? config.size() : comma+1);
    if (token.empty()) continue;
    const auto eq=token.find('=');
    auto slot=trim(token.substr(0,eq));
    if (eq==token.npos || slot.empty()) { ++pair.rejected; continue; }
    uint32_t id=0;
    const auto end=slot.data()+slot.size();
    auto status=std::from_chars(slot.data(),end,id);
    const auto spec=token.substr(eq+1);
    const auto sep=spec.find(':');
    const int color=indexOf(colors,trim(spec.substr(0,sep)));
    const auto fx=sep==spec.npos ? std::string_view("auto") : trim(spec.substr(sep+1));
    const int pyro=indexOf(effects,fx);
    if (status.ec!=std::errc{} || status.ptr!=end || !id || color<0 || (pyro<0 && fx!="auto")) {
      ++pair.rejected;
      continue;
    }
    if (id==blue) pair.blue={color,pyro};
    if (id==red) pair.red={color,pyro};
  }
  return pair;
}
template<class Generator>
inline Pair choose(std::string_view config, uint32_t blue, uint32_t red, bool pyro, Generator& rng) {
  auto pair=parse(config,blue,red);
  auto excluding=[&](int used) {
    int i=std::uniform_int_distribution<int>(1,int(colors.size())-1-(used!=0))(rng);
    return used && i>=used ? i+1 : i;
  };
  // Reserve a specified palette before rolling the other corner. If two
  // explicit colors collide, retain the first entrance and both effect rules.
  if (pair.blue.color && pair.blue.color==pair.red.color) {
    pair.conflict=true;
    pair.red.color=0;
  }
  if (!pair.blue.color) pair.blue.color=excluding(pair.red.color);
  if (!pair.red.color) pair.red.color=excluding(pair.blue.color);
  const bool autoBlue=pair.blue.pyro<0,autoRed=pair.red.pyro<0;
  for (Look* look : {&pair.blue,&pair.red}) {
    if (!pyro) look->pyro=0;
    else if (look->pyro<0) look->pyro=std::uniform_int_distribution<int>(0,2)(rng);
  }
  // Roll once per entrance plan. Respect manual effects and quiet walks.
  std::bernoulli_distribution extra(.5);
  pair.blue.shells=autoBlue && pair.blue.pyro>0 && extra(rng);
  pair.red.shells=autoRed && pair.red.pyro>0 && extra(rng);
  return pair;
}

struct Entrance {
  uint32_t match{}, script{};
  Pair pair{};
  bool current(uint32_t m, uint32_t s) const { return m && s && match==m && script==s; }
  void reset() { *this={}; }
  const Look& look(bool red) const { return red ? pair.red : pair.blue; }
};
}
