#include "sg/uuid.h"

/* Boost is an implementation detail of this file: no sg::uuids header may include it. */
#include <boost/uuid/random_generator.hpp>
#include <boost/uuid/uuid.hpp>
#include <boost/uuid/uuid_io.hpp>

#include <algorithm>
#include <ostream>
#include <utility>

namespace {

std::array<uint8_t, 16> random_bytes() {
    thread_local boost::uuids::random_generator generator;

    const auto generated = generator();

    std::array<uint8_t, 16> bytes;
    std::copy(generated.begin(), generated.end(), bytes.begin());
    return bytes;
}

boost::uuids::uuid to_boost(const std::array<uint8_t, 16>& bytes) noexcept {
    boost::uuids::uuid result;
    std::copy(bytes.begin(), bytes.end(), result.begin());
    return result;
}

} // namespace

namespace sg::uuids {

uuid::uuid() : m_bytes(random_bytes()) {}

std::string uuid::to_string() const { return boost::uuids::to_string(to_boost(m_bytes)); }

void swap(uuid& lhs, uuid& rhs) noexcept { std::swap(lhs, rhs); }

std::ostream& operator<<(std::ostream& os, const uuid& t) { return os << t.to_string(); }

} // namespace sg::uuids
