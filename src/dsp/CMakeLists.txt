add_library(beat_leveler_dsp STATIC
    PassthroughProcessor.cpp
    DelayLine.cpp
    DetectionMetrics.cpp
    StreamingDetector.cpp
    HitLevelMeter.cpp
    StreamingAnalyzer.cpp
    StreamingLeveler.cpp
    GainStage.cpp
    AnalysisFilter.cpp)
target_include_directories(beat_leveler_dsp PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(beat_leveler_dsp PUBLIC cxx_std_20)
target_link_libraries(beat_leveler_dsp PRIVATE beat_leveler_warnings)
# Until the C++ copy of the core is removed, it must give the same bits as the
# Rust port (docs/decisions/0002-rust-core.md, "Тест-оракул"). Clang fuses
# a*b + c into FMA by default and Rust never does, so C++ does not either.
# PUBLIC: header-only parts (DetectionSource.h, LengthMacro.h) are compiled in
# the plugin, the tests and the runner too.
if(NOT MSVC)
    target_compile_options(beat_leveler_dsp PUBLIC -ffp-contract=off)
endif()
