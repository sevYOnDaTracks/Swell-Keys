cmake_minimum_required(VERSION 3.22)

project(SwellKeys VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
if(NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "" FORCE)   # -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" for a Universal Binary
endif()
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/utf-8)
endif()

# Sanitizers for the test builds: -DSWELL_SANITIZE=address or -DSWELL_SANITIZE=undefined
set(SWELL_SANITIZE "" CACHE STRING "Clang sanitizer to enable (address, undefined, thread)")
if(SWELL_SANITIZE)
    add_compile_options(-fsanitize=${SWELL_SANITIZE} -fno-omit-frame-pointer)
    add_link_options(-fsanitize=${SWELL_SANITIZE})
endif()

# JUCE 8.0.10: third_party/JUCE when present (on this machine a link to the copy used by Swell Balance),
# otherwise fetched from GitHub (CI, Windows).
set(SWELL_JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/JUCE" CACHE PATH "JUCE source folder")
if(EXISTS "${SWELL_JUCE_DIR}/CMakeLists.txt")
    add_subdirectory(${SWELL_JUCE_DIR} ${CMAKE_BINARY_DIR}/JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.10 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# Monocypher (BSD-2-Clause or CC0): Ed25519 check of Swell licence files (shared module Source/Licence).
include(FetchContent)
set(SWELL_LOCAL_MONOCYPHER "${CMAKE_CURRENT_SOURCE_DIR}/../Swell-Stereo-Spatial/build/_deps/monocypher-src")
if(NOT DEFINED FETCHCONTENT_SOURCE_DIR_MONOCYPHER AND EXISTS "${SWELL_LOCAL_MONOCYPHER}/src/monocypher.c")
    set(FETCHCONTENT_SOURCE_DIR_MONOCYPHER "${SWELL_LOCAL_MONOCYPHER}")
endif()
FetchContent_Declare(monocypher GIT_REPOSITORY https://github.com/LoupVaillant/Monocypher.git GIT_TAG 4.0.3 GIT_SHALLOW TRUE SOURCE_SUBDIR none)
FetchContent_MakeAvailable(monocypher)
add_library(monocypher STATIC "${monocypher_SOURCE_DIR}/src/monocypher.c" "${monocypher_SOURCE_DIR}/src/optional/monocypher-ed25519.c")
target_include_directories(monocypher PUBLIC "${monocypher_SOURCE_DIR}/src" "${monocypher_SOURCE_DIR}/src/optional")
set_target_properties(monocypher PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(APPLE)
    set(SWELL_FORMATS VST3 AU Standalone)
else()
    set(SWELL_FORMATS VST3 Standalone)
endif()
option(SWELL_COPY_AFTER_BUILD "Copy the plugin to ~/Library/Audio/Plug-Ins after building" OFF)
option(SWELL_BUILD_TESTS "Build the offline engine tests, the host test and the render tool" ON)

juce_add_binary_data(SwellKeysAssets SOURCES
    Assets/Branding/swell_logo.png
    Assets/Branding/swell_mark.png
    Assets/Metadata/display_names.json
    Resources/Fonts/geist_regular.ttf      # Geist, SIL Open Font License 1.1 (Resources/Fonts/OFL.txt)
    Resources/Fonts/geist_semibold.ttf)

# Instrument artwork: every image of Resources/Illustrations (found by name at run time, see Source/UI/Illustrations.h:
# "Category - <category folder>.jpg", "<category folder> - <instrument name>.jpg"). A new image is picked up by the next build.
file(GLOB SWELL_ILLUSTRATIONS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Illustrations/*.jpg"
                                                "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Illustrations/*.png")
list(SORT SWELL_ILLUSTRATIONS)
juce_add_binary_data(SwellKeysIllustrations HEADER_NAME IllustrationData.h NAMESPACE IllustrationData SOURCES ${SWELL_ILLUSTRATIONS})

juce_add_plugin(SwellKeys
    COMPANY_NAME "Swell Audio"
    COMPANY_WEBSITE "https://swell-audio.fr"
    BUNDLE_ID "fr.swell-audio.keys"
    PLUGIN_MANUFACTURER_CODE Swel
    PLUGIN_CODE Skys
    FORMATS ${SWELL_FORMATS}
    PRODUCT_NAME "Swell Keys"
    DESCRIPTION "Premium Keyboard Collection"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    VST3_CATEGORIES Instrument Sampler
    MICROPHONE_PERMISSION_ENABLED FALSE
    COPY_PLUGIN_AFTER_BUILD ${SWELL_COPY_AFTER_BUILD})

set(SWELL_KEYS_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Parameters/Parameters.cpp
    Source/Utilities/AppPaths.cpp
    Source/Engine/SampleMapping/NoteNames.cpp
    Source/Engine/SampleMapping/KeyMap.cpp
    Source/Engine/SampleEngine/Instrument.cpp
    Source/Engine/SampleEngine/InstrumentLoader.cpp
    Source/Engine/SampleEngine/SampleAnalysis.cpp
    Source/Engine/SampleEngine/SampleDecode.cpp
    Source/Engine/VoiceManager/Voice.cpp
    Source/Engine/VoiceManager/VoiceManager.cpp
    Source/Engine/Streaming/DiskStreamer.cpp
    Source/Engine/Effects/ReverbEngine.cpp
    Source/Engine/Effects/DelayEngine.cpp
    Source/Engine/Effects/EffectsChain.cpp
    Source/Engine/Effects/TempoReverseEngine.cpp
    Source/Engine/Effects/ReverseReverbEngine.cpp
    Source/Engine/ReverseEngine/SampleReverse.cpp
    Source/Library/LibraryScanner/WavMetadata.cpp
    Source/Library/LibraryScanner/LibraryScanner.cpp
    Source/Library/LibraryIndexer/LibraryIndex.cpp
    Source/Library/Metadata/DisplayNames.cpp
    Source/Library/LibraryService.cpp
    Source/Library/PresetManager/Preset.cpp
    Source/Library/PresetManager/UserData.cpp
    Source/Library/PresetManager/PresetManager.cpp
    Source/UI/Theme/SwellKeysLook.cpp
    Source/UI/Illustrations.cpp
    Source/UI/Components/Knob.cpp
    Source/UI/Components/EffectsPanel.cpp
    Source/UI/Components/KeyboardPanel.cpp
    Source/UI/Components/BrowserPanel.cpp
    Source/UI/Components/LevelMeter.cpp
    Source/UI/Components/IconButton.cpp
    Source/UI/Components/Dialogs.cpp
    Source/UI/Components/LibraryPage.cpp
    Source/UI/Components/Controls.cpp
    Source/UI/Components/PageTabs.cpp
    Source/UI/Rack/FxModule.cpp
    Source/UI/Rack/FxRack.cpp
    Source/UI/Rack/RackModules.cpp
    Source/UI/Rack/ModuleEditor.cpp
    Source/UI/Reverse/ReversePage.cpp
    Source/UI/Reverse/WaveformView.cpp
    Source/Licence/SwellLicence.cpp)

target_sources(SwellKeys PRIVATE ${SWELL_KEYS_SOURCES})
target_include_directories(SwellKeys PUBLIC Source)
target_compile_definitions(SwellKeys PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_REPORT_APP_USAGE=0
    SWELL_KEYS_VERSION="${PROJECT_VERSION}")
target_link_libraries(SwellKeys
    PRIVATE SwellKeysAssets SwellKeysIllustrations monocypher juce::juce_audio_utils juce::juce_dsp juce::juce_cryptography
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)

if(SWELL_BUILD_TESTS)
    enable_testing()
    # Offline engine tests: library scan, mapping, voices, sustain, stealing, state, renders.
    juce_add_console_app(SwellKeysTests PRODUCT_NAME "SwellKeysTests")
    target_sources(SwellKeysTests PRIVATE Tests/EngineTests.cpp Tests/PresetTests.cpp Tests/LibraryTests.cpp Tests/StreamingTests.cpp Tests/FxTests.cpp Tests/IllustrationTests.cpp Tests/LevelTests.cpp Tests/StandaloneHeaders.cpp)
    # Phase 5 (Reverse): integration (scaffold) + one file per work package (A sample, B tempo FX, C reverse reverb, D UI).
    target_sources(SwellKeysTests PRIVATE Tests/ReverseTests.cpp Tests/ReverseSampleTests.cpp Tests/ReverseFxTests.cpp Tests/ReverseReverbTests.cpp Tests/ReversePageTests.cpp)
    target_include_directories(SwellKeysTests PRIVATE "${SWELL_JUCE_DIR}/modules")
    target_compile_definitions(SwellKeysTests PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
    target_link_libraries(SwellKeysTests PRIVATE SwellKeys SwellKeysAssets SwellKeysIllustrations)
    add_test(NAME SwellKeysEngine COMMAND SwellKeysTests)

    # Host test: loads the built VST3 / AU like a DAW, plays MIDI, checks the audio and the state round trip.
    juce_add_console_app(SwellKeysHostTest PRODUCT_NAME "SwellKeysHostTest")
    target_sources(SwellKeysHostTest PRIVATE Tests/HostTest.cpp)
    target_compile_definitions(SwellKeysHostTest PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_AU=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(SwellKeysHostTest PRIVATE juce::juce_audio_utils juce::juce_audio_processors
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

    # Render tool: plays a phrase on every instrument and writes WAV files to listen to.
    juce_add_console_app(SwellKeysRender PRODUCT_NAME "SwellKeysRender")
    target_sources(SwellKeysRender PRIVATE Tools/Render.cpp)
    target_include_directories(SwellKeysRender PRIVATE "${SWELL_JUCE_DIR}/modules")
    target_compile_definitions(SwellKeysRender PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
    target_link_libraries(SwellKeysRender PRIVATE SwellKeys SwellKeysAssets SwellKeysIllustrations)
endif()
