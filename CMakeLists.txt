cmake_minimum_required(VERSION 3.20)
project(ClassPicker VERSION 1.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Ship a self-contained executable: static MSVC runtime avoids requiring the
# Visual C++ Redistributable on a clean Windows 10 machine.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

set(APP_OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/bin")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${APP_OUTPUT_DIR}")
foreach(cfg Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${cfg}" CFG)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${CFG} "${APP_OUTPUT_DIR}")
endforeach()

set(SDL3_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL3")
set(SDL3_TTF_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL3_ttf")
set(SDL3_IMAGE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL3_image")

option(CLASSPICKER_CONSOLE "Build a console executable for debugging" OFF)
option(CLASSPICKER_BUILD_TESTS "Build the core logic self-tests" OFF)
set(CLASSPICKER_SOURCES
    src/main.cpp
    src/app.cpp
    src/util.cpp
    src/json.cpp
    src/model.cpp
    src/formula.cpp
    src/ui.cpp
)
if(CLASSPICKER_CONSOLE)
    add_executable(ClassPicker ${CLASSPICKER_SOURCES})
else()
    add_executable(ClassPicker WIN32 ${CLASSPICKER_SOURCES})
endif()

target_include_directories(ClassPicker PRIVATE
    "${SDL3_ROOT}/include"
    "${SDL3_TTF_ROOT}/include"
    "${SDL3_IMAGE_ROOT}/include"
)

target_link_directories(ClassPicker PRIVATE
    "${SDL3_ROOT}/lib/x64"
    "${SDL3_TTF_ROOT}/lib/x64"
    "${SDL3_IMAGE_ROOT}/lib"
)

target_link_libraries(ClassPicker PRIVATE SDL3 SDL3_ttf SDL3_image)

if(MSVC)
    target_compile_options(ClassPicker PRIVATE /utf-8 /W3 /permissive- /Zc:__cplusplus)
    target_compile_definitions(ClassPicker PRIVATE
        _CRT_SECURE_NO_WARNINGS
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        _WIN32_WINNT=0x0A00
        WINVER=0x0A00
        NTDDI_VERSION=0x0A000000
    )
    target_link_options(ClassPicker PRIVATE
        "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/assets/ClassPicker.manifest"
    )
    if(CLASSPICKER_CONSOLE)
        target_compile_definitions(ClassPicker PRIVATE SDL_MAIN_HANDLED)
        target_link_options(ClassPicker PRIVATE /SUBSYSTEM:CONSOLE)
    else()
        target_link_options(ClassPicker PRIVATE /SUBSYSTEM:WINDOWS)
    endif()
endif()

file(GLOB SDL3_IMAGE_DLLS "${SDL3_IMAGE_ROOT}/bin/*.dll")
file(GLOB VCRUNTIME_DLLS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/runtime/x64/*.dll")
add_custom_command(TARGET ClassPicker POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${SDL3_ROOT}/bin/SDL3.dll"
        "${SDL3_TTF_ROOT}/bin/SDL3_ttf.dll"
        ${SDL3_IMAGE_DLLS}
        ${VCRUNTIME_DLLS}
        "$<TARGET_FILE_DIR:ClassPicker>"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:ClassPicker>/assets"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licenses"
        "$<TARGET_FILE_DIR:ClassPicker>/licenses"
    COMMENT "Copying SDL/runtime DLLs and app assets"
)

# Copy documentation next to the executable for a portable folder layout.
add_custom_command(TARGET ClassPicker POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/README.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/BUILDING.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
        "$<TARGET_FILE_DIR:ClassPicker>"
)

if(CLASSPICKER_BUILD_TESTS)
    enable_testing()
    add_executable(ClassPickerTests
        tests/core_tests.cpp
        src/util.cpp
        src/json.cpp
        src/model.cpp
        src/formula.cpp
    )
    target_include_directories(ClassPickerTests PRIVATE src)
    if(MSVC)
        target_compile_options(ClassPickerTests PRIVATE /utf-8 /W3 /permissive- /Zc:__cplusplus)
        target_compile_definitions(ClassPickerTests PRIVATE
            _CRT_SECURE_NO_WARNINGS
            NOMINMAX
            WIN32_LEAN_AND_MEAN
            _WIN32_WINNT=0x0A00
            WINVER=0x0A00
        )
    endif()
    add_test(NAME core-logic COMMAND ClassPickerTests)
endif()


