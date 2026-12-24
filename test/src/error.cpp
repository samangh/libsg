#include "helpers.h"

#include "sg/error.h"

#include "catch2/catch_test_macros.hpp"

#include <cerrno>
#include <memory>
#include <ostream>
#include <streambuf>
#include <system_error>

#if !defined(_WIN32)
    #include <unistd.h>

namespace {

/* A trace stream that clobbers errno whenever it is written to */
struct errno_clobbering_buf : std::streambuf {
    int overflow(int c) override {
        errno = 0;
        return c;
    }
    std::streamsize xsputn(const char*, std::streamsize n) override {
        errno = 0;
        return n;
    }
};

struct errno_clobbering_stream : std::ostream {
    errno_clobbering_stream() : std::ostream(&buf) {}
    errno_clobbering_buf buf;
};

} // namespace

TEST_CASE("sg::error: THROW_ON_ERRORNO(..) reports errno as it was, even if tracing changes it",
          "[sg::error]") {
    scoped_trace trace(sg::debug::exception_trace_mode::details);
    sg::debug::set_trace_stream(std::make_shared<errno_clobbering_stream>());

    // the trace really does clobber errno
    errno = EBADF;
    sg::debug::write_trace("trace");
    REQUIRE(errno == 0);

    try {
        THROW_ON_ERRORNO(::close(-1));
        FAIL("close(-1) succeeded");
    } catch (const std::system_error& e) {
        REQUIRE(e.code() == std::errc::bad_file_descriptor);
    }

    // still a std::runtime_error, as it always was
    REQUIRE_THROWS_AS([] { THROW_ON_ERRORNO(::close(-1)); }(), std::runtime_error);
}
#endif
