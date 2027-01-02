cmake_minimum_required(VERSION 3.16)
# 版本号唯一来源: 正式版清空 MUSICPLAYER_PRERELEASE，预发布版同时更新后缀
project(MusicPlayer VERSION 3.1.0 LANGUAGES C CXX)

set(MUSICPLAYER_PRERELEASE "")
option(MUSICPLAYER_DIAGNOSTICS "Allow local performance diagnostics and experiment markers" OFF)
if(MUSICPLAYER_DIAGNOSTICS)
    add_compile_definitions(MUSICPLAYER_DIAGNOSTICS=1)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ============================================
# 第三方音频依赖 (离线随仓库分发, 均为宽松许可证)
#  - miniaudio v0.11.26 (MIT-0 / Public Domain): WAV/FLAC/MP3 解码与 WASAPI 输出
#  - Signalsmith Stretch 1.4.0 + Signalsmith Linear 0.6.6 (MIT): 变速不变调
# ============================================
add_library(miniaudio STATIC
    third_party/miniaudio/miniaudio.c
)
target_include_directories(miniaudio PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniaudio
)
if (MSVC)
    target_compile_options(miniaudio PRIVATE /utf-8)
endif()

# 模块目录同时作为头文件搜索路径, 源文件之间继续使用裸文件名 include
set(MUSICPLAYER_INCLUDE_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app
    ${CMAKE_CURRENT_SOURCE_DIR}/src/audio
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/signalsmith-stretch
    ${CMAKE_CURRENT_SOURCE_DIR}/src/playback
    ${CMAKE_CURRENT_SOURCE_DIR}/src/playlist
    ${CMAKE_CURRENT_SOURCE_DIR}/src/lyrics
    ${CMAKE_CURRENT_SOURCE_DIR}/src/settings
    ${CMAKE_CURRENT_SOURCE_DIR}/src/infra
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ui
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/dialogs
)

# Sources
set(SOURCES
    src/main.cpp
    src/audio/AudioFormats.h
    src/playlist/SongImport.h

    src/app/AppInfo.h
    src/app/AppInfo.cpp
    src/app/Resource.h
    src/app/app.rc

    src/audio/AudioEngine.h
    src/audio/AudioEngine.cpp
    src/audio/Decoder.cpp
    src/audio/AudioResampler.h
    src/audio/AudioResampler.cpp
    src/audio/MetadataParser.h
    src/audio/MetadataParser.cpp
    src/ui/EmbeddedCover.cpp
    src/ui/ArtworkLoader.cpp
    src/audio/LoudnessCache.h
    src/audio/LoudnessCache.cpp
    src/audio/LoudnessAnalyzer.h
    src/audio/LoudnessAnalyzer.cpp

    src/playback/PlaybackController.h
    src/playback/SleepTimer.h
    src/playlist/StatusBadges.h
    src/playlist/PlaylistOrder.h
    src/ui/SleepMenu.h
    src/playback/PlaybackController.cpp
    src/playback/ShuffleRounds.cpp
    src/playback/PlayMode.h
    src/playback/ListeningHistory.h
    src/playback/ListeningHistory.cpp
    src/playback/AnnualReport.cpp

    src/playlist/PlaylistManager.h
    src/playlist/PlaylistManager.cpp
    src/playlist/UserPlaylistStore.cpp
    src/playlist/PlaylistView.h
    src/playlist/PlaylistView.cpp
    src/ui/PlaylistSidebar.cpp
    src/ui/UiDpi.h
    src/ui/LyricLayout.h
    src/ui/NowPlayingView.h
    src/ui/NowPlayingView.cpp
    src/ui/Theme.h
    src/ui/Theme.cpp
    src/ui/WallpaperEffects.h
    src/ui/Wallpaper.h
    src/ui/Wallpaper.cpp
    src/ui/WallpaperCrop.h
    src/ui/WallpaperCrop.cpp
    src/playlist/DurationCache.h
    src/playlist/DurationCache.cpp
    src/playlist/DurationScanService.h
    src/playlist/DurationScanService.cpp

    src/lyrics/LyricParser.h
    src/lyrics/LyricParser.cpp
    src/lyrics/LyricWindow.h
    src/lyrics/LyricWindow.cpp
    src/lyrics/LyricsController.h
    src/lyrics/LyricsController.cpp
    src/lyrics/LyricMatch.cpp
    src/ui/dialogs/LyricMatchDialog.cpp

    src/settings/Settings.h
    src/settings/Settings.cpp
    src/settings/StateStore.h
    src/settings/StateStore.cpp
    src/settings/Hotkey.h
    src/settings/Hotkey.cpp

    src/infra/Logger.h
    src/infra/RecordTiming.h
    src/infra/Logger.cpp
    src/infra/PathUtil.h
    src/infra/PathUtil.cpp
    src/infra/TimeFormat.h
    src/infra/TimeFormat.cpp
    src/infra/TextFile.h
    src/infra/TextFile.cpp

    src/ui/TrayIcon.h
    src/ui/TrayIcon.cpp
    src/ui/TrayController.h
    src/ui/TrayController.cpp

    src/ui/dialogs/Dialogs.h
    src/ui/dialogs/DialogHost.h
    src/ui/dialogs/DialogHost.cpp
    src/ui/dialogs/DialogUi.h
    src/ui/dialogs/DialogUi.cpp
    src/ui/dialogs/SpeedDialog.cpp
    src/ui/dialogs/LyricsSettingsDialog.cpp
    src/ui/dialogs/AboutDialog.cpp
    src/ui/dialogs/SettingsWindow.cpp
    src/ui/dialogs/StatsDialog.cpp
    src/ui/dialogs/AnnualReportDialog.cpp
    src/ui/dialogs/HotkeyDialog.cpp
    src/ui/dialogs/PersonalizationDialog.cpp
    src/ui/dialogs/WallpaperAdjustDialog.h
    src/ui/dialogs/WallpaperAdjustDialog.cpp
)

