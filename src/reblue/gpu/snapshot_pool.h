#pragma once
#include <algorithm>
#include <cstdint>
#include <list>
#include <memory>
#include <unordered_map>
#include <vector>

namespace bd::gpu::snapshot {
using Bytes = std::vector<std::uint8_t>;
using Tail = std::vector<Bytes>;

// The native 2D builder determines mip dimensions and aligned pitches from
// format, width and height. The ordered byte arrays include the row padding.
// Dimensions alone cannot establish identity. Equality is always exhaustive.
struct Shape {
  std::uint32_t width, height, format, swizzle;
  bool operator==(const Shape&) const = default;
};

struct Pixels {
  Shape shape;
  Bytes base;
  Tail mips;
  bool matches(const Shape& key, const Bytes& first, const Tail& rest) const {
    return key == shape && first == base && rest == mips;
  }
};

// Single writer under the native mirror lock. This FIFO takes moved staging
// vectors only after a successful upload. No references into guest memory.
// Dropping verification bytes cannot evict or change a live image.
template<class Binding> class Proofs {
  struct Entry {
    Binding* owner;
    std::uint32_t va;
    std::uint64_t expires;
    std::size_t cost;
    Pixels pixels;
  };
  std::list<Entry> entries;
  std::size_t used = 0;
  void Pop() {
    used -= entries.front().cost;
    entries.pop_front();
  }
public:
  static constexpr std::size_t limit = 32u << 20;
  std::size_t size() const { return used; }
  void Age(std::uint64_t now) {
    while (!entries.empty() && entries.front().expires <= now) Pop();
  }
  void Remove(Binding* owner) {
    for (auto it = entries.begin(); it != entries.end(); ++it)
      if (it->owner == owner) {
        used -= it->cost;
        entries.erase(it);
        return;
      }
  }
  void Publish(Binding* owner, std::uint32_t va, std::uint64_t now,
               Shape key, Bytes& base, Tail& tail) {
    auto cost = base.capacity();
    for (auto& mip : tail) cost += mip.capacity();
    if (!owner || !cost || cost > limit) return;
    while (used + cost > limit || entries.size() >= 256) Pop();
    entries.push_back({owner, va, now + 90, cost, {key, std::move(base), std::move(tail)}});
    used += cost;
  }
  Binding* Find(Shape key, const Bytes& base, const Tail& tail, std::uint32_t& origin) const {
    for (const auto& e : entries)
      if (e.pixels.matches(key, base, tail)) {
        origin = e.va;
        return e.owner;
      }
    return nullptr;
  }
};

// Native mirror wrappers always stay distinct. When a second view is created,
// move the unique image here until the last wrapper reaches its fence drain.
// No ownership transfer occurs on a failed view or descriptor allocation.
template<class Image> class Owners {
  struct Record {
    std::unique_ptr<Image> image;
    unsigned count = 0;
  };
  std::unordered_map<Image*, Record> records;
public:
  std::size_t size() const { return records.size(); }
  unsigned Join(Image* raw, std::unique_ptr<Image>& first) {
    auto& rec = records[raw];
    if (!rec.count) {
      rec.image = std::move(first);
      rec.count = 1;
    }
    return ++rec.count;
  }
  bool Shared(Image* raw) const { return records.contains(raw); }
  // Returns true only when the caller must park a last-owner image.
  bool Drain(Image* raw, std::unique_ptr<Image>& last) {
    auto it = records.find(raw);
    if (it == records.end() || --it->second.count) return false;
    last = std::move(it->second.image);
    records.erase(it);
    return true;
  }
};

// Never drop an upload block until this slot's previously submitted commands
// have completed. Retain a spare above the recent high-water mark. Spread
// destruction across frame reuses and cancel trimming if demand rebounds.
struct Window {
  unsigned peak = 0, age = 0, target = ~0u;
  bool Trim(unsigned used, std::size_t allocated) {
    peak = std::max(peak, used);
    if (++age >= 48) {
      target = std::max(3u, peak + 1);
      age = peak = 0;
    }
    target = std::max(target, used + 1);
    return allocated > target;
  }
};
} // namespace bd::gpu::snapshot
