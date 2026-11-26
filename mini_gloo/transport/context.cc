#include "mini_gloo/transport/context.h"

namespace mini_gloo {
namespace transport {

Context::Context(int rank, int size) : rank(rank), size(size) {
  pairs_.resize(size);
}

Context::~Context() = default;

std::unique_ptr<Pair>& Context::getPair(int rank) {
  return pairs_.at(rank);
}

} // namespace transport
} // namespace mini_gloo
