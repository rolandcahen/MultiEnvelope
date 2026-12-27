cmake_minimum_required(VERSION 3.22)

# Assemble par tools/export.py de la MCD Plugin Suite.
project(MultiEnvelope VERSION 1.6.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "" FORCE)

option(MCD_UNIVERSAL "Binaires universels Apple Silicon + Intel" ON)
option(MCD_INSTALL   "Copier les plug-ins dans ~/Library/Audio/Plug-Ins apres compilation" OFF)
if(MCD_UNIVERSAL)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
endif()

add_subdirectory(JUCE)
include(cmake/MCDPlugin.cmake)

enable_testing()
add_subdirectory(core)

set(MULTIENVELOPE_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/PluginProcessor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/PluginEditor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/EnvelopeView.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/StaticView.cpp)

mcd_add_plugin(MultiEnvelope
    CODE        MEnv
    BUNDLE      multienvelope
    NAME        "Multi Envelope"
    VERSION     1.6.0
    DESCRIPTION "Enveloppe de volume relative (BPF) globale et par canal pour fichiers multicanaux"
    CATEGORIES  Fx Tools Surround
    SOURCES     ${MULTIENVELOPE_SOURCES}
    KEYBOARD)

mcd_add_test(EnvelopeTest NAME "Multi Envelope"
    SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/Tests/EnvelopeTest.cpp ${MULTIENVELOPE_SOURCES})
