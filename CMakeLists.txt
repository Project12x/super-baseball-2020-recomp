cmake_minimum_required(VERSION 3.20)
project(sb2020 LANGUAGES C CXX)

# neogeorecomp, patched for the Neo Geo CD (scripts/setup.sh).
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/neogeorecomp/src/cdbios.c)
    message(FATAL_ERROR "third_party/neogeorecomp is missing or unpatched: run scripts/setup.sh")
endif()
# The window is ours (SDL3, src/window.c); the toolkit's own SDL2 window is
# left out, so the two SDLs never meet in one program.
set(CMAKE_DISABLE_FIND_PACKAGE_SDL2 ON)
add_subdirectory(third_party/neogeorecomp EXCLUDE_FROM_ALL)
find_package(SDL3 3.2 CONFIG REQUIRED)
if(WIN32 AND NOT MSVC)
    # Its crash handler's DbgHelp, which only MSVC takes from its #pragma comment(lib)
    target_link_libraries(neogeorecomp PUBLIC dbghelp)
endif()

# libchdr (BSD-3) reads the player's CHD; its codecs (LZMA, zlib, zstd, FLAC) are bundled.
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/libchdr/CMakeLists.txt)
    message(FATAL_ERROR "third_party/libchdr is missing: run scripts/setup.sh")
endif()
set(CHDR_WANT_TESTS OFF CACHE BOOL "" FORCE)
set(CHDR_WANT_RAW_DATA_SECTOR ON CACHE BOOL "" FORCE)
set(CHDR_WANT_SUBCODE ON CACHE BOOL "" FORCE)
set(INSTALL_STATIC_LIBS OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/libchdr EXCLUDE_FROM_ALL)

# Where the generator gets the program: your disc image (SB2020_DISC: .chd,
# .cue or .iso), or the folder tools/extract_disc.py wrote (SB2020_GAME_DIR).
# With neither, the game builds interpreter-only.
set(SB2020_DISC "" CACHE FILEPATH "Your disc image (.chd, .cue or .iso)")
set(SB2020_GAME_DIR "" CACHE PATH "Folder holding the disc's extracted files")
set(SB2020_FILES 8 CACHE STRING "Number of generated C files")

# Cue sheets with WAV, FLAC, MP3 or Ogg Vorbis music tracks: decoders from scripts/setup.sh
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/audio/stb_vorbis.c)
    message(FATAL_ERROR "third_party/audio is missing: run scripts/setup.sh")
endif()
add_library(sb2020_disclib STATIC src/disc.c src/disc_audio.c)
target_include_directories(sb2020_disclib PUBLIC third_party/neogeorecomp/include)
target_include_directories(sb2020_disclib PRIVATE third_party/audio)
target_link_libraries(sb2020_disclib PUBLIC chdr-static)
if(NOT MSVC)
    target_link_libraries(sb2020_disclib PUBLIC m)     # stb_vorbis
endif()

add_executable(sb2020_disc src/disc_tool.c)
target_link_libraries(sb2020_disc PRIVATE sb2020_disclib)

add_executable(sb2020_recomp src/recomp_main.c)
target_link_libraries(sb2020_recomp PRIVATE m68krecomp_core sb2020_disclib)


# ---- The release: the program players start, and the runtime kit it builds the game with ----
# The game can't be shipped built: its recompiled C comes from the player's disc. So a release
# carries this program (installer/), the runtime as static libraries with the headers the
# generated C needs (the kit), and a toolchain (packaging/); the program builds the game on the
# player's PC. docs/release.md has the whole of it.
set(GAME_SOURCES src/main.c src/window.c src/input.c src/menu.c src/settings.c src/log_file.c
    src/render.c src/render_check.c src/motion.c src/explore.c src/radar.c src/radar_logic.c
    src/achievements.c src/ach_logic.c src/launcher.c src/season.c
    mods/coverage.c mods/coverage_logic.c mods/throws.c mods/throws_logic.c
    mods/switcher.c mods/switcher_logic.c
    mods/camera.c mods/camera_logic.c mods/groundrule.c mods/groundrule_logic.c
    mods/scoreboard.c mods/scoreboard_logic.c mods/matchup.c mods/matchup_logic.c
    mods/lineup.c mods/lineup_logic.c mods/widescreen.c mods/widescreen_logic.c)

