#include "mini_gloo/types.h"

#include <stdexcept>
#include <string>

namespace mini_gloo {

Slot Slot::build(uint8_t prefix, uint32_t tag) {
  const uint64_t u64prefix = static_cast<uint64_t>(prefix) << 56;
  const uint64_t u64tag = (static_cast<uint64_t>(tag) & 0xffffffff) << 24;
  return Slot(u64prefix | u64tag, 0);
}

Slot Slot::operator+(uint8_t i) const {
  const uint64_t delta = delta_ + i;
  if (delta > 0xff) {
    throw std::runtime_error(
        "Slot overflow: delta " + std::to_string(delta) + " > 0xff");
  }
  return Slot(base_, delta);
}

Slot Slot::operator+(int i) const {
  if (i < 0 || i > 0xff) {
    throw std::runtime_error("Slot delta out of range: " + std::to_string(i));
  }
  return *this + static_cast<uint8_t>(i);
}

} // namespace mini_gloo
