cmake_minimum_required(VERSION 3.22)
project(Ratchet VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(RATCHET_DSP_DIR "${CMAKE_SOURCE_DIR}/dsp" CACHE PATH "Directory holding the ratchet_dsp sources")
option(RATCHET_BUILD_PLUGIN "Build the VST3 plug-in (needs external/JUCE)" ON)

# ---- ratchet_dsp: the engine. Plain C++20, no JUCE, so tests run headless. ----
# Sources are globbed so a new .cpp never needs a CMakeLists edit.
file(GLOB RATCHET_DSP_SOURCES CONFIGURE_DEPENDS "${RATCHET_DSP_DIR}/*.cpp")
add_library(ratchet_dsp STATIC ${RATCHET_DSP_SOURCES})
# Headers are included as "dsp/Types.h", so the include root is the parent directory.
cmake_path(GET RATCHET_DSP_DIR PARENT_PATH RATCHET_DSP_INCLUDE_ROOT)
target_include_directories(ratchet_dsp PUBLIC "${RATCHET_DSP_INCLUDE_ROOT}")
if(MSVC)
    target_compile_options(ratchet_dsp PRIVATE /W4 /permissive-)
endif()

# ---- Tests: every tests/test_*.cpp is its own executable with its own main(). ----
enable_testing()
file(GLOB RATCHET_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/tests/test_*.cpp")
foreach(test_source ${RATCHET_TEST_SOURCES})
    cmake_path(GET test_source STEM test_name)
    add_executable(${test_name} ${test_source})
    target_link_libraries(${test_name} PRIVATE ratchet_dsp)
    target_include_directories(${test_name} PRIVATE "${CMAKE_SOURCE_DIR}/tests")
    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()

# ---- The VST3 plug-in ----
if(RATCHET_BUILD_PLUGIN)
    add_subdirectory(external/JUCE)

    juce_add_plugin(Ratchet
        COMPANY_NAME "Matt Skalicky"
        BUNDLE_ID com.mattskalicky.ratchet
        PLUGIN_MANUFACTURER_CODE Mska
        PLUGIN_CODE Rtch
        FORMATS VST3
        PRODUCT_NAME "Ratchet"
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        VST3_CATEGORIES Fx
        COPY_PLUGIN_AFTER_BUILD FALSE)

    file(GLOB_RECURSE RATCHET_PLUGIN_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/plugin/*.cpp")
    target_sources(Ratchet PRIVATE ${RATCHET_PLUGIN_SOURCES})
    target_include_directories(Ratchet PRIVATE "${CMAKE_SOURCE_DIR}/plugin")

    target_compile_definitions(Ratchet PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)

    target_link_libraries(Ratchet
        PRIVATE
            juce::juce_audio_utils
        PUBLIC
            ratchet_dsp
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)

    # ---- ratchet_plugin_check: headless factory-preset acceptance test of the plug-in shell ----
    juce_add_console_app(ratchet_plugin_check PRODUCT_NAME "ratchet_plugin_check")
    target_sources(ratchet_plugin_check PRIVATE ${RATCHET_PLUGIN_SOURCES} "${CMAKE_SOURCE_DIR}/plugin_checks/main.cpp")
    target_include_directories(ratchet_plugin_check PRIVATE "${CMAKE_SOURCE_DIR}/plugin")
    target_compile_definitions(ratchet_plugin_check PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JucePlugin_Name="Ratchet")
    target_link_libraries(ratchet_plugin_check
        PRIVATE
            ratchet_dsp
            juce::juce_audio_utils
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags)
    add_test(NAME ratchet_plugin_check COMMAND ratchet_plugin_check)

    # ---- ratchet_ui_snapshot: renders the editor headless into PNG files for visual review ----
    juce_add_console_app(ratchet_ui_snapshot PRODUCT_NAME "ratchet_ui_snapshot")
    target_sources(ratchet_ui_snapshot PRIVATE ${RATCHET_PLUGIN_SOURCES} "${CMAKE_SOURCE_DIR}/plugin_checks/snapshot.cpp")
    target_include_directories(ratchet_ui_snapshot PRIVATE "${CMAKE_SOURCE_DIR}/plugin")
    target_compile_definitions(ratchet_ui_snapshot PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JucePlugin_Name="Ratchet")
    target_link_libraries(ratchet_ui_snapshot
        PRIVATE
            ratchet_dsp
            juce::juce_audio_utils
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags)
endif()