# The runtime for the kit: the game's own sources, expecting the generated table at link time
add_library(sb2020_runtime STATIC ${GAME_SOURCES})
target_include_directories(sb2020_runtime PRIVATE src mods)
target_link_libraries(sb2020_runtime PRIVATE neogeorecomp sb2020_disclib SDL3::SDL3)
target_compile_definitions(sb2020_runtime PRIVATE SB2020_RECOMPILED)

if(NOT SB2020_VERSION)
    execute_process(COMMAND git describe --tags --always --dirty WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                    OUTPUT_VARIABLE SB2020_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(NOT SB2020_VERSION)
        set(SB2020_VERSION dev)
    endif()
endif()

# The program players start: checks the disc, keeps it, builds the game (it is the generator
# too), and plays it
add_executable(super-baseball-2020-recomp installer/main.c installer/sys.c installer/sha1.c)
target_link_libraries(super-baseball-2020-recomp PRIVATE m68krecomp_core sb2020_disclib)
target_compile_definitions(super-baseball-2020-recomp PRIVATE SB2020_VERSION="${SB2020_VERSION}")
if(WIN32)
    enable_language(RC)
    target_sources(super-baseball-2020-recomp PRIVATE src/windows/app.rc)
    # A window program: no console window unless it's started from one or builds (installer/sys.c)
    target_link_options(super-baseball-2020-recomp PRIVATE -mwindows -static)
endif()

# The kit:  cmake --install <build> --component kit --prefix <bundle>/kit
#   lib/            the runtime and every library it links, static
#   include/        neogeorecomp's headers, which the generated C includes
#   share/sb2020/   compile.args and link.args (one argument a line: @KIT@ the kit's folder,
#                   @GEN@ the generated C's), version.txt
# SDL3: a static one (the release's build container, scripts/windows_deps.sh) goes in the kit;
# a shared one (a development machine) is linked where it is.
set(kit_libs sb2020_runtime sb2020_disclib neogeorecomp musashi z80core ymfm chdr-static
    chdr-lzma miniz zstd)
# In a group: musashi and neogeorecomp call each other, which GNU ld needs told (lld doesn't)
set(kit_link -Wl,--start-group)
foreach(lib IN LISTS kit_libs)
    if(NOT TARGET ${lib})
        message(FATAL_ERROR "the kit's library ${lib} isn't a target here")
    endif()
    install(FILES $<TARGET_FILE:${lib}> DESTINATION lib COMPONENT kit EXCLUDE_FROM_ALL)
    list(APPEND kit_link "@KIT@/lib/$<TARGET_FILE_NAME:${lib}>")
endforeach()
list(APPEND kit_link -Wl,--end-group)
if(TARGET SDL3::SDL3-shared)
    list(APPEND kit_link $<TARGET_LINKER_FILE:SDL3::SDL3-shared>)
    set(kit_static_runtime OFF)        # a development machine's: its own C++ runtime, shared
else()
    install(FILES $<TARGET_FILE:SDL3::SDL3-static> DESTINATION lib COMPONENT kit EXCLUDE_FROM_ALL)
    list(APPEND kit_link "@KIT@/lib/$<TARGET_FILE_NAME:SDL3::SDL3-static>")
    set(kit_static_runtime ON)
endif()
if(WIN32)
    # The manifest (src/windows/app.manifest) as an object, and what static SDL3 needs from Windows
    set(kit_res ${CMAKE_BINARY_DIR}/kit-res/sb2020-res.o)
    add_custom_command(OUTPUT ${kit_res}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/kit-res
        COMMAND ${CMAKE_RC_COMPILER} -O coff -I ${CMAKE_SOURCE_DIR}/src/windows -i ${CMAKE_SOURCE_DIR}/src/windows/app.rc
                -o ${kit_res}
        DEPENDS src/windows/app.rc src/windows/app.manifest
        COMMENT "the game's manifest for the kit")
    install(FILES ${kit_res} DESTINATION lib COMPONENT kit EXCLUDE_FROM_ALL)
    list(APPEND kit_link "@KIT@/lib/sb2020-res.o" -static -mwindows -ldbghelp -lm -lkernel32 -luser32 -lgdi32 -lwinmm
         -limm32 -lole32 -loleaut32 -lversion -luuid -ladvapi32 -lsetupapi -lshell32 -ldinput8)
else()
    if(kit_static_runtime)
        list(APPEND kit_link -static-libstdc++ -static-libgcc)
    endif()
    list(APPEND kit_link -pthread -lm -ldl)
endif()
set(kit_compile -O2 -w "-I@KIT@/include" "-I@GEN@")
foreach(step compile link)
    list(JOIN kit_${step} "\n" text)
    # LF on every host: the program reads one argument a line
    file(GENERATE OUTPUT ${CMAKE_BINARY_DIR}/kit-args/${step}.args CONTENT "${text}\n" NEWLINE_STYLE UNIX)
    install(FILES ${CMAKE_BINARY_DIR}/kit-args/${step}.args DESTINATION share/sb2020 COMPONENT kit EXCLUDE_FROM_ALL)
endforeach()
file(GENERATE OUTPUT ${CMAKE_BINARY_DIR}/kit-args/version.txt CONTENT "${SB2020_VERSION}\n" NEWLINE_STYLE UNIX)
install(FILES ${CMAKE_BINARY_DIR}/kit-args/version.txt DESTINATION share/sb2020 COMPONENT kit EXCLUDE_FROM_ALL)
install(DIRECTORY third_party/neogeorecomp/include/neogeorecomp DESTINATION include COMPONENT kit EXCLUDE_FROM_ALL)
# Everything the kit holds, built: ninja sb2020_kit
add_custom_target(sb2020_kit ALL DEPENDS ${kit_res})
add_dependencies(sb2020_kit ${kit_libs})
# A bundle in the build tree (build/bundle/kit), so build/super-baseball-2020-recomp can build the
# game with the system's clang:  ninja dev_bundle
add_custom_target(dev_bundle
    COMMAND ${CMAKE_COMMAND} --install ${CMAKE_BINARY_DIR} --component kit --prefix ${CMAKE_BINARY_DIR}/bundle/kit
    DEPENDS sb2020_kit super-baseball-2020-recomp
    COMMENT "the kit in build/bundle")

# The game, built here from SB2020_DISC (or interpreter-only)
add_executable(sb2020 ${GAME_SOURCES})
target_include_directories(sb2020 PRIVATE src mods)
target_link_libraries(sb2020 PRIVATE neogeorecomp sb2020_disclib SDL3::SDL3)
if(WIN32)
    target_sources(sb2020 PRIVATE src/windows/app.rc)
endif()

# The achievements' rules and the launcher channel's lines, without the game: ctest
enable_testing()
add_executable(sb2020_ach_test tests/ach_test.c src/ach_logic.c src/launcher.c)
target_include_directories(sb2020_ach_test PRIVATE src)
add_test(NAME achievements COMMAND sb2020_ach_test)
add_executable(sb2020_coverage_test tests/coverage_test.c mods/coverage_logic.c)
target_include_directories(sb2020_coverage_test PRIVATE mods)
add_test(NAME coverage COMMAND sb2020_coverage_test)
add_executable(sb2020_deflicker_test tests/deflicker_test.c src/render.c mods/widescreen_logic.c)
target_include_directories(sb2020_deflicker_test PRIVATE src mods third_party/neogeorecomp/include)
target_link_libraries(sb2020_deflicker_test PRIVATE SDL3::SDL3)
add_test(NAME deflicker COMMAND sb2020_deflicker_test)
add_executable(sb2020_throws_test tests/throws_test.c mods/throws_logic.c)
target_include_directories(sb2020_throws_test PRIVATE mods)
add_test(NAME throws COMMAND sb2020_throws_test)
add_executable(sb2020_switcher_test tests/switcher_test.c mods/switcher_logic.c)
target_include_directories(sb2020_switcher_test PRIVATE mods)
add_test(NAME switcher COMMAND sb2020_switcher_test)
add_executable(sb2020_radar_test tests/radar_test.c src/radar_logic.c)
target_include_directories(sb2020_radar_test PRIVATE src)
if(NOT MSVC)
    target_link_libraries(sb2020_radar_test PRIVATE m)
endif()
add_test(NAME radar COMMAND sb2020_radar_test)
add_executable(sb2020_camera_test tests/camera_test.c mods/camera_logic.c)
target_include_directories(sb2020_camera_test PRIVATE mods)
add_test(NAME camera COMMAND sb2020_camera_test)
add_executable(sb2020_groundrule_test tests/groundrule_test.c mods/groundrule_logic.c)
target_include_directories(sb2020_groundrule_test PRIVATE mods)
add_test(NAME groundrule COMMAND sb2020_groundrule_test)
add_executable(sb2020_scoreboard_test tests/scoreboard_test.c mods/scoreboard_logic.c)
target_include_directories(sb2020_scoreboard_test PRIVATE mods)
add_test(NAME scoreboard COMMAND sb2020_scoreboard_test)
add_executable(sb2020_matchup_test tests/matchup_test.c mods/matchup_logic.c)
target_include_directories(sb2020_matchup_test PRIVATE mods)
add_test(NAME matchup COMMAND sb2020_matchup_test)
add_executable(sb2020_lineup_test tests/lineup_test.c mods/lineup_logic.c)
target_include_directories(sb2020_lineup_test PRIVATE mods)
add_test(NAME lineup COMMAND sb2020_lineup_test)
add_executable(sb2020_widescreen_test tests/widescreen_test.c mods/widescreen_logic.c)
target_include_directories(sb2020_widescreen_test PRIVATE mods)
add_test(NAME widescreen COMMAND sb2020_widescreen_test)

if(SB2020_DISC OR SB2020_GAME_DIR)
    if(SB2020_DISC)
        get_filename_component(source ${SB2020_DISC} ABSOLUTE BASE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
        if(NOT EXISTS ${source})
            message(FATAL_ERROR "SB2020_DISC: ${source} does not exist")
        endif()
        set(source_args --disc ${source})
        set(source_deps ${source})
    else()
        get_filename_component(source ${SB2020_GAME_DIR} ABSOLUTE BASE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
        if(NOT EXISTS ${source}/IPL.TXT)
            message(FATAL_ERROR "${source} has no IPL.TXT: run tools/extract_disc.py first")
        endif()
        set(source_args --game-path ${source})
        set(source_deps ${source}/IPL.TXT ${source}/030_P1.PRG)
    endif()
    set(gen ${CMAKE_CURRENT_BINARY_DIR}/generated)
    file(MAKE_DIRECTORY ${gen})
    # Extra entry points from profile runs (--dump-misses), if any: gitignored.
    file(GLOB entry_files ${CMAKE_CURRENT_SOURCE_DIR}/entries*.txt)
    set(entry_args "")
    foreach(f ${entry_files})
        list(APPEND entry_args --entries ${f})
    endforeach()
    set(gen_sources ${gen}/recomp_table.c)
    math(EXPR last "${SB2020_FILES} - 1")
    foreach(i RANGE ${last})
        if(i LESS 10)
            list(APPEND gen_sources ${gen}/recomp_0${i}.c)
        else()
            list(APPEND gen_sources ${gen}/recomp_${i}.c)
        endif()
    endforeach()
    add_custom_command(
        OUTPUT ${gen_sources} ${gen}/recomp_common.h
        COMMAND sb2020_recomp ${source_args} --out ${gen} --files ${SB2020_FILES} ${entry_args}
        DEPENDS sb2020_recomp ${source_deps} ${entry_files}
        COMMENT "Recompiling the program"
        VERBATIM)
    target_sources(sb2020 PRIVATE ${gen_sources})
    target_include_directories(sb2020 PRIVATE ${gen})
    target_compile_definitions(sb2020 PRIVATE SB2020_RECOMPILED)
    if(NOT MSVC)
        set_source_files_properties(${gen_sources} PROPERTIES COMPILE_OPTIONS "-w")
    endif()
else()
    message(STATUS "sb2020: no SB2020_DISC or SB2020_GAME_DIR, building interpreter-only")
endif()

if(MSVC)
    target_compile_definitions(sb2020 PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_definitions(sb2020_ach_test PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_definitions(sb2020_disclib PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_definitions(sb2020_disc PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_definitions(sb2020_runtime PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_definitions(super-baseball-2020-recomp PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(sb2020 PRIVATE -Wall -Wextra)
    target_compile_options(sb2020_ach_test PRIVATE -Wall -Wextra)
    target_compile_options(sb2020_disclib PRIVATE -Wall -Wextra)
    target_compile_options(sb2020_disc PRIVATE -Wall -Wextra)
    target_compile_options(sb2020_runtime PRIVATE -Wall -Wextra)
    target_compile_options(super-baseball-2020-recomp PRIVATE -Wall -Wextra $<$<C_COMPILER_ID:GNU>:-Wno-format-truncation>)
endif()
