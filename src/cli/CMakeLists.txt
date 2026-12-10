juce_add_console_app(badoom-cli PRODUCT_NAME "badoom-cli")

file(GLOB BADOOM_CLI_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
target_sources(badoom-cli PRIVATE ${BADOOM_CLI_SOURCES})

target_link_libraries(badoom-cli
    PRIVATE
        badoom_core
        juce::juce_core)

# After JUCE has set up the target, so this wins.
set_target_properties(badoom-cli PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${BADOOM_BIN_DIR}")

# Smoke test of the command line (every mode, bad input and bad flags).
add_test(NAME cli_smoke COMMAND sh ${CMAKE_SOURCE_DIR}/tests/cli/cli_smoke.sh $<TARGET_FILE:badoom-cli>)
