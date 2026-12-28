# MusicPlayer

一个 Windows 本地音乐播放器（Win32 API + C++20）。支持 MP3 / FLAC / WAV，文件夹与个人歌单、
搜索、独立播放队列、播放模式（顺序 / 单曲 / 随机）、倍速、音量平衡、桌面歌词悬浮窗、听歌时长统计等功能。

---

## 一、音频与第三方组件

| 组件 | 版本 | 用途 | 许可 | 源码位置 |
|---|---|---|---|---|
| [miniaudio](https://github.com/mackron/miniaudio) | 0.11.26 | WAV / FLAC / MP3 解码，WASAPI 默认输出设备 | MIT-0 / Public Domain | [`third_party/miniaudio`](third_party/miniaudio) |
| [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) | 1.4.0 | 0.1～10 倍速不变调 | MIT | [`third_party/signalsmith-stretch`](third_party/signalsmith-stretch) |
| [Signalsmith Linear](https://github.com/Signalsmith-Audio/linear) | 0.6.6 | FFT / STFT（Stretch 依赖） | MIT | [`third_party/signalsmith-linear`](third_party/signalsmith-linear) |

- 常速播放走直接解码 → 重采样路径，不启动变速算法；播放设备固定 48 kHz、
  双声道 float32，后台工作线程流式解码并写入约 250 ms 的有界 PCM 环形缓冲。
- 版本号、上游提交、文件校验值与编译说明见 [`third_party/README.md`](third_party/README.md)。
- 历史版本（≤ v2.5.1）曾使用专有 BASS 库（需用户自行放置 DLL）；v2.6.0 起已完全移除，
  不再探测、下载或回退到 BASS。本地遗留的 `bass/`、`bass24/` 等目录可保留，构建与运行均不使用它们。

---

## 二、构建

需要 CMake（≥ 3.16）与支持 C++20 的 C/C++ 编译器（MinGW-w64 或 MSVC）。无需额外 SDK。

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

产物在 `build\MusicPlayer.exe`。第三方音频代码（`third_party/miniaudio/miniaudio.c`）
作为静态库编译一次并链接进主程序。

运行单元测试（含离线音频渲染测试，不依赖真实声卡）：

```bash
ctest --test-dir build --output-on-failure
```

---

## 三、打包安装程序（可选）

1. 先把发布产物暂存到 `dist\`：

   ```bash
   cmake -S . -B cmake-build-release -DCMAKE_BUILD_TYPE=Release
   cmake --build cmake-build-release
   cmake --install cmake-build-release --prefix dist
   ```

   暂存目录包含 exe、MinGW 运行库、README 及 `licenses\`（项目许可以及
   miniaudio / Signalsmith 许可文本）。

2. 用 Inno Setup 编译安装脚本（需自行安装 [Inno Setup](https://jrsoftware.org/isinfo.php)，
   路径按你的实际安装位置调整）：

   ```bash
   "<Inno Setup 安装目录>\ISCC.exe" installer\MusicPlayer.iss
   ```

   安装包输出到 `installer-out\`。版本号由脚本自动从 exe 的 VERSIONINFO 读取，无需手改。

安装包**不需要**额外音频 DLL，也不再提示下载或复制 BASS 组件。

---

## 四、运行时数据

程序把自己的状态文件（设置、音量、快捷键、歌单、播放次数、听歌历史、歌词映射、时长与响度缓存）
统一存在**程序目录下的 `Data\`** 里，后缀为 `.mpdf`。日志为程序目录下的 `.error.log`。
升级或迁移时，把整个程序目录（含 `Data\`）一起带走即可保留全部设置与历史。

### 年度听歌报告

从「统计 → 年度报告」打开，点击年份切换，点击「刷新」获取新的本地快照。刷新不会打断播放，尚未结算的时长可能稍后才会显示。点击日历后用上下键逐日、左右键逐周查看。

- 听歌日平均时长只计算有正时长的日期。连续天数从今天（往年从 12 月 31 日）向前计算，空日、异常日或年度边界中断。年度听歌日占比的分母包含今天，往年为全年自然日数。
- 每次播放累计听到歌曲原时长的 60% 或累计听满 5 分钟算一次有效播放，跳转略过的部分不计。按本地达标日期和文件路径汇总。旧版无日期的累计次数仅在原统计窗口的「全部」排行中合并。
- 新安装从本机首次启用日起记录统计范围。升级时根据已有记录推定两类起点，听歌时长最早从 2026 年 8 月 18 日起纳入。日期保存在 Data\report_coverage.mpdf 中，无法还原每台设备的实际升级日。请与历史文件一起迁移。
- 过渡年份展示可用时段的回顾。时长从年初覆盖时才计算年度占比和最活跃月份，有效播放记录从年初覆盖时才评选年度歌曲。深灰日期未纳入统计，异常时长标红并从年报排除。年度报告不会改写原始听歌记录。

### 本地歌词匹配

- 在「设置 → 歌词设置 → 本地歌词匹配」添加歌词目录，可选择是否包含子目录、自动匹配以及忽略音质和双语标记。搜索设置单独保存，退出歌词设置后开始扫描。
- 「文件 → 扫描歌词」检查整个音乐库。右键选中的一首或多首歌曲，选择「歌词 → 自动匹配歌词」可只扫描选中项。批量扫描后可逐首预览待确认的候选。后台自动扫描不会弹出候选窗口，可通过主动扫描重新查看。
- 播放时依次优先使用手动关联、歌曲同目录同名的 .lrc、已保存的自动关联。失效的手动记录仍保留，可右键重新匹配或取消匹配。删除搜索目录不会删除已保存的关联。
- 支持带时间戳和纯文本的 .lrc 文件，单个文件最大 4 MiB。只保存路径，不复制、改名或删除原文件。搜索设置和关联分别保存在数据目录中的 `lyrics_search.mpdf` 和 `lyrics_map.mpdf`。

### 唱片页歌词校准与跳转

- 同步歌词右上角的 ← 和 → 每次分别延后、提前 0.25 秒，最多调整至 ±10 秒。点击中间数值归零。暂停时也可校准。
- 偏移对整首歌的原文、译文和桌面歌词同时生效，按音频路径保存在数据目录的 lyrics_offset.mpdf 中。重新匹配歌词仍保留偏移，原始文件保持不变。
- 双击唱片页的原文或译文跳至校准后的句首，并恢复自动跟随。跳转保持当前播放或暂停状态。无时间戳的歌词仅支持手动滚动。

### 个性化设置与默认值

从右上角齿轮菜单的「个性化」进入，设置保存在 `Data\settings.mpdf`：

- **界面模式**：浅色（默认）、深色、跟随系统。跟随系统时读取 Windows 应用模式，运行中系统模式变化会自动刷新；读取失败回退浅色。高对比度开启时优先使用系统颜色并临时停用壁纸。
- **强调色**：预设为蔚蓝 `#075AFF`、青绿（默认 `#007F77`）、紫罗兰 `#7755C8`、暖琥珀 `#A65A12`，也可通过自绘颜色选择器输入自定义颜色。强调色用于播放按钮、进度/音量轨道、选中与高亮等状态。
- **壁纸**：支持本地 JPEG、PNG、BMP 静态图片（自动按方向标签校正，按窗口等比居中裁切）。默认未设置；首次选择图片时应用可见度 40%、模糊 0%、不覆盖底部播放栏。
- **壁纸效果**：可见度 0～100%、模糊 0～100%、是否同时覆盖底部播放栏（默认关闭）。无图时效果控件置灰；关闭「启用壁纸」保留图片与参数，移除壁纸则清除图片关联。
- 导入图片会校验解码后复制为 `Data\wallpaper_<hash>.<扩展名>` 的单份资源，原文件移动或删除后仍可使用；应用新图或移除时清理程序创建的旧资源。壁纸渲染缓存按当前客户区尺寸生成（最长边上限 1600 像素），不常驻计时器；进入唱片页时释放浏览页壁纸缓存。

---

## 五、许可

Copyright (c) 2026 Amazing-ikun

本项目的自有代码和文档采用 **GNU 通用公共许可证第 3 版（仅限第 3 版）**，
SPDX 标识为 `GPL-3.0-only`。完整条款见 [LICENSE](LICENSE)。项目在适用法律允许的范围内不提供担保。
已发布的 v2.7.0 及更早版本沿用各自发布时的许可证。

从 [GitHub Releases](https://github.com/Amazing-ikun/Music-Player/releases) 下载二进制文件时，
请在同一发布页获取对应版本的完整源码。发布者应在二进制下载旁提供免费、等同可访问的对应源码，
包括构建和安装脚本，以及构建该版本所需的随仓库分发的依赖源码。

第三方组件保留各自的许可。miniaudio 采用 MIT-0，Signalsmith Stretch 和 Signalsmith Linear 采用 MIT。
Windows 构建还包含 libwinpthread 和带 GCC 运行库例外的 GCC 运行库。
详见 [NOTICE](NOTICE)、[third_party](third_party) 和安装目录下的 licenses 文件夹。
[测试音频](tests/data/README.md) 继续采用 CC0 1.0。

历史版本涉及的 BASS 归属见 [`NOTICE`](NOTICE) 的历史说明；当前版本不使用 BASS。
