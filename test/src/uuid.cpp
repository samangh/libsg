#include <catch2/catch_test_macros.hpp>

#include <sg/uuid.h>

#include <array>
#include <cstddef>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

TEST_CASE("uuid: check to_string()", "[sg::uuid]") {
    auto arr = std::array<uint8_t, 16>{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    auto uuid = sg::uuid(arr);
    REQUIRE(uuid.to_string() == "00010203-0405-0607-0809-0a0b0c0d0e0f");
}

TEST_CASE("uuid: check operator<<(...)", "[sg::uuid]") {
    auto arr = std::array<uint8_t, 16>{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    auto uuid = sg::uuid(arr);
    std::stringstream ss;
    ss << uuid;
    REQUIRE(ss.str() == "00010203-0405-0607-0809-0a0b0c0d0e0f");
}

TEST_CASE("uuid: check operator==()", "[sg::uuid]") {
    constexpr auto arr = std::array<uint8_t, 16>{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    const auto uuid  = sg::uuid(arr);

    REQUIRE(uuid==sg::uuid(arr));
    REQUIRE(uuid==sg::uuid(uuid));
    REQUIRE(uuid != sg::uuid(std::array<uint8_t, 16>{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,16}));
}

TEST_CASE("uuid: check operator<=>", "[sg::uuid]") {
    auto uuid = sg::uuid(std::array<uint8_t, 16>{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15});
    auto uuid2 = sg::uuid(std::array<uint8_t, 16>{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,16});
    auto uuid3 = sg::uuid(std::array<uint8_t, 16>{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15});
    REQUIRE((uuid <=> uuid2) == std::strong_ordering::less );
    REQUIRE((uuid2 <=> uuid) == std::strong_ordering::greater );
    REQUIRE((uuid <=> uuid3) == std::strong_ordering::equal );
}

TEST_CASE("uuid: is swappable", "[sg::uuid]") {
    /* sg::uuid deliberately has no swap() of its own: std::swap, via the move constructor, is
     * the whole contract. These checks exist so that stays true. */
    static_assert(std::is_nothrow_swappable_v<sg::uuid>);

    using std::swap;

    const auto orig = sg::uuid(std::array<uint8_t, 16>{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15});
    const auto orig2 = sg::uuid(std::array<uint8_t, 16>{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,16});

    auto test = orig;
    auto test2 = orig2;

    swap(test, test2);

    REQUIRE(test==orig2);
    REQUIRE(test2==orig);
}

namespace {

/* The canonical text form of the bytes 0x00..0x0f, used throughout the tests below. */
constexpr auto canonical       = std::string_view{"00010203-0405-0607-0809-0a0b0c0d0e0f"};
constexpr auto canonical_bytes = std::array<uint8_t, 16>{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};

} // namespace

TEST_CASE("uuid: from_string() accepts the canonical form", "[sg::uuid]") {
    REQUIRE(sg::uuid::from_string(canonical) == sg::uuid(canonical_bytes));
    REQUIRE(sg::uuid::from_string(canonical).data() == canonical_bytes);
}

TEST_CASE("uuid: from_string() accepts the other forms Boost allows", "[sg::uuid]") {
    const auto expected = sg::uuid(canonical_bytes);

    REQUIRE(sg::uuid::from_string("00010203-0405-0607-0809-0A0B0C0D0E0F") == expected); // upper case
    REQUIRE(sg::uuid::from_string("000102030405060708090a0b0c0d0e0f") == expected);     // no dashes
    REQUIRE(sg::uuid::from_string("{00010203-0405-0607-0809-0a0b0c0d0e0f}") == expected); // braced
    REQUIRE(sg::uuid::from_string("{000102030405060708090a0b0c0d0e0f}") == expected);
}

TEST_CASE("uuid: from_string() honours the view's length", "[sg::uuid]") {
    /* The view is not null terminated: whatever follows it must not be read. */
    constexpr auto padded = std::string_view{"00010203-0405-0607-0809-0a0b0c0d0e0fdeadbeef"};

    REQUIRE(sg::uuid::from_string(padded.substr(0, canonical.size())) == sg::uuid(canonical_bytes));
}

TEST_CASE("uuid: from_string() round-trips to_string()", "[sg::uuid]") {
    const auto random = sg::uuid::from_random();
    REQUIRE(sg::uuid::from_string(random.to_string()) == random);

    const auto nil = sg::uuid();
    REQUIRE(sg::uuid::from_string(nil.to_string()) == nil);
}

TEST_CASE("uuid: from_string() rejects malformed input", "[sg::uuid]") {
    using sg::exceptions::uuid::invalid_uuid;
    using sg::uuid;

    REQUIRE_THROWS_AS(uuid::from_string(""), invalid_uuid);
    REQUIRE_THROWS_AS(uuid::from_string(std::string_view{}), invalid_uuid); // data() == nullptr
    REQUIRE_THROWS_AS(uuid::from_string("00010203-0405-0607-0809-0a0b0c0d0e0"), invalid_uuid);    // short
    REQUIRE_THROWS_AS(uuid::from_string("00010203-0405-0607-0809-0a0b0c0d0e0ff"), invalid_uuid);  // long
    REQUIRE_THROWS_AS(uuid::from_string(" 00010203-0405-0607-0809-0a0b0c0d0e0f"), invalid_uuid);  // leading space
    REQUIRE_THROWS_AS(uuid::from_string("00010203-0405-0607-0809-0a0b0c0d0e0f "), invalid_uuid);  // trailing space
    REQUIRE_THROWS_AS(uuid::from_string("(00010203-0405-0607-0809-0a0b0c0d0e0f)"), invalid_uuid); // parenthesised
    REQUIRE_THROWS_AS(uuid::from_string("{00010203-0405-0607-0809-0a0b0c0d0e0f"), invalid_uuid);  // unbalanced brace
    REQUIRE_THROWS_AS(uuid::from_string("00010203_0405_0607_0809_0a0b0c0d0e0f"), invalid_uuid);   // wrong separator
    REQUIRE_THROWS_AS(uuid::from_string("00010203-04050607-0809-0a0b0c0d0e0f"), invalid_uuid);    // dashes misplaced
    REQUIRE_THROWS_AS(uuid::from_string("zzzzzzzz-zzzz-zzzz-zzzz-zzzzzzzzzzzz"), invalid_uuid);   // not hex
}

TEST_CASE("uuid: from_string() throws an exception catchable by base class", "[sg::uuid]") {
    /* Exception types must stay visible outside the shared library; see sg/exceptions.h. */
    REQUIRE_THROWS_AS(sg::uuid::from_string("not a uuid"), sg::exceptions::uuid::any);
    REQUIRE_THROWS_AS(sg::uuid::from_string("not a uuid"), sg::exceptions::any);
    REQUIRE_THROWS_AS(sg::uuid::from_string("not a uuid"), std::runtime_error);
}

TEST_CASE("uuid: from_random() generates distinct, non-nil uuids", "[sg::uuid]") {
    constexpr std::size_t count = 1000;

    std::set<sg::uuid> generated;
    for (std::size_t i = 0; i < count; ++i) {
        const auto generated_uuid = sg::uuid::from_random();
        REQUIRE(generated_uuid != sg::uuid());
        generated.insert(generated_uuid);
    }

    REQUIRE(generated.size() == count);
}

TEST_CASE("uuid: from_random() generates version 4 uuids", "[sg::uuid]") {
    for (int i = 0; i < 100; ++i) {
        const auto bytes = sg::uuid::from_random().data();

        REQUIRE((bytes[6] & 0xf0) == 0x40); // version 4 (random)
        REQUIRE((bytes[8] & 0xc0) == 0x80); // variant 1 (RFC 9562)
    }
}

TEST_CASE("uuid: from_random() is usable from several threads", "[sg::uuid]") {
    constexpr std::size_t thread_count = 4;
    constexpr std::size_t per_thread   = 250;

    std::array<std::set<sg::uuid>, thread_count> generated;

    {
        std::vector<std::jthread> threads;
        for (std::size_t i = 0; i < thread_count; ++i)
            threads.emplace_back([&set = generated[i]] {
                for (std::size_t j = 0; j < per_thread; ++j)
                    set.insert(sg::uuid::from_random());
            });
    }

    std::set<sg::uuid> all;
    for (const auto& set : generated)
        all.insert(set.begin(), set.end());

    REQUIRE(all.size() == thread_count * per_thread);
}

TEST_CASE("uuid: hash() is consistent with operator==()", "[sg::uuid]") {
    const auto lhs = sg::uuid(canonical_bytes);
    const auto rhs = sg::uuid::from_string(canonical);

    REQUIRE(lhs == rhs);
    REQUIRE(lhs.hash() == rhs.hash());
    REQUIRE(lhs.hash() == lhs.hash()); // stable within a run

    static_assert(noexcept(lhs.hash()));
}

TEST_CASE("uuid: std::hash delegates to hash()", "[sg::uuid]") {
    const auto test = sg::uuid::from_random();

    REQUIRE(std::hash<sg::uuid>{}(test) == test.hash());

    static_assert(noexcept(std::hash<sg::uuid>{}(test)));
}

TEST_CASE("uuid: hash() depends on every byte", "[sg::uuid]") {
    /* Catches a hash that only looks at part of the uuid. Not a contract - hashes are allowed
     * to collide - but with 17 values a collision means the hash is ignoring input. */
    auto hashes = std::set<std::size_t>{sg::uuid(canonical_bytes).hash()};

    for (std::size_t i = 0; i < canonical_bytes.size(); ++i) {
        auto bytes = canonical_bytes;
        bytes[i] ^= 0xff;
        hashes.insert(sg::uuid(bytes).hash());
    }

    REQUIRE(hashes.size() == canonical_bytes.size() + 1);
}

TEST_CASE("uuid: is usable as a key in an unordered container", "[sg::uuid]") {
    constexpr std::size_t count = 1000;

    std::vector<sg::uuid> keys;
    std::unordered_map<sg::uuid, std::size_t> map;

    for (std::size_t i = 0; i < count; ++i) {
        keys.push_back(sg::uuid::from_random());
        map[keys.back()] = i;
    }

    REQUIRE(map.size() == count);

    for (std::size_t i = 0; i < count; ++i) {
        const auto found = map.find(keys[i]);
        REQUIRE(found != map.end());
        REQUIRE(found->second == i);
    }

    REQUIRE(map.find(sg::uuid()) == map.end()); // nil was never inserted
}
