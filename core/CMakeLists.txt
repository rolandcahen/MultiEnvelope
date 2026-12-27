# Socle commun, compile avec chaque plug-in (les modules JUCE dependent des reglages de la cible).
add_library(mcd_core INTERFACE)
target_include_directories(mcd_core INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_sources(mcd_core INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/mcd/SelectionCapture.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/mcd/DiagnosticLog.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/mcd/WorkflowBar.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/mcd/ChannelMeters.cpp)

mcd_add_test(CoreTest NAME "MCD Core" SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/tests/CoreTest.cpp)
