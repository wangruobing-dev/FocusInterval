cmake_minimum_required(VERSION 3.22)
project(FocusInterval VERSION 1.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/utf-8 /W4 /permissive-)
endif()

add_library(focus_timer src/timer.cpp)
target_include_directories(focus_timer PUBLIC src)

if(WIN32)
    enable_language(RC)
    add_executable(FocusInterval WIN32 src/windows.cpp src/settings.cpp src/focusinterval.rc)
    target_compile_definitions(FocusInterval PRIVATE
        UNICODE _UNICODE NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00
        FOCUSINTERVAL_VERSION=L\"${PROJECT_VERSION}\"
        FOCUSINTERVAL_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
        FOCUSINTERVAL_VERSION_MINOR=${PROJECT_VERSION_MINOR}
        FOCUSINTERVAL_VERSION_PATCH=${PROJECT_VERSION_PATCH})
    target_link_libraries(FocusInterval PRIVATE focus_timer user32 gdi32 msimg32 shell32 shlwapi shcore advapi32 comctl32 comdlg32 ole32 windowscodecs uuid winhttp)
    if(MINGW)
        target_link_options(FocusInterval PRIVATE -municode -static)
    endif()
    install(TARGETS FocusInterval RUNTIME DESTINATION .)
    install(FILES README.md README.zh-CN.md CHANGELOG.md DESTINATION .)
    install(FILES scripts/Import-TimeManagement.ps1 scripts/read-legacy-profile.cjs DESTINATION scripts)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(focus_timer_tests tests/timer_tests.cpp)
    target_link_libraries(focus_timer_tests PRIVATE focus_timer)
    add_test(NAME focus_timer COMMAND focus_timer_tests)
endif()
