cmake_minimum_required(VERSION 3.20)
project(MiniShell C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

# Everything both shells share: the platform layer, the UI components, the
# engine adapters, the store and the host services. main.c (the full shell) and
# app_main.c (the lite shell) are the only two entries.
set(SHELL_CORE_SOURCES
    src/platform_win32.c
    src/mb_view.c
    src/agb_log.c
    src/build_info.c
    src/crash_page.c
    src/crash_report.c
    src/shot_png.c
    src/shell_store.c
    src/shell_api.c
    src/shell_pages.c
    src/shell_downloads.c
    3rdparty/sqlite/sqlite3.c
    src/shell_ops.c
    src/ui_chrome.c
    src/ui_inspect.c
    src/ui_menu.c
    src/ui_dialog.c
    src/ui_tabsearch.c
    src/ui_theme.c
    src/ui_toolbar.c
    src/ui_findbar.c
    src/ui_statusbar.c
    src/ui_tabstrip.c
    src/ui_windowctrl.c
    src/ui_textedit.c
    src/view_backend.c
    src/backend_scan.c
    src/view_ops.c
    src/view_dispatch.c
    src/ui_shortcut.c
    src/ui_input.c
    src/ui_ring.c
    src/ui_focus.c
    src/ui_surface.c
    src/ui_anim.c
    src/ui_paint.c
    src/ui_paint_gdiplus.c
    src/ui_widgets.c
    src/ui_favicon.c)

add_library(shellcore STATIC ${SHELL_CORE_SOURCES})

target_compile_definitions(shellcore PUBLIC
    _CRT_SECURE_NO_WARNINGS
    _CRT_NONSTDC_NO_DEPRECATE
    ENABLE_MB=1)

# shell_version.h is generated at build time (tag or short commit, +dirty) and
# must exist before build_info.c compiles; the generated dir comes first so it
# wins over any stale copy.
set(SHELL_VERSION_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/shell_version.h")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_include_directories(shellcore PUBLIC
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    3rdparty/sqlite
    src)

add_custom_command(TARGET shellcore PRE_BUILD
    COMMAND pwsh -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen-shell-version.ps1"
            -OutFile "${SHELL_VERSION_HEADER}"
            -RepoRoot "${CMAKE_CURRENT_SOURCE_DIR}"
    COMMENT "Generating shell_version.h (git tag/short hash, +dirty)")

target_compile_options(shellcore PRIVATE "$<$<CONFIG:Release>:/Zi>")

set(SHELL_LINK_LIBS
    "${CMAKE_CURRENT_SOURCE_DIR}/lib/mb132_x64.lib"
    gdiplus
    dwmapi
    shlwapi
    ole32
    oleaut32
    uuid
    windowscodecs
    comctl32
    user32
    gdi32
    shell32
    winhttp
    imm32
    advapi32
    version
    dbghelp)

# --- the full shell (unchanged) --------------------------------------------
add_executable(minishell WIN32 app.rc src/main.c)

target_link_libraries(minishell PRIVATE shellcore ${SHELL_LINK_LIBS})

# Crash reports name frames as exe+0xRRRR; the map turns those into functions.
# /Zi + /DEBUG also produce minishell.pdb next to the exe, which the crash
# handler loads through DbgHelp so the report shows function names and lines.
target_compile_options(minishell PRIVATE "$<$<CONFIG:Release>:/Zi>")
target_link_options(minishell PRIVATE
    "$<$<CONFIG:Release>:/DEBUG>"
    "/MAP:${CMAKE_CURRENT_BINARY_DIR}/minishell.map")

# --- the lite shell (mechanism demo, no probe / --ui-shot) ------------------
add_executable(minishell2 WIN32
    src/app_main.c
    src/app_tabs.c)

target_link_libraries(minishell2 PRIVATE shellcore ${SHELL_LINK_LIBS})
target_compile_options(minishell2 PRIVATE "$<$<CONFIG:Release>:/Zi>")
target_link_options(minishell2 PRIVATE "$<$<CONFIG:Release>:/DEBUG>")

# ---------------------------------------------------------------------------
# nullengine.dll: NullEngineOps as a backend DLL, the same decoupling the engine
# has. It exports agave_view_ops(); the shell loads it from its own directory
# when the backend is "null" (view_backend.h / view_ops.c). It owns its
# framebuffer and may use the platform freely - the shell only sees the table.
# ---------------------------------------------------------------------------
add_library(nullengine SHARED src/null_view.c)

target_compile_definitions(nullengine PRIVATE
    _CRT_SECURE_NO_WARNINGS
    _CRT_NONSTDC_NO_DEPRECATE
    AGW_BUILD_BACKEND=1)

set_target_properties(nullengine PROPERTIES
    OUTPUT_NAME "nullengine"
    PREFIX "")

target_include_directories(nullengine PRIVATE src)

target_link_libraries(nullengine PRIVATE user32 gdi32)

# Next to minishell.exe: the loader resolves it from the exe directory, so the
# working directory the tests use does not matter. minishell2.exe shares the
# directory.
add_dependencies(minishell nullengine)
add_dependencies(minishell2 nullengine)
add_custom_command(TARGET nullengine POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:nullengine>"
            "$<TARGET_FILE_DIR:minishell>/$<TARGET_FILE_NAME:nullengine>"
    COMMENT "Copying nullengine.dll next to minishell.exe")

# Runtime payload: the DLL and the optional bundled fonts live next to the exe.
add_custom_command(TARGET minishell POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/../mb132_x64.dll"
            "$<TARGET_FILE_DIR:minishell>/mb132_x64.dll"
    COMMENT "Copying mb132_x64.dll next to minishell.exe")

add_custom_command(TARGET minishell2 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/../mb132_x64.dll"
            "$<TARGET_FILE_DIR:minishell2>/mb132_x64.dll"
    COMMENT "Copying mb132_x64.dll next to minishell2.exe")

# assets/inspect.js is compiled into the exe by app.rc (RCDATA 201), so no
# runtime copy is needed. A file with that name next to the exe still overrides
# it while editing the script.

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/fonts")
    add_custom_command(TARGET minishell POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/fonts"
                "$<TARGET_FILE_DIR:minishell>/fonts"
        COMMENT "Copying bundled fonts")
    add_custom_command(TARGET minishell2 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/fonts"
                "$<TARGET_FILE_DIR:minishell2>/fonts"
        COMMENT "Copying bundled fonts")
endif()
