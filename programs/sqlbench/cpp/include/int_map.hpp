// A hash map from 64-bit integers: open addressing, linear probing, at most half full. Nothing is ever removed.
#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace sqlb {

/// The finalizer of splitmix64.
constexpr std::uint64_t mix64(std::uint64_t x) {
  x ^= x >> 30;
  x *= 0xbf58476d1ce4e5b9u;
  x ^= x >> 27;
  x *= 0x94d049bb133111ebu;
  return x ^ (x >> 31);
}

template <typename Value>
class IntMap {
 public:
  IntMap() : slots_(16) {}

  const Value* find(std::int64_t key) const {
    const Slot& s = slots_[place(key)];
    return s.used ? &s.value : nullptr;
  }

  /// Adds the value, or puts it in the place of an earlier one.
  void put(std::int64_t key, Value value) {
    Slot& s = slots_[place(key)];
    if (!s.used) count_++;
    s = {key, value, true};
    if (count_ * 2 > slots_.size()) grow();
  }

 private:
  struct Slot {
    std::int64_t key = 0;
    Value value{};
    bool used = false;
  };

  /// Where the key is, or where it would go.
  std::size_t place(std::int64_t key) const {
    const std::size_t mask = slots_.size() - 1;
    std::size_t at = mix64(static_cast<std::uint64_t>(key)) & mask;
    while (slots_[at].used && slots_[at].key != key) at = (at + 1) & mask;
    return at;
  }

  void grow() {
    const std::vector<Slot> old = std::exchange(slots_, std::vector<Slot>(slots_.size() * 2));
    for (const Slot& s : old)
      if (s.used) slots_[place(s.key)] = s;
  }

  std::vector<Slot> slots_;
  std::size_t count_ = 0;
};

}  // namespace sqlb
