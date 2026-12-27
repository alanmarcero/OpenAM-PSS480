# OpenAM-PSS480 — Hardware-Level PSS-480 / PSS-580 Emulator (VST3 / AU / LV2 / CLAP / Standalone)
cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
endif()
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" PSS480_VERSION LIMIT_COUNT 1)
string(STRIP "${PSS480_VERSION}" PSS480_VERSION)

project(OpenPSS480 VERSION ${PSS480_VERSION} LANGUAGES C CXX)

if(MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/Zc:lambda>)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    link_libraries(atomic)
endif()
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(CTest)
enable_testing()
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/OpenAMSuite.cmake)

# Pure C++17 hardware emulator core (zero JUCE dependency)
add_library(pss480_core STATIC
    src/hw/Cpu65C02.cpp
    src/hw/YM3420Fm.cpp
    src/hw/YM3419Ryp7.cpp
    src/hw/PSS480Board.cpp)
set_target_properties(pss480_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(pss480_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
if(MSVC)
    target_compile_options(pss480_core PRIVATE /O2 /W3)
else()
    target_compile_options(pss480_core PRIVATE -O3 -Wall -Wextra)
endif()
if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(pss480_core PRIVATE /O2 /clang:-O3)
endif()

# Headless CPU + real-ROM hardware unit & verification test runner
option(PSS480_BUILD_TESTS "Build 65C02 CPU and PSS-480 hardware verification tests" ON)
if(PSS480_BUILD_TESTS)
    add_executable(pss480_tests tests/pss480_tests.cpp)
    target_link_libraries(pss480_tests PRIVATE pss480_core)
    add_test(NAME pss480_cpu_matrix_tests COMMAND pss480_tests)
endif()

# JUCE 8 VST3 / AU / LV2 / CLAP / Standalone plugin + headless screenshot & validator
option(PSS480_BUILD_PLUGIN "Build JUCE VST3 / Standalone plugin" ON)
if(PSS480_BUILD_PLUGIN)
    set(PSS480_JUCE_DIR "" CACHE PATH "Path to local JUCE 8 checkout (empty: FetchContent from GitHub)")
    if(PSS480_JUCE_DIR)
        add_subdirectory(${PSS480_JUCE_DIR} juce)
    else()
        include(FetchContent)
        FetchContent_Declare(juce
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 8.0.9
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(juce)
    endif()

    set(PSS480_FORMATS "" CACHE STRING "Plugin formats (default: VST3 Standalone; AU on macOS; LV2 on Linux)")
    if(PSS480_FORMATS)
        set(FORMATS ${PSS480_FORMATS})
    else()
        set(FORMATS VST3 Standalone)
        if(APPLE)
            list(APPEND FORMATS AU)
        elseif(UNIX)
            list(APPEND FORMATS LV2)
        endif()
    endif()

    juce_add_plugin(OpenPSS480
        PRODUCT_NAME "OpenAM-PSS480"
        COMPANY_NAME "Alan Marcero"
        BUNDLE_ID "com.alanmarcero.openampss480"
        PLUGIN_MANUFACTURER_CODE Amrc
        PLUGIN_CODE P480
        FORMATS ${FORMATS}
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT TRUE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        COPY_PLUGIN_AFTER_BUILD FALSE
        VST3_CATEGORIES Instrument Synth
        AU_MAIN_TYPE kAudioUnitType_MusicDevice
        LV2URI "https://github.com/alanmarcero/OpenAM-PSS480"
        ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png"
        MICROPHONE_PERMISSION_ENABLED FALSE)

    juce_add_binary_data(OpenPSS480Data SOURCES
        fonts/ArchivoCondensed-Bold.ttf
        fonts/ArchivoSemiCondensed-Bold.ttf
        fonts/Michroma-Regular.ttf
        presets/Alan_M_PSS480_Bank_A.syx
        presets/Alan_M_PSS480_Bank_A_names.txt)

    set(PSS480_PLUGIN_SOURCES
        src/PluginProcessor.cpp
        src/PluginEditor.cpp
        src/ui/PSS480Panel.cpp)

    target_sources(OpenPSS480 PRIVATE ${PSS480_PLUGIN_SOURCES})
    target_include_directories(OpenPSS480 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(OpenPSS480 PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_REPORT_APP_USAGE=0)
    target_link_libraries(OpenPSS480
        PRIVATE
            pss480_core
            OpenPSS480Data
            juce::juce_audio_utils
            juce::juce_gui_extra
        PUBLIC
            juce::juce_recommended_config_flags)

    if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(OpenPSS480 PUBLIC /O2 /clang:-O3)
    endif()

    openam_configure_audio_drivers(OpenPSS480)
    openam_attach_low_latency_standalone(OpenPSS480 "${CMAKE_CURRENT_SOURCE_DIR}/src/suite/LowLatencyStandaloneApp.cpp")
    openam_add_clap_target(OpenPSS480 "com.alanmarcero.openampss480" instrument synthesizer polyphonic stereo)
    openam_sign_macos_bundles(OpenPSS480)

    option(PSS480_SNAPSHOT "Build headless UI screenshot and VST3 validation tool" ON)
    if(PSS480_SNAPSHOT)
        juce_add_console_app(OpenPSS480Shot PRODUCT_NAME "OpenPSS480Shot")
        target_sources(OpenPSS480Shot PRIVATE tools/snapshot.cpp ${PSS480_PLUGIN_SOURCES})
        target_include_directories(OpenPSS480Shot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_compile_definitions(OpenPSS480Shot PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_DISPLAY_SPLASH_SCREEN=0
            JUCE_REPORT_APP_USAGE=0
            JUCE_STANDALONE_APPLICATION=1
            JucePlugin_Build_Standalone=0
            JucePlugin_VersionString="${PSS480_VERSION}"
            JUCE_PLUGINHOST_VST3=1
            JUCE_MODAL_LOOPS_PERMITTED=1)
        target_link_libraries(OpenPSS480Shot PRIVATE
            pss480_core
            OpenPSS480Data
            juce::juce_audio_utils
            juce::juce_audio_processors
            juce::juce_gui_extra
            juce::juce_recommended_config_flags)
        if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            target_compile_options(OpenPSS480Shot PRIVATE /O2 /clang:-O3)
        endif()
        if(MSVC)
            target_link_options(OpenPSS480Shot PRIVATE /STACK:16777216)
        endif()
        add_test(NAME pss480_ui_suite_checks COMMAND OpenPSS480Shot --test-ui)
        set_tests_properties(pss480_ui_suite_checks PROPERTIES ENVIRONMENT
            "HOME=${CMAKE_CURRENT_BINARY_DIR}/test_home;CFFIXED_USER_HOME=${CMAKE_CURRENT_BINARY_DIR}/test_home")
    endif()
endif()
