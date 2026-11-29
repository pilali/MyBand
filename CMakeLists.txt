cmake_minimum_required(VERSION 3.22)

project(MyBand VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS version")

# Correctifs locaux de JUCE (patches/juce-*.patch), appliqués au sous-module s'ils ne le sont pas déjà.
find_package(Git QUIET)
file(GLOB MYBAND_JUCE_PATCHES ${CMAKE_CURRENT_SOURCE_DIR}/patches/juce-*.patch)
list(SORT MYBAND_JUCE_PATCHES)
foreach(patch IN LISTS MYBAND_JUCE_PATCHES)
    execute_process(COMMAND ${GIT_EXECUTABLE} apply --reverse --check ${patch}
                    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/libs/JUCE
                    RESULT_VARIABLE already_applied OUTPUT_QUIET ERROR_QUIET)
    if(NOT already_applied EQUAL 0)
        execute_process(COMMAND ${GIT_EXECUTABLE} apply ${patch}
                        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/libs/JUCE
                        RESULT_VARIABLE apply_failed)
        if(apply_failed)
            message(FATAL_ERROR "Impossible d'appliquer ${patch} à JUCE")
        endif()
        message(STATUS "Correctif JUCE appliqué : ${patch}")
    endif()
endforeach()

add_subdirectory(libs/JUCE)

# LADSPA (Linux) : activé seulement si l'en-tête ladspa.h est présent (paquet ladspa-sdk).
set(MYBAND_LADSPA 0)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include(CheckIncludeFileCXX)
    check_include_file_cxx(ladspa.h MYBAND_HAS_LADSPA_H)
    if(MYBAND_HAS_LADSPA_H)
        set(MYBAND_LADSPA 1)
    else()
        message(STATUS "ladspa.h introuvable : hébergement LADSPA désactivé (installez ladspa-sdk)")
    endif()
endif()

# Windows : les interfaces modgui demandent WebView2 (paquet NuGet Microsoft.Web.WebView2, lié
# statiquement ; voir JUCE_WEBVIEW2_PACKAGE_LOCATION). Sans lui, MyBand se compile sans modgui.
set(MYBAND_WEBVIEW2 FALSE)
if(WIN32)
    list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/libs/JUCE/extras/Build/CMake")
    find_package(WebView2 QUIET)
    if(WebView2_FOUND)
        set(MYBAND_WEBVIEW2 TRUE)
        message(STATUS "WebView2 trouvé : interfaces modgui activées")
    else()
        message(STATUS "WebView2 introuvable : interfaces modgui désactivées sous Windows")
    endif()
endif()

# Windows : pilotes ASIO via le SDK officiel de Steinberg, utilisé sous sa licence GPLv3 (compatible
# avec l'AGPLv3 de MyBand). Le SDK n'est pas versionné : il est téléchargé chez Steinberg (empreinte
# SHA-256 vérifiée), ou pris dans MYBAND_ASIO_SDK_DIR (dossier ASIOSDK contenant common/iasiodrv.h).
set(MYBAND_ASIO FALSE)
if(WIN32)
    option(MYBAND_WITH_ASIO "Prise en charge des pilotes ASIO (SDK Steinberg, GPLv3)" ON)
    set(MYBAND_ASIO_SDK_DIR "" CACHE PATH "Dossier du SDK ASIO (vide = téléchargement)")

    if(MYBAND_WITH_ASIO)
        if(NOT MYBAND_ASIO_SDK_DIR)
            include(FetchContent)
            FetchContent_Declare(asiosdk
                URL https://download.steinberg.net/sdk_downloads/ASIO-SDK_2.3.4_2025-10-15.zip
                URL_HASH SHA256=d5ebf0c20dd2c5f43771fd0c1418f4b361bf52434ee670097cfa6b3a335e2eca
                DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
            FetchContent_MakeAvailable(asiosdk)
            set(MYBAND_ASIO_SDK_DIR ${asiosdk_SOURCE_DIR})
        endif()

        if(EXISTS ${MYBAND_ASIO_SDK_DIR}/common/iasiodrv.h)
            set(MYBAND_ASIO TRUE)
            message(STATUS "SDK ASIO : ${MYBAND_ASIO_SDK_DIR}")
        else()
            message(WARNING "SDK ASIO introuvable dans ${MYBAND_ASIO_SDK_DIR} : ASIO désactivé")
        endif()
    endif()
endif()

juce_add_gui_app(MyBand
    PRODUCT_NAME "MyBand"
    COMPANY_NAME "MyBand Project"
    BUNDLE_ID "org.myband.daw"
    VERSION ${PROJECT_VERSION}
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "MyBand a besoin du micro pour enregistrer des pistes audio."
    NEEDS_WEB_BROWSER TRUE
    NEEDS_WEBVIEW2 ${MYBAND_WEBVIEW2})  # interfaces modgui des plugins LV2 (WebKitGTK chargé à l'exécution sous Linux)

juce_generate_juce_header(MyBand)

file(GLOB_RECURSE MYBAND_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/*.h)
target_sources(MyBand PRIVATE ${MYBAND_SOURCES})
target_include_directories(MyBand PRIVATE Source)

target_compile_definitions(MyBand PRIVATE
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:MyBand,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:MyBand,JUCE_VERSION>"
    JUCE_WEB_BROWSER=1
    JUCE_USE_CURL=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_LV2=1
    JUCE_PLUGINHOST_AU=$<IF:$<PLATFORM_ID:Darwin>,1,0>
    JUCE_PLUGINHOST_LADSPA=${MYBAND_LADSPA}
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_ASIO=$<BOOL:${MYBAND_ASIO}>
    $<$<BOOL:${MYBAND_WEBVIEW2}>:JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1>)

if(MYBAND_ASIO)
    # seuls les en-têtes d'interface (common/) sont nécessaires : JUCE implémente lui-même l'hôte ASIO
    target_include_directories(MyBand PRIVATE ${MYBAND_ASIO_SDK_DIR}/common)
endif()

# Fichiers web des interfaces modgui (moteur modgui.js de mod-ui), embarqués sous forme de zip
file(GLOB_RECURSE MYBAND_MODGUI_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/Resources/modgui/*)
set(MYBAND_MODGUI_ZIP ${CMAKE_CURRENT_BINARY_DIR}/modgui.zip)
add_custom_command(OUTPUT ${MYBAND_MODGUI_ZIP}
    COMMAND ${CMAKE_COMMAND} -E rm -f ${MYBAND_MODGUI_ZIP}
    COMMAND ${CMAKE_COMMAND} -E tar cf ${MYBAND_MODGUI_ZIP} --format=zip .
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/Resources/modgui
    DEPENDS ${MYBAND_MODGUI_FILES}
    COMMENT "Archive des fichiers modgui")
juce_add_binary_data(MyBandModGuiData
    HEADER_NAME ModGuiData.h
    NAMESPACE ModGuiData
    SOURCES ${MYBAND_MODGUI_ZIP})

target_link_libraries(MyBand
    PRIVATE
        MyBandModGuiData
        juce::juce_audio_utils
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
        Source/Drummer/DrummerGenerator.cpp
        Source/Model/Project.cpp
        Source/Model/SongSections.cpp)
    target_include_directories(MyBandTests PRIVATE Source)
    target_compile_definitions(MyBandTests PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
    target_link_libraries(MyBandTests
        PRIVATE juce::juce_core juce::juce_data_structures juce::juce_graphics
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
    enable_testing()
    add_test(NAME drummer COMMAND MyBandTests --quiet)
endif()
