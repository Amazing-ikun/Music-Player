cmake_minimum_required(VERSION 3.16)
# 版本号唯一来源: 升级版本只改这里的 VERSION
project(MusicPlayer VERSION 2.2.0)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ============================================
# BASS Audio Library Configuration
# ============================================
# Download BASS v2.4 from: https://www.un4seen.com/bass.html
# Extract the ZIP and place contents in project's "bass" directory:
#
#   ${PROJECT_SOURCE_DIR}/bass/include/bass.h
#   ${PROJECT_SOURCE_DIR}/bass/lib/x64/bass.lib
#   ${PROJECT_SOURCE_DIR}/bass/lib/x64/bass.dll
#
# Alternatively, set BASS_DIR to point to your BASS installation:
#   cmake -DBASS_DIR="C:/path/to/bass" ..
# ============================================

if (NOT DEFINED BASS_DIR)
    set(BASS_DIR "${PROJECT_SOURCE_DIR}/bass")
endif()

if (CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(BASS_LIB_DIR "${BASS_DIR}/lib/x64")
else()
    set(BASS_LIB_DIR "${BASS_DIR}/lib/x86")
endif()

# BASS 是专有软件, 不在本仓库中分发; 缺失时给出明确指引, 而不是让编译到一半才报错
if (NOT EXISTS "${BASS_DIR}/include/bass.h" OR NOT EXISTS "${BASS_LIB_DIR}/bass.lib")
    message(FATAL_ERROR
        "未找到 BASS 音频库 (需要 ${BASS_DIR}/include/bass.h 与 ${BASS_LIB_DIR}/bass.lib)。\n"
        "BASS 是 Un4seen Developments 的专有软件, 本项目不包含它, 请自行下载:\n"
        "    https://www.un4seen.com/bass.html   (BASS / BASS_FX / BASSFLAC)\n"
        "然后按 README.md 的说明放到 ${PROJECT_SOURCE_DIR}/bass,\n"
        "或在配置时用 -DBASS_DIR=<你的目录> 指定。")
endif()

include_directories("${BASS_DIR}/include")
link_directories("${BASS_LIB_DIR}")

# Sources
set(SOURCES
    main.cpp
    AudioEngine.h
    AudioEngine.cpp
    PlaylistManager.h
    PlaylistManager.cpp
    ListeningHistory.h
    ListeningHistory.cpp
    LyricParser.h
    LyricParser.cpp
    LyricWindow.h
    LyricWindow.cpp
    LyricsController.h
    LyricsController.cpp
    DurationCache.h
    DurationCache.cpp
    DurationScanService.h
    DurationScanService.cpp
    Settings.h
    Settings.cpp
    TrayIcon.h
    TrayIcon.cpp
    TrayController.h
    TrayController.cpp
    Dialogs.h
    StatsDialog.cpp
    Hotkey.h
    Hotkey.cpp
    TextFile.h
    TextFile.cpp
    Logger.h
    Logger.cpp
    PathUtil.h
    PathUtil.cpp
    AppInfo.h
    AppInfo.cpp
    StateStore.h
    StateStore.cpp
    PlaybackController.h
    PlaybackController.cpp
    PlayMode.h
    PlaylistView.h
    PlaylistView.cpp
    MetadataParser.h
    MetadataParser.cpp
    LoudnessCache.h
    LoudnessCache.cpp
    LoudnessAnalyzer.h
    LoudnessAnalyzer.cpp
    DialogHost.h
    DialogHost.cpp
    SpeedDialog.cpp
    LyricsSettingsDialog.cpp
    AboutDialog.cpp
    HotkeyDialog.cpp
    TimeFormat.h
    TimeFormat.cpp
    app.rc
)

# 单一版本源: Version.h.in → <build>/Version.h, 供 app.rc 与 AppInfo.cpp 共用
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/Version.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/Version.h"
    @ONLY)

add_executable(MusicPlayer WIN32 ${SOURCES} icon.ico)
target_include_directories(MusicPlayer PRIVATE ${CMAKE_CURRENT_BINARY_DIR})

