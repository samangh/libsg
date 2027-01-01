#include "sg/uuid.h"

/* Boost is an implementation detail of this file: sg/uuid.h must not include it. */
#include "sg/debug.h"

#include <algorithm>
#include <boost/uuid/random_generator.hpp>
#include <boost/uuid/string_generator.hpp>
#include <boost/uuid/uuid.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <ostream>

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

namespace sg {

uuid uuid::from_string(std::string_view s) {
    try {
        std::array<uint8_t, 16> bytes;

        boost::uuids::string_generator gen;
        auto res = gen(s.data(), s.data() + s.size());
        std::copy(res.begin(), res.end(), bytes.begin());

        return uuid(bytes);
    } catch (std::exception& e) {
        SG_THROW(exceptions::uuid::invalid_uuid, e.what());
    };
}

uuid uuid::from_random() {
    return uuid(random_bytes());
}

std::string uuid::to_string() const { return boost::uuids::to_string(to_boost(m_bytes)); }

std::size_t uuid::hash() const noexcept {
    auto b = to_boost(m_bytes);
    return hash_value(b);
}
std::ostream& operator<<(std::ostream& os, const uuid& t) { return os << t.to_string(); }

} // namespace sg
