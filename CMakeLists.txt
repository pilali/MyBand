cmake_minimum_required(VERSION 3.22)

project(MyBand VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS version")

add_subdirectory(libs/JUCE)

juce_add_gui_app(MyBand
    PRODUCT_NAME "MyBand"
    COMPANY_NAME "MyBand Project"
    BUNDLE_ID "org.myband.daw"
    VERSION ${PROJECT_VERSION}
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "MyBand a besoin du micro pour enregistrer des pistes audio.")

juce_generate_juce_header(MyBand)

file(GLOB_RECURSE MYBAND_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/*.h)
target_sources(MyBand PRIVATE ${MYBAND_SOURCES})
target_include_directories(MyBand PRIVATE Source)

target_compile_definitions(MyBand PRIVATE
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:MyBand,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:MyBand,JUCE_VERSION>"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_LV2=1
    JUCE_PLUGINHOST_AU=$<IF:$<PLATFORM_ID:Darwin>,1,0>
    JUCE_PLUGINHOST_LADSPA=$<IF:$<PLATFORM_ID:Linux>,1,0>
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(MyBand
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Tests (générateur du batteur virtuel)
option(MYBAND_BUILD_TESTS "Compiler les tests" ON)
if(MYBAND_BUILD_TESTS)
    juce_add_console_app(MyBandTests PRODUCT_NAME "MyBandTests")
    juce_generate_juce_header(MyBandTests)
    target_sources(MyBandTests PRIVATE
        Tests/DrummerTests.cpp
        Source/Drummer/DrummerStyles.cpp
        Source/Drummer/DrummerGenerator.cpp)
    target_include_directories(MyBandTests PRIVATE Source)
    target_compile_definitions(MyBandTests PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
    target_link_libraries(MyBandTests
        PRIVATE juce::juce_core juce::juce_data_structures juce::juce_graphics
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
    enable_testing()
    add_test(NAME drummer COMMAND MyBandTests --quiet)
endif()
