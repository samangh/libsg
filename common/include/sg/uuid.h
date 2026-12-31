#pragma once

#include <sg/export/common.h>

#include <array>
#include <compare>
#include <cstdint>
#include <iosfwd>
#include <string>

namespace sg::uuids {

class SG_COMMON_EXPORT uuid {
    /* A UUID. The representation is the 16 raw bytes, in big-endian ("network") order, i.e. the
     * order in which they appear in the canonical textual form. */
    std::array<uint8_t, 16> m_bytes;

  public:
    uuid();
    constexpr explicit uuid(std::array<uint8_t, 16> bytes) noexcept : m_bytes(bytes) {}

    bool operator==(uuid const& rhs) const noexcept = default;
    std::strong_ordering operator<=>(uuid const& rhs) const noexcept = default;

    [[nodiscard]] std::string to_string() const;
    [[nodiscard]] constexpr std::array<uint8_t, 16> data() const noexcept { return m_bytes; }
};

SG_COMMON_EXPORT void swap(uuid& lhs, uuid& rhs) noexcept;
SG_COMMON_EXPORT std::ostream& operator<<(std::ostream& os, const uuid& t);

} // namespace sg::uuids