# 单一版本源: Version.h.in → <build>/Version.h, 供 app.rc 与 AppInfo.cpp 共用
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/Version.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/Version.h"
    @ONLY)

add_executable(MusicPlayer WIN32 ${SOURCES} src/app/icon.ico)
target_include_directories(MusicPlayer PRIVATE
    ${MUSICPLAYER_INCLUDE_DIRS}
    ${CMAKE_CURRENT_BINARY_DIR})

# Ensure resource recompilation when icon/version changes
set_source_files_properties(src/app/app.rc PROPERTIES OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/app.manifest;${CMAKE_CURRENT_SOURCE_DIR}/src/app/icon.ico;${CMAKE_CURRENT_BINARY_DIR}/Version.h")

# MSVC: UTF-8 source encoding (supports Chinese chars in string literals)
if (MSVC)
    target_compile_options(MusicPlayer PRIVATE /utf-8)
endif()

# MinGW 发布相关
if (MINGW)
    # app.rc 里的版本信息含中文, 指定输入代码页为 UTF-8 以免乱码
    set(CMAKE_RC_FLAGS "${CMAKE_RC_FLAGS} --codepage=65001")
    # 静态链接 gcc 运行库, 把运行时依赖从 3 个 DLL 减到 1 个。
    # 避免整体 -static 引入静态运行库符号冲突。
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
    miniaudio
    mfuuid uuid
    psapi.lib
    winmm.lib
    comctl32.lib
    ole32.lib
    shell32.lib
    user32.lib
    gdi32.lib
    gdiplus.lib
    msimg32.lib
    windowscodecs.lib
    oleaut32.lib
)

# ============================================
# Unit tests (不依赖 HWND 的纯逻辑 + 离线音频渲染)
# ============================================
option(MUSICPLAYER_BUILD_TESTS "Build MusicPlayer unit tests" ON)
if (MUSICPLAYER_BUILD_TESTS)
    enable_testing()
    add_executable(MusicPlayerTests
        tests/test_main.cpp
        src/lyrics/LyricMatch.cpp
        src/lyrics/LyricParser.cpp
        src/settings/Settings.cpp
        src/settings/Hotkey.cpp
        src/settings/StateStore.cpp
        src/playlist/PlaylistManager.cpp
        src/playlist/UserPlaylistStore.cpp
        src/playlist/DurationCache.cpp
        src/playlist/DurationScanService.cpp
        src/playback/ListeningHistory.cpp
        src/playback/AnnualReport.cpp
        src/playback/PlaybackController.cpp
        src/playback/ShuffleRounds.cpp
        src/audio/AudioEngine.cpp
        src/audio/Decoder.cpp
        src/audio/AudioResampler.cpp
        src/audio/MetadataParser.cpp
        src/ui/EmbeddedCover.cpp
        src/ui/ArtworkLoader.cpp
        src/audio/LoudnessCache.cpp
        src/audio/LoudnessAnalyzer.cpp
        src/infra/TextFile.cpp
        src/infra/PathUtil.cpp
        src/infra/Logger.cpp
        src/infra/TimeFormat.cpp
        src/app/AppInfo.cpp
        src/ui/TrayIcon.cpp
        src/ui/TrayController.cpp
        src/ui/Theme.cpp
        src/ui/WallpaperCrop.cpp
    )
    target_include_directories(MusicPlayerTests PRIVATE
        ${MUSICPLAYER_INCLUDE_DIRS}
        ${CMAKE_CURRENT_BINARY_DIR})
    target_compile_definitions(MusicPlayerTests PRIVATE
        MUSICPLAYER_TEST_HOOKS
        MUSICPLAYER_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
    target_link_libraries(MusicPlayerTests PRIVATE
        miniaudio mfuuid uuid windowscodecs psapi winmm comctl32 ole32 shell32 user32 gdi32 gdiplus msimg32 oleaut32)
    if (MINGW)
        target_link_options(MusicPlayerTests PRIVATE -static-libgcc -static-libstdc++)
    endif()
    add_test(NAME MusicPlayerTests COMMAND MusicPlayerTests)
endif()

# ============================================
# 发布暂存 (供 Inno Setup 打包)
# ============================================
# 用法: cmake --install <build-dir> --prefix dist
# 只装 exe 与 MinGW 运行库; 音频实现已静态编入 exe, 无额外音频 DLL。
# Data\ 状态文件与 .error.log 是运行时产物, 绝不打包。
install(TARGETS MusicPlayer RUNTIME DESTINATION .)
if (MINGW)
    install(FILES "${MINGW_RUNTIME_DLL}" DESTINATION .)
endif()
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/README.md" DESTINATION .)
# 随附 GPL 第 3 版全文和第三方组件归属声明
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
    "${CMAKE_CURRENT_SOURCE_DIR}/NOTICE"
    DESTINATION licenses)
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniaudio/LICENSE.txt"
    DESTINATION licenses RENAME miniaudio-LICENSE.txt)
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/signalsmith-stretch/LICENSE.txt"
    DESTINATION licenses RENAME signalsmith-stretch-LICENSE.txt)
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/signalsmith-linear/LICENSE.txt"
    DESTINATION licenses RENAME signalsmith-linear-LICENSE.txt)
