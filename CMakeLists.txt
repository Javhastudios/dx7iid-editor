cmake_minimum_required(VERSION 3.22)

# Versión mínima de macOS (High Sierra). Tiene que ir ANTES de project() para que se aplique.
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Versión mínima de macOS")

project(DX7IIDEditor VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# JUCE se descarga automáticamente al configurar.
# Para usar una copia local: -DFETCHCONTENT_SOURCE_DIR_JUCE=/ruta/a/JUCE
include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.10
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

# El editor web (sin tocar) y el puente, metidos dentro del plugin
juce_add_binary_data(Dx7WebData SOURCES
    web/dx7iid-editor.html
    web/bridge.js)

set(DX7_FORMATS Standalone VST3)
if(APPLE)
    list(APPEND DX7_FORMATS AU)
endif()

juce_add_plugin(DX7IIDEditor
    PRODUCT_NAME "DX7IID Editor"
    COMPANY_NAME "Javhastudios"
    BUNDLE_ID "com.javhastudios.dx7iideditor"
    PLUGIN_MANUFACTURER_CODE Javh
    PLUGIN_CODE Dx7e
    FORMATS ${DX7_FORMATS}
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    NEEDS_WEB_BROWSER TRUE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument External
    AU_MAIN_TYPE kAudioUnitType_MusicDevice)

set(DX7_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_sources(DX7IIDEditor PRIVATE ${DX7_SOURCES})
target_include_directories(DX7IIDEditor PRIVATE Source)

if(MSVC)
    target_compile_options(DX7IIDEditor PRIVATE /utf-8)
endif()

set(DX7_DEFINITIONS
    JUCE_WEB_BROWSER=1
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_compile_definitions(DX7IIDEditor PUBLIC ${DX7_DEFINITIONS})

target_link_libraries(DX7IIDEditor
    PRIVATE
        Dx7WebData
        juce::juce_audio_utils
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Tabla de parámetros y mensajes en JSON, para compararla con el editor web (sin JUCE)
add_executable(protocol_dump EXCLUDE_FROM_ALL tests/protocol_dump.cpp)
target_include_directories(protocol_dump PRIVATE Source)

# Prueba de humo del procesador (no se compila por defecto):
#   cmake --build build --target dx7_smoke && ./build/dx7_smoke_artefacts/Release/dx7_smoke
juce_add_console_app(dx7_smoke PRODUCT_NAME "dx7_smoke" NEEDS_WEB_BROWSER TRUE)
set_target_properties(dx7_smoke PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_sources(dx7_smoke PRIVATE tests/smoke.cpp ${DX7_SOURCES})
target_include_directories(dx7_smoke PRIVATE Source)
target_compile_definitions(dx7_smoke PRIVATE ${DX7_DEFINITIONS} JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(dx7_smoke PRIVATE Dx7WebData juce::juce_audio_utils juce::juce_gui_extra juce::juce_recommended_config_flags)

# Prueba con el editor real (navegador integrado). Necesita pantalla (xvfb en Linux):
#   cmake --build build --target dx7_editor_test && xvfb-run -a ./build/dx7_editor_test_artefacts/Release/dx7_editor_test
juce_add_gui_app(dx7_editor_test PRODUCT_NAME "dx7_editor_test" NEEDS_WEB_BROWSER TRUE)
set_target_properties(dx7_editor_test PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_sources(dx7_editor_test PRIVATE tests/editor_test.cpp ${DX7_SOURCES})
target_include_directories(dx7_editor_test PRIVATE Source)
target_compile_definitions(dx7_editor_test PRIVATE ${DX7_DEFINITIONS} JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(dx7_editor_test PRIVATE Dx7WebData juce::juce_audio_utils juce::juce_gui_extra juce::juce_recommended_config_flags)
