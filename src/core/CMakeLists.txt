# badoom_core: the engine as a static library. Pure C++20 and std, no JUCE (no JUCE include dirs here).
# Every include is rooted at src/: "core/dsp/biquad.h".

file(GLOB_RECURSE BADOOM_CORE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

find_package(Threads REQUIRED)

add_library(badoom_core STATIC ${BADOOM_CORE_SOURCES})
target_include_directories(badoom_core PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_features(badoom_core PUBLIC cxx_std_20)
target_link_libraries(badoom_core PUBLIC Threads::Threads)
# Numerics must match the JS reference: no fused multiply-add, no fast-math.
target_compile_options(badoom_core PUBLIC -ffp-contract=off -fno-fast-math)

if(BADOOM_TSAN)
    # PRIVATE compile flag: the plugin and the CLI stay uninstrumented; the test runners link with it.
    target_compile_options(badoom_core PRIVATE $<$<CONFIG:Debug>:-fsanitize=thread>)
endif()