# Ensure resource recompilation when icon changes
set_source_files_properties(app.rc PROPERTIES OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/icon.ico;${CMAKE_CURRENT_BINARY_DIR}/Version.h")

# MSVC: UTF-8 source encoding (supports Chinese chars in string literals)
if (MSVC)
    target_compile_options(MusicPlayer PRIVATE /utf-8)
endif()

# MinGW 发布相关
if (MINGW)
    # app.rc 里的版本信息含中文, 指定输入代码页为 UTF-8 以免乱码
    set(CMAKE_RC_FLAGS "${CMAKE_RC_FLAGS} --codepage=65001")
    # 静态链接 gcc 运行库, 把运行时依赖从 3 个 DLL 减到 1 个。
    # 不用整体 -static: ld 会拒绝 bass/bass_fx 的导入库(.lib 只有 DLL 导入库版本),
    # 且会引入 __intrinsic_setjmpex / __ms_vsnprintf 等静态运行库符号冲突。
    # 静态 libstdc++ 仍会引用 winpthread, 故 libwinpthread-1.dll 需随包分发。
    target_link_options(MusicPlayer PRIVATE -static-libgcc -static-libstdc++)

    get_filename_component(MINGW_BIN_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
    set(MINGW_RUNTIME_DLL "${MINGW_BIN_DIR}/libwinpthread-1.dll")

    add_custom_command(TARGET MusicPlayer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${MINGW_RUNTIME_DLL}"
        "$<TARGET_FILE_DIR:MusicPlayer>"
        COMMENT "Copying libwinpthread-1.dll to output directory..."
    )
endif()

# Release: 去掉符号表以精简体积
target_link_options(MusicPlayer PRIVATE $<$<CONFIG:Release>:-s>)

# Link Libraries
target_link_libraries(MusicPlayer
    bass.lib
    bass_fx.lib
    winmm.lib
    comctl32.lib
    ole32.lib
    shell32.lib
    user32.lib
    gdi32.lib
    gdiplus.lib
    oleaut32.lib
)

# Copy BASS DLLs to output directory
add_custom_command(TARGET MusicPlayer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${BASS_LIB_DIR}/bass.dll"
    "$<TARGET_FILE_DIR:MusicPlayer>"
    COMMENT "Copying bass.dll to output directory..."
)
add_custom_command(TARGET MusicPlayer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${BASS_LIB_DIR}/bass_fx.dll"
    "$<TARGET_FILE_DIR:MusicPlayer>"
    COMMENT "Copying bass_fx.dll to output directory..."
)
add_custom_command(TARGET MusicPlayer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${BASS_LIB_DIR}/bassflac.dll"
    "$<TARGET_FILE_DIR:MusicPlayer>"
    COMMENT "Copying bassflac.dll to output directory..."
)

# ============================================
# Unit tests (不依赖 HWND / BASS 的纯逻辑)
# ============================================
option(MUSICPLAYER_BUILD_TESTS "Build MusicPlayer unit tests" ON)
if (MUSICPLAYER_BUILD_TESTS)
    enable_testing()
    add_executable(MusicPlayerTests
        tests/test_main.cpp
        Settings.cpp
        Hotkey.cpp
        PlaylistManager.cpp
        ListeningHistory.cpp
        TextFile.cpp
        PathUtil.cpp
        AppInfo.cpp
        StateStore.cpp
        AudioEngine.cpp
        PlaybackController.cpp
        MetadataParser.cpp
        LoudnessCache.cpp
        LoudnessAnalyzer.cpp
        Logger.cpp
        TimeFormat.cpp
        TrayIcon.cpp
        TrayController.cpp
        DurationCache.cpp
        DurationScanService.cpp
    )
    target_include_directories(MusicPlayerTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_BINARY_DIR})
    target_link_libraries(MusicPlayerTests PRIVATE
        winmm comctl32 ole32 shell32 user32 gdi32 gdiplus oleaut32)
    if (MINGW)
        target_link_options(MusicPlayerTests PRIVATE -static-libgcc -static-libstdc++)
    endif()
    add_test(NAME MusicPlayerTests COMMAND MusicPlayerTests)
endif()

# ============================================
# 发布暂存 (供 Inno Setup 打包)
# ============================================
# 用法: cmake --install <build-dir> --prefix dist
# 只装 exe 与 BASS 运行时 DLL; Data\ 状态文件与 .error.log 是运行时产物, 绝不打包
# 只装 exe 与 MinGW 运行库; BASS 的 DLL 不在本项目中分发, 由用户自行放置 (见 README.md)
install(TARGETS MusicPlayer RUNTIME DESTINATION .)
if (MINGW)
    install(FILES "${MINGW_RUNTIME_DLL}" DESTINATION .)
endif()
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/README.md" DESTINATION .)
# 许可证与第三方归属: Apache-2.0 第 4 条要求向接收者随附一份许可文本
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
    "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE-Apache-2.0.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE-BSD-3-Clause.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/NOTICE"
    "${CMAKE_CURRENT_SOURCE_DIR}/BASS-LICENSE.txt"
    DESTINATION licenses)
