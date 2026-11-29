add_executable(beat_leveler_tests test_harness.cpp test_streaming_contract.cpp test_hit_scope.cpp
    test_level_tap.cpp test_gain_stage.cpp test_length_macro.cpp
    test_state_migration.cpp test_hit_level_meter.cpp test_gain_envelope.cpp
    test_snapshot_buffer.cpp test_hit_telemetry.cpp test_detector_tail.cpp test_contract_vectors.cpp)
target_include_directories(beat_leveler_tests PRIVATE "${PROJECT_SOURCE_DIR}/src/plugin")
target_compile_definitions(beat_leveler_tests PRIVATE
    "BEAT_LEVELER_CONTRACT_DIR=\"${PROJECT_SOURCE_DIR}/contract/onset-vectors\"")
target_link_libraries(beat_leveler_tests PRIVATE beat_leveler_harness
    Catch2::Catch2WithMain beat_leveler_warnings)
add_test(NAME beat_leveler_tests COMMAND beat_leveler_tests)

if(BEAT_LEVELER_RUST)
    target_sources(beat_leveler_tests PRIVATE test_rust_ffi.cpp test_rust_oracle.cpp)
    target_link_libraries(beat_leveler_tests PRIVATE beat_leveler_ffi)
    beat_leveler_add_rust_tests()
endif()

if(BEAT_LEVELER_BUILD_TOOLS)
    add_test(NAME beat_leveler_cli
        COMMAND "${CMAKE_COMMAND}"
            "-DRUNNER=$<TARGET_FILE:beat_leveler_runner>"
            "-DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/cli"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/test_cli.cmake")
endif()
