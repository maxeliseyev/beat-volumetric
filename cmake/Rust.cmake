# Builds the Rust C ABI (rust/beat-leveler-ffi) with cargo and exposes it as the
# imported static library beat_leveler_ffi. See docs/decisions/0002-rust-core.md.
#
# Corrosion is not used: v0.6.1 builds one cargo target at a time, and a macOS
# universal binary needs one build per architecture glued together with lipo.
# With CMAKE_OSX_ARCHITECTURES "arm64;x86_64" this builds both and merges them;
# otherwise it builds for the host.

find_program(BEAT_LEVELER_CARGO cargo HINTS "$ENV{HOME}/.cargo/bin" REQUIRED)

set(BEAT_LEVELER_RUST_DIR "${PROJECT_SOURCE_DIR}/rust")
set(BEAT_LEVELER_RUST_TARGET_DIR "${PROJECT_BINARY_DIR}/rust-target")
set(BEAT_LEVELER_RUST_LIBRARY_NAME
    "${CMAKE_STATIC_LIBRARY_PREFIX}beat_leveler_ffi${CMAKE_STATIC_LIBRARY_SUFFIX}")

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(BEAT_LEVELER_CARGO_PROFILE dev)
    set(BEAT_LEVELER_CARGO_PROFILE_DIR debug)
else()
    set(BEAT_LEVELER_CARGO_PROFILE release)
    set(BEAT_LEVELER_CARGO_PROFILE_DIR release)
endif()

set(BEAT_LEVELER_CARGO_ENV "CARGO_TARGET_DIR=${BEAT_LEVELER_RUST_TARGET_DIR}")
if(APPLE AND CMAKE_OSX_DEPLOYMENT_TARGET)
    list(APPEND BEAT_LEVELER_CARGO_ENV "MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}")
endif()

set(BEAT_LEVELER_RUST_TRIPLES "")
if(APPLE)
    set(architectures ${CMAKE_OSX_ARCHITECTURES})
    if(NOT architectures)
        set(architectures ${CMAKE_HOST_SYSTEM_PROCESSOR})
    endif()
    foreach(architecture IN LISTS architectures)
        if(architecture STREQUAL "arm64" OR architecture STREQUAL "aarch64")
            list(APPEND BEAT_LEVELER_RUST_TRIPLES aarch64-apple-darwin)
        elseif(architecture STREQUAL "x86_64")
            list(APPEND BEAT_LEVELER_RUST_TRIPLES x86_64-apple-darwin)
        else()
            message(FATAL_ERROR "No Rust target for macOS architecture '${architecture}'")
        endif()
    endforeach()
endif()

set(cargo_commands "")
set(slices "")
if(BEAT_LEVELER_RUST_TRIPLES)
    foreach(triple IN LISTS BEAT_LEVELER_RUST_TRIPLES)
        list(APPEND cargo_commands
            COMMAND "${CMAKE_COMMAND}" -E env ${BEAT_LEVELER_CARGO_ENV}
                "${BEAT_LEVELER_CARGO}" build --locked -p beat-leveler-ffi
                --profile ${BEAT_LEVELER_CARGO_PROFILE} --target ${triple})
        list(APPEND slices
            "${BEAT_LEVELER_RUST_TARGET_DIR}/${triple}/${BEAT_LEVELER_CARGO_PROFILE_DIR}/${BEAT_LEVELER_RUST_LIBRARY_NAME}")
    endforeach()
else()
    list(APPEND cargo_commands
        COMMAND "${CMAKE_COMMAND}" -E env ${BEAT_LEVELER_CARGO_ENV}
            "${BEAT_LEVELER_CARGO}" build --locked -p beat-leveler-ffi
            --profile ${BEAT_LEVELER_CARGO_PROFILE})
    list(APPEND slices
        "${BEAT_LEVELER_RUST_TARGET_DIR}/${BEAT_LEVELER_CARGO_PROFILE_DIR}/${BEAT_LEVELER_RUST_LIBRARY_NAME}")
endif()

list(LENGTH slices slice_count)
if(slice_count GREATER 1)
    # lipo rewrites its output every time; copy_if_different keeps the timestamp
    # when nothing changed, so C++ targets do not relink on every build.
    set(BEAT_LEVELER_RUST_LIBRARY "${PROJECT_BINARY_DIR}/rust/${BEAT_LEVELER_RUST_LIBRARY_NAME}")
    set(merged "${PROJECT_BINARY_DIR}/rust/universal-${BEAT_LEVELER_RUST_LIBRARY_NAME}")
    list(APPEND cargo_commands
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${PROJECT_BINARY_DIR}/rust"
        COMMAND lipo -create ${slices} -output "${merged}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${merged}" "${BEAT_LEVELER_RUST_LIBRARY}")
    set(byproducts ${slices} "${merged}" "${BEAT_LEVELER_RUST_LIBRARY}")
else()
    set(BEAT_LEVELER_RUST_LIBRARY "${slices}")
    set(byproducts ${slices})
endif()

# Always runs: cargo decides what is out of date, and a no-op takes a fraction
# of a second. Ninja's restat keeps dependents from relinking when it is.
add_custom_target(beat_leveler_rust_build ALL
    ${cargo_commands}
    BYPRODUCTS ${byproducts}
    WORKING_DIRECTORY "${BEAT_LEVELER_RUST_DIR}"
    COMMENT "cargo build beat-leveler-ffi (${BEAT_LEVELER_CARGO_PROFILE})"
    USES_TERMINAL
    VERBATIM)

add_library(beat_leveler_ffi STATIC IMPORTED GLOBAL)
set_target_properties(beat_leveler_ffi PROPERTIES
    IMPORTED_LOCATION "${BEAT_LEVELER_RUST_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${BEAT_LEVELER_RUST_DIR}/beat-leveler-ffi/include"
    # C++ that links the Rust core switches to it with #if BEAT_LEVELER_RUST.
    INTERFACE_COMPILE_DEFINITIONS BEAT_LEVELER_RUST=1)
if(NOT APPLE)
    find_package(Threads REQUIRED)
    set_property(TARGET beat_leveler_ffi APPEND PROPERTY
        INTERFACE_LINK_LIBRARIES Threads::Threads ${CMAKE_DL_LIBS} m)
endif()
add_dependencies(beat_leveler_ffi beat_leveler_rust_build)

# Checks for ctest: Rust unit tests, lints (AGENTS.md) and the committed header.
function(beat_leveler_add_rust_tests)
    add_test(NAME beat_leveler_rust_tests
        COMMAND "${CMAKE_COMMAND}" -E env ${BEAT_LEVELER_CARGO_ENV}
            "${BEAT_LEVELER_CARGO}" test --locked --workspace
        WORKING_DIRECTORY "${BEAT_LEVELER_RUST_DIR}")
    add_test(NAME beat_leveler_rust_lint
        COMMAND "${CMAKE_COMMAND}" -E env ${BEAT_LEVELER_CARGO_ENV}
            "${BEAT_LEVELER_CARGO}" clippy --locked --workspace --all-targets -- -D warnings
        WORKING_DIRECTORY "${BEAT_LEVELER_RUST_DIR}")
    add_test(NAME beat_leveler_rust_format
        COMMAND "${BEAT_LEVELER_CARGO}" fmt --all --check
        WORKING_DIRECTORY "${BEAT_LEVELER_RUST_DIR}")
    add_test(NAME beat_leveler_rust_header
        COMMAND "${PROJECT_SOURCE_DIR}/scripts/rust-header.sh" --check)
    set_tests_properties(beat_leveler_rust_header PROPERTIES SKIP_RETURN_CODE 77)
endfunction()
