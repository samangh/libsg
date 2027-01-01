#pragma once
#include <sg/export/common.h>

#include "exceptions.h"

#include <array>
#include <compare>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <string>
#include <string_view>

namespace sg::exceptions::uuid {
SG_CREATE_EXCEPTION_ANY();
SG_CREATE_EXCEPTION(invalid_uuid, "invalid UUID");
}

namespace sg {

/* A UUID. The representation is the 16 raw bytes, in big-endian ("network") order, i.e. the
 * order in which they appear in the canonical textual form. */
class SG_COMMON_EXPORT uuid {
    std::array<uint8_t, 16> m_bytes;

  public:
    constexpr uuid() noexcept : m_bytes{} {};
    constexpr explicit uuid(std::array<uint8_t, 16> bytes) noexcept : m_bytes(bytes) {}

    static uuid from_string(std::string_view s);
    static uuid from_random();

    bool operator==(uuid const& rhs) const noexcept = default;
    std::strong_ordering operator<=>(uuid const& rhs) const noexcept = default;

    [[nodiscard]] std::string to_string() const;
    [[nodiscard]] constexpr std::array<uint8_t, 16> data() const noexcept { return m_bytes; }

    [[nodiscard]] std::size_t hash() const noexcept;
};

SG_COMMON_EXPORT std::ostream& operator<<(std::ostream& os, const uuid& t);

} // namespace sg

template <>
struct std::hash<sg::uuid> {
    [[nodiscard]] std::size_t operator()(sg::uuid const& u) const noexcept { return u.hash(); }
};
