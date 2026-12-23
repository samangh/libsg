# Note, DON'T use local Catch2, as we wenat catch to be compiled using
# our C++ standard version, otherwise we can't use string vectors, etc
# inside the tests as they would bb passed thorugh a library boundary!
#
# See:
# - https://github.com/catchorg/Catch2/issues/2046
# - https://github.com/catchorg/Catch2/issues/2210

if(WIN32 OR MSYS2)
  set(BUILD_SHARED_LIBS FALSE)
endif()

CPMAddPackage("gh:catchorg/catch2@3.7.0")
target_compile_features(Catch2 PRIVATE cxx_std_20)
target_compile_features(Catch2WithMain PRIVATE cxx_std_20)

##
## Source files
##

setup_executable(
  TARGET
    sg_test
  NAMESPACE
    SG
  NAMESPACE_TARGET
     test
  DIRECTORY
     ${CMAKE_CURRENT_SOURCE_DIR}

  SOURCES_PRIVATE
    src/data/channel_vector.cpp
    src/data/channel_rolling.cpp
    src/bounds.cpp
    src/buffer.cpp
    src/tcp_server.cpp
    # tcp_server_transient_accept_failure doesn't play well with USanitizer due to the fd-exhaustion that it tests
    $<$<NOT:$<BOOL:${SANITIZE_UNDEFINED}>>:src/tcp_server_transient_accept_failure.cpp>
    src/asio_io_pool.cpp
    src/state_machine.cpp
    src/locale.cpp
    src/file.cpp
    src/net.cpp
    src/tcp_client.cpp
    src/tcp_client_sync.cpp
    src/tcp_native.cpp
    src/tcp_session.cpp
    $<$<BOOL:${LIBSG_TLS}>:src/tcp_transport_tls.cpp>
    src/string.cpp
    src/cpu.cpp
    src/rolling_contiguous_buffer.cpp
    src/bytes.cpp
    src/process.cpp
    src/worker.cpp
    $<$<BOOL:${LIBSG_ZSTD}>:src/compression_zstd.cpp>
    src/ranges.cpp
    src/gettimeofday.cpp
    src/enumeration.cpp
    src/format.cpp
    src/crc.cpp
    src/file_writer.cpp
    src/uuid.cpp
    src/time.cpp
    src/debug.cpp
    src/reflection.cpp
    src/version.cpp
    src/callback.cpp
    src/exceptions.cpp

  INCLUDE_PUBLIC
  INCLUDE_PRIVATE
  LINK_PRIVATE
    sg::common
    $<$<BOOL:${LIBSG_NET}>:sg::net>
    Boost::boost
    Catch2::Catch2WithMain

  COMPILE_FEATURES_PUBLIC
    cxx_std_20
  COMPILE_OPTIONS_PRIVATE
    $<$<COMPILE_LANG_AND_ID:CXX,GNU>:--coverage>
  LINK_OPTIONS_PRIVATE
    $<$<COMPILE_LANG_AND_ID:CXX,GNU>:--coverage>

  TSAN_SUPPRESSION_FILE
    tsan.supp
  COMPILE_DEFINITIONS_PRIVATE
    $<$<BOOL:${BENCHMARK}>:BENCHMARK>
)

##
## Header hygiene: each public sg::net header is compiled on its own, and fails the build if it
## pulls in Boost or OpenSSL. sg/net/asio.h is exempt: it is the opt-in header for Asio interop.
##
if(LIBSG_NET)
  # Headers that still leak, and are not checked yet
  set(SG_NET_LEAKY_HEADERS
    asio_io_pool.h
    error.h
    tcp_client.h
    tcp_client_sync.h
    tcp_server.h
    tcp_session.h
    tcp_transport.h
    tcp_transport_plain.h
    tcp_transport_tls.h
    tls.h)

  file(GLOB SG_NET_PUBLIC_HEADERS CONFIGURE_DEPENDS
    RELATIVE ${PROJECT_SOURCE_DIR}/net/include/sg/net
    ${PROJECT_SOURCE_DIR}/net/include/sg/net/*.h)
  list(REMOVE_ITEM SG_NET_PUBLIC_HEADERS asio.h ${SG_NET_LEAKY_HEADERS})

  set(SG_NET_HYGIENE_SOURCES)
  foreach(HEADER IN LISTS SG_NET_PUBLIC_HEADERS)
    set(SOURCE ${CMAKE_CURRENT_BINARY_DIR}/header_hygiene/${HEADER}.cpp)
    configure_file(header_hygiene.cpp.in ${SOURCE} @ONLY)
    list(APPEND SG_NET_HYGIENE_SOURCES ${SOURCE})
  endforeach()

  add_library(sg_net_header_hygiene OBJECT ${SG_NET_HYGIENE_SOURCES})
  target_link_libraries(sg_net_header_hygiene PRIVATE sg::net)
endif()

##
## Enable testing
##

include(CTest)
include(${catch2_SOURCE_DIR}/extras/Catch.cmake)

# Note:
#
#  - `allow-running-no-tests` option: catch_discover_tests() gives every
#     test case a ctest test of its own, running it with a filter that
#     selects just that case. A case that ends in SKIP() is therefore a
#     whole Catch2 run in which every test was skipped, and Catch2
#     treats that as an error (exit code 4) unless this flag is given
#
#  - we now set suppressions using the `TSAN_SUPPRESSION_FILE` option,
#    but I've left the TEST_EXECUTOR section for future demonstation.
catch_discover_tests(sg_test
  TEST_SPEC "*"
  EXTRA_ARGS "--skip-benchmarks" "--allow-running-no-tests")
  # PROPERTIES
  #   TEST_EXECUTOR ${CMAKE_COMMAND} -E env "TSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tsan.supp"

if(COVERAGE)
  # Note: we also run hidden tests in coverage!
  coverage_add_exe(sg_test
    EXCLUDE ${CMAKE_CURRENT_SOURCE_DIR}/*
    ARGUMENTS "--skip-benchmarks *")
endif()
