## Building from source

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

To produce a coverage report (GCC), add `-DCOVERAGE=ON` and build the
`coverage` target.

## Build options

Project specific options `CMakeLists.txt`:

| Option                    | Default | Description                                                                  |
|---------------------------|---------|------------------------------------------------------------------------------|
| `LIBSG_NET`               | `ON`    | Build the networking library (`sg::net`).                                    |
| `LIBSG_TLS`               | `ON`    | Enable TLS support in `sg::net`, using OpenSSL.                              |
| `LIBSG_IMGUI`             | `ON`    | Build the optional ImGui helpers (`sg::imgui`).                              |
| `LIBSG_IMGUI_DIRECTX`     | `ON`    | Enable the DirectX ImGui backend (Windows only).                             |
| `LIBSG_IMGUI_OPENGL`      | `ON`    | Enable the OpenGL ImGui backend (`OFF` by default on Windows).               |
| `LIBSG_ZSTD`              | `ON`    | Build the zstd compression helpers.                                          |
| `LIBSG_STACKTRACE`        | `OFF`   | Allow `sg::debug::exception_trace_mode::stacktrace` (needs Boost.Stacktrace). |
| `LIBSG_BUILD_TESTING`     | `ON`    | Build the Catch2 test suite (off when a libsg is included as a sub-project). |
| `LIBSG_BUILD_DOCS`        | `OFF`   | Generate Doxygen docs (only honoured as a sub-project).                      |

Additional options (from `cmake/DefaultPreamble.cmake`)

| Option                   | Default              | Description                                                                                    |
|--------------------------|----------------------|------------------------------------------------------------------------------------------------|
| `BUILD_SHARED_LIBS`      | `ON`                 | Build shared libraries (set `OFF` for static).                                                 |
| `USE_STATIC_LIBS`        | `!BUILD_SHARED_LIBS` | Prefer `.a` over `.so`/`.dylib` when locating external libraries.                              |
| `USE_STATIC_RUNTIME`     | `USE_STATIC_LIBS`    | Statically link the C++ runtime (MSVC only).                                                   |
| `IPO`                    | `OFF`                | Enable interprocedural / link-time optimisation if the toolchain supports it.                  |
| `ARCH_NATIVE`            | `OFF`                | Add `-march=native` (non-MSVC) or the equivalent SSE/AVX flags.                                |
| `USE_SSE`                | `ARCH_NATIVE`        | Enable SSE4.2 / AVX2 (+ CLMUL on x86-64) globally where supported.                             |
| `USE_LIBC++`             | `OFF`                | Build against `libc++` (Clang only).                                                           |
| `USE_LINTING`            | `OFF`                | Run `clang-tidy` on every target via `CXX_CLANG_TIDY`.                                         |
| `SANITIZE`               | `OFF`                | Turn on address + UB sanitizers (also exposes `SANITIZE_THREAD` / `SANITIZE_MEMORY`).          |
| `COVERAGE`               | `OFF`                | Add `-fprofile-instr-generate -fcoverage-mapping` and create a `coverage` target (Clang only). |
| `OWN_FMT`                | `OFF`                | Fetch & build `{fmt}` via CPM instead of using a system package.                               |
| `BUILD_DOCS`             | `OFF`                | Generate Doxygen documentation (requires Doxygen).                                             |
| `BUILD_DOCS_SRC`         | `OFF`                | Also scan source files when generating docs (requires `BUILD_DOCS`).                           |

There maybe other CMake options available, consult [this file](cmake/DefaultPreamble.cmake).
## Cross-compiling for Windows with MinGW

`cmake/toolchains/mingw-w64-x86_64.cmake` builds 64-bit Windows DLLs on Linux. On Debian or Ubuntu:

```sh
sudo apt-get install g++-mingw-w64-x86-64-posix
cmake -S . -B build-mingw -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/mingw-w64-x86_64.cmake \
      -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
      -DOWN_BOOST=ON -DOWN_FMT=ON "-DBOOST_INCLUDE_LIBRARIES=asio;uuid;crc" \
      -DLIBSG_TLS=OFF -DLIBSG_ZSTD=OFF -DLIBSG_IMGUI=OFF
cmake --build build-mingw -j
```

This gives `common/libsg.dll` and `net/libsg_net.dll`. Notes:

- Boost and fmt are built from source (`OWN_BOOST`, `OWN_FMT`): the distribution's packages are for
  Linux.
- TLS, zstd and ImGui are off because they need Windows builds of OpenSSL, zstd and SDL. To turn them
  on, add a directory holding those (e.g. from MSYS2 or vcpkg) to `CMAKE_FIND_ROOT_PATH`.
- `BUILD_TESTING=OFF`: Catch2 runs the test executable at build time to list its tests, which a
  Windows `.exe` can't do on Linux. This build checks that everything compiles and links for
  Windows; the Windows CI jobs run the tests.

### Running the tests under Wine (optional)

Wine can run the test executable. Point `WINEPATH` at MinGW's runtime DLLs, and build with tests on
and Wine as the emulator:

```sh
sudo apt-get install wine wine64
export WINEDEBUG=-all
export WINEPATH="Z:$(dirname "$(x86_64-w64-mingw32-g++-posix -print-file-name=libstdc++-6.dll)");Z:$(dirname "$(x86_64-w64-mingw32-g++-posix -print-file-name=libwinpthread-1.dll)")"
cmake -S . -B build-mingw ... -DBUILD_TESTING=ON -DCMAKE_CROSSCOMPILING_EMULATOR=wine
cmake --build build-mingw -j
ctest --test-dir build-mingw --timeout 120
```

Run `ctest` serially, as the tests share fixed ports. Expect a few failures that come from Wine and
MinGW, not libsg: the UTF-8 locale tests fail with `msvcrt.dll`, the runtime Debian's MinGW links
against, and some `tcp_session` tests that half-close a connection fail under Wine's sockets. The
Windows CI jobs are the authority on these.
