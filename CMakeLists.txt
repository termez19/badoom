cmake_minimum_required(VERSION 3.28)

set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Target architectures")

project(Badoom VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

set(BADOOM_JUCE_TAG "9.0.6" CACHE STRING "JUCE git tag")
FetchContent_Declare(juce
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG ${BADOOM_JUCE_TAG}
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(juce)

FetchContent_Declare(clap_juce_extensions
    GIT_REPOSITORY https://github.com/free-audio/clap-juce-extensions.git
    GIT_TAG 1a1f724153f7fe9960804b045d8d708f3eb29ac3
    GIT_SUBMODULES_RECURSE TRUE
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(clap_juce_extensions)

FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.16.1
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(Catch2)

# Options for every Badoom target (set after the dependencies, so only our targets get them).
add_compile_definitions(
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

# Thread sanitizer for the concurrency tests (Debug only): badoom_core and both test runners.
option(BADOOM_TSAN "Build badoom_core and the test runners with -fsanitize=thread (Debug only)" OFF)

set(BADOOM_BIN_DIR "${CMAKE_BINARY_DIR}/bin")

# JUCE modules the plugin code (src/plugin) uses. src/core is pure C++ and takes none.
set(BADOOM_PLUGIN_JUCE_MODULES
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_audio_basics
    juce::juce_gui_basics
    juce::juce_core)

enable_testing()

add_subdirectory(src/core)
add_subdirectory(src/cli)
add_subdirectory(tests)

juce_add_plugin(Badoom
    COMPANY_NAME "Badoom"
    BUNDLE_ID "com.badoom.badoom"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE Bdmn
    PLUGIN_CODE Bdm1
    FORMATS VST3 Standalone
    PRODUCT_NAME "Badoom"
    # the app icon: red kick wave on black, made by `badoom_ui_tool icon --out assets/icon/badoom-icon-1024.png`
    ICON_BIG ${PROJECT_SOURCE_DIR}/assets/icon/badoom-icon-1024.png)

file(GLOB BADOOM_PLUGIN_SOURCES CONFIGURE_DEPENDS
    ${PROJECT_SOURCE_DIR}/src/plugin/*.cpp
    ${PROJECT_SOURCE_DIR}/src/plugin/ui/*.cpp)
target_sources(Badoom PRIVATE ${BADOOM_PLUGIN_SOURCES})
target_include_directories(Badoom PRIVATE ${PROJECT_SOURCE_DIR}/src)

# UI assets (the JetBrains Mono font, OFL licence next to it). Declared here, not in tests/, so the generated
# sources live outside build/tests (gate G5 b checks -ffp-contract=off only for src/core and tests files).
juce_add_binary_data(BadoomUiData
    HEADER_NAME BadoomUiData.h
    NAMESPACE BadoomUiData
    SOURCES ${PROJECT_SOURCE_DIR}/assets/fonts/JetBrainsMono.ttf)
set_target_properties(BadoomUiData PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(badoom_plugin_tests PRIVATE BadoomUiData)

# The UI tool: `badoom_ui_tool snap --out DIR` writes a PNG of every UI state, `bench --out FILE.json` measures the
# frame costs, `icon --out FILE.png` draws the app icon. Not a test runner (tools/gate.sh G6 runs snap). The plugin sources are compiled
# straight into it, like in badoom_plugin_tests (the plugin target keeps its JUCE modules PRIVATE).
file(GLOB BADOOM_UI_TOOL_SOURCES CONFIGURE_DEPENDS
    ${PROJECT_SOURCE_DIR}/src/plugin/*.cpp
    ${PROJECT_SOURCE_DIR}/src/plugin/ui/*.cpp
    ${PROJECT_SOURCE_DIR}/tools/ui/*.cpp)
juce_add_console_app(badoom_ui_tool PRODUCT_NAME "badoom_ui_tool")
target_sources(badoom_ui_tool PRIVATE ${BADOOM_UI_TOOL_SOURCES})
target_include_directories(badoom_ui_tool PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(badoom_ui_tool
    PRIVATE
        badoom_core
        BadoomUiData
        ${BADOOM_PLUGIN_JUCE_MODULES}
        juce::juce_recommended_config_flags)
set_target_properties(badoom_ui_tool PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${BADOOM_BIN_DIR}")

target_link_libraries(Badoom
    PRIVATE
        badoom_core
        BadoomUiData
        ${BADOOM_PLUGIN_JUCE_MODULES}
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# The Standalone app is ours (PLAN v3.1 C13): a window without the system title bar. Only the Standalone wrapper gets the
# flag and the app source; the VST3 / CLAP wrappers and the test runners never see src/plugin/standalone/.
target_compile_definitions(Badoom_Standalone PRIVATE JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1)
target_sources(Badoom_Standalone PRIVATE ${PROJECT_SOURCE_DIR}/src/plugin/standalone/StandaloneApp.cpp)

clap_juce_extensions_plugin(TARGET Badoom
    CLAP_ID "com.badoom.badoom"
    CLAP_FEATURES instrument synthesizer drum)
