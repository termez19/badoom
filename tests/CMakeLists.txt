include(${catch2_SOURCE_DIR}/extras/Catch.cmake)

set(BADOOM_GOLDEN_DIR "${CMAKE_BINARY_DIR}/golden")

# (a) Test helpers: golden loader and init (support/*.cpp) and the header-only helpers (support/*.h: spec, hash,
#     bits, timing, tempdir, wav_build; include them as "support/x.h"). Helpers only, never TEST_CASE here
#     (a static library drops self-registering tests at link time).
file(GLOB_RECURSE BADOOM_TEST_SUPPORT_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/support/*.cpp)
add_library(badoom_test_support STATIC ${BADOOM_TEST_SUPPORT_SOURCES})
target_include_directories(badoom_test_support PUBLIC ${CMAKE_SOURCE_DIR}/tests)
target_compile_definitions(badoom_test_support PUBLIC
    BADOOM_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    BADOOM_GOLDEN_DIR="${BADOOM_GOLDEN_DIR}")
target_link_libraries(badoom_test_support PUBLIC badoom_core Catch2::Catch2)
if(BADOOM_TSAN)
    target_compile_options(badoom_test_support PRIVATE $<$<CONFIG:Debug>:-fsanitize=thread>)
endif()

function(badoom_setup_test_runner target)
    target_compile_definitions(${target} PRIVATE
        BADOOM_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
        BADOOM_GOLDEN_DIR="${BADOOM_GOLDEN_DIR}")
    set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${BADOOM_BIN_DIR}")
    if(BADOOM_TSAN)
        target_compile_options(${target} PRIVATE $<$<CONFIG:Debug>:-fsanitize=thread>)
        target_link_options(${target} PRIVATE $<$<CONFIG:Debug>:-fsanitize=thread>)
    endif()
    catch_discover_tests(${target} DISCOVERY_MODE PRE_TEST)
endfunction()

# (b) Core tests: every tests/**/*.cpp except tests/plugin/ and tests/support/.
file(GLOB_RECURSE BADOOM_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
list(FILTER BADOOM_TEST_SOURCES EXCLUDE REGEX "/tests/(plugin|support)/")
add_executable(badoom_tests ${BADOOM_TEST_SOURCES})
target_link_libraries(badoom_tests
    PRIVATE
        badoom_test_support
        badoom_core
        Catch2::Catch2WithMain)
badoom_setup_test_runner(badoom_tests)

# (c) Plugin tests: the plugin sources are compiled straight into the runner (the plugin target keeps
#     its JUCE modules PRIVATE, so it is not linked here). The font data (BadoomUiData) is linked from the root
#     CMakeLists.txt, where it is declared.
file(GLOB BADOOM_PLUGIN_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/src/plugin/*.cpp
    ${CMAKE_SOURCE_DIR}/src/plugin/ui/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/plugin/*.cpp)
juce_add_console_app(badoom_plugin_tests PRODUCT_NAME "badoom_plugin_tests")
target_sources(badoom_plugin_tests PRIVATE ${BADOOM_PLUGIN_TEST_SOURCES})
target_include_directories(badoom_plugin_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(badoom_plugin_tests
    PRIVATE
        badoom_test_support
        badoom_core
        Catch2::Catch2WithMain
        ${BADOOM_PLUGIN_JUCE_MODULES}
        juce::juce_recommended_config_flags)
badoom_setup_test_runner(badoom_plugin_tests)

# (d) Golden data: reference JS output that the core tests compare against. ref/ is written by another
#     package; if it is absent at configure time, rerun configure after it lands.
find_program(BADOOM_NODE node HINTS /opt/homebrew/bin /usr/local/bin)
set(BADOOM_MAKE_GOLDEN "${CMAKE_SOURCE_DIR}/ref/make-golden.mjs")
if(BADOOM_NODE AND EXISTS "${BADOOM_MAKE_GOLDEN}")
    file(GLOB BADOOM_REF_SOURCES CONFIGURE_DEPENDS
        ${CMAKE_SOURCE_DIR}/ref/*.mjs
        ${CMAKE_SOURCE_DIR}/ref/js/*.js)
    add_custom_command(
        OUTPUT ${BADOOM_GOLDEN_DIR}/manifest.json
        COMMAND ${BADOOM_NODE} ref/make-golden.mjs --out ${BADOOM_GOLDEN_DIR}
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        DEPENDS ${BADOOM_REF_SOURCES}
        COMMENT "Generating golden data with node"
        VERBATIM)
    add_custom_target(golden_data DEPENDS ${BADOOM_GOLDEN_DIR}/manifest.json)
    add_dependencies(badoom_tests golden_data)
else()
    add_custom_target(golden_data
        COMMAND ${CMAKE_COMMAND} -E echo "ref/make-golden.mjs missing, rerun configure"
        VERBATIM)
endif()
