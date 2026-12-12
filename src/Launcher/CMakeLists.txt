# OblivionLauncher64 (Launcher.cpp): the launcher for Linux and macOS, with Play, Install from GOG and Exit.
# Part of the main build (the top-level CMakeLists.txt adds it, with its SDL2) or on its own:
#   python3 -I toolchain/tools/get_deps.py && cmake -G Ninja -S src/Launcher -B build/launcher && ninja -C build/launcher
# Needs stb_truetype and Uncial Antiqua from toolchain/tools/get_deps.py; the font is built into the binary.
cmake_minimum_required(VERSION 3.20)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)   # on its own, not in the main build
    project(OblivionLauncher C CXX)
    find_package(SDL2 REQUIRED)
endif()

set(LAUNCHER_DEPS ${CMAKE_CURRENT_SOURCE_DIR}/../../toolchain/deps)
set(LAUNCHER_STB ${LAUNCHER_DEPS}/stb-9f755b6)
set(LAUNCHER_FONT ${LAUNCHER_DEPS}/uncialantiqua-e2eaacb/UncialAntiqua-Regular.ttf)
if(NOT EXISTS ${LAUNCHER_STB}/stb_truetype.h OR NOT EXISTS ${LAUNCHER_FONT})
    message(FATAL_ERROR "OblivionLauncher64 needs stb_truetype and Uncial Antiqua: run toolchain/tools/get_deps.py")
endif()

# The font as a C array.
set(LAUNCHER_FONT_C ${CMAKE_CURRENT_BINARY_DIR}/LauncherFont.c)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${LAUNCHER_FONT})
if(NOT EXISTS ${LAUNCHER_FONT_C} OR ${LAUNCHER_FONT} IS_NEWER_THAN ${LAUNCHER_FONT_C})
    file(READ ${LAUNCHER_FONT} LAUNCHER_HEX HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," LAUNCHER_HEX "${LAUNCHER_HEX}")
    file(WRITE ${LAUNCHER_FONT_C} "/* Uncial Antiqua (SIL OFL 1.1), from toolchain/tools/get_deps.py */\n"
         "const unsigned char kLauncherFont[] = {${LAUNCHER_HEX}};\n"
         "const unsigned int kLauncherFontSize = sizeof(kLauncherFont);\n")
endif()

add_executable(OblivionLauncher64 Launcher.cpp GogInstall.cpp ${LAUNCHER_FONT_C})
set_target_properties(OblivionLauncher64 PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_include_directories(OblivionLauncher64 PRIVATE ${LAUNCHER_STB})
target_include_directories(OblivionLauncher64 SYSTEM PRIVATE ${SDL2_INCLUDE_DIRS})
if(TARGET SDL2::SDL2)
    target_link_libraries(OblivionLauncher64 PRIVATE SDL2::SDL2)
else()
    target_link_libraries(OblivionLauncher64 PRIVATE ${SDL2_LIBRARIES})
endif()
if(NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)   # in the main build: beside Oblivion
    set_target_properties(OblivionLauncher64 PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
endif()
find_package(Threads REQUIRED)
target_link_libraries(OblivionLauncher64 PRIVATE Threads::Threads)
if(NOT APPLE)
    if(TES4_STATIC_DEPS)   # as Oblivion64: nothing beyond glibc (toolchain/linux/check-deps.sh)
        target_link_options(OblivionLauncher64 PRIVATE -static-libstdc++ -static-libgcc -Wl,-z,noexecstack)
    endif()
endif()
