// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <memory>
#include <string>
#include <vector>
#include "Theme.h"

// ============================================
// 浏览页壁纸: 导入、缩放居中裁切、模糊、可见度混合与缓存
// ============================================
// 壁纸资源以单份文件保存在 Data\wallpaper_* 下; 渲染端只保留缩放后的
// 目标尺寸缓存 (最长边上限 1600), 不常驻动态计时器。
namespace Wallpaper {

struct Config {
    std::wstring sourcePath;      // 已解析的绝对路径; 空 = 无壁纸
    int visible = 80;             // 0..100
    int blur = 0;                 // 0..100
    int barVisible = 80, barBlur = 0;
    bool coverBar = false;        // 同时覆盖底部播放栏
    bool dark = false;
    bool highContrast = false;
    COLORREF baseBg = RGB(255, 255, 255);
    COLORREF barBg = RGB(249, 250, 252);
    int clientW = 0;
    int clientH = 0;
    int barHeight = 0;
    int zoomPermille = 1000;      // 相对最小铺满比例, 1000..5000
    int centerXPpm = 500000;      // 相对整图中心, 0..1000000
    int centerYPpm = 500000;
};

class Renderer {
public:
    Renderer();
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void Configure(const Config& cfg);
    const Config& ConfigRef() const { return m_cfg; }
    bool Active() const;
    void Rebuild();                 // 按需重建缩放 / 模糊 / 合成缓存
    bool NeedsRebuild() const { return !m_built || m_baseDirty || m_blurDirty || m_finalDirty; }
    void ReleaseCaches();           // 释放像素缓存, 保留配置
    void Reset();                   // 清空配置与缓存
    bool PaintRegion(HDC dc, int dstX, int dstY, int w, int h, int clientX, int clientY);
    COLORREF AverageColor(RECT region) const;
    COLORREF Foreground(RECT region, const Theme::Prefs& prefs,
                        COLORREF tint = 0, BYTE alpha = 0) const;
    int LogicalWidth() const { return m_logicalW; }
    int LogicalHeight() const { return m_logicalH; }

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    Config m_cfg;
    int m_logicalW = 0, m_logicalH = 0;
    int m_cacheW = 0, m_cacheH = 0;
    bool m_baseDirty = true, m_blurDirty = true, m_finalDirty = true;
    bool m_built = false;
    bool m_failed = false;
    void UpdateDerived();
};

// 编辑器预览用: 按 EXIF 方向纠正后的完整图片缩略图 (BGRA, 最长边不超过 maxSide)
struct Thumbnail {
    int width = 0, height = 0;          // 缩略图尺寸
    int imageWidth = 0, imageHeight = 0; // 完整原图(纠正方向后)尺寸
    std::vector<BYTE> bgra;
};
bool LoadOrientedThumbnail(const std::wstring& path, int maxSide, Thumbnail& out,
                           std::wstring& error);

// 校验图片能否解码 (JPEG / PNG / BMP)
bool ValidateImage(const std::wstring& path, std::wstring& error);
bool IsValidResourceName(const std::wstring& name);
std::wstring ResourcePath(const std::wstring& relName);

// 选图后先写入暂存文件 (不改变已生效壁纸), 应用时提交到最终资源文件
bool StageImport(const std::wstring& sourcePath, const std::wstring& dataDir,
                 std::wstring& stagedPath, std::wstring& relName, std::wstring& error);
bool CommitImport(const std::wstring& stagedPath, const std::wstring& dataDir,
                  const std::wstring& relName, std::wstring& error);
void RemoveStaged(const std::wstring& stagedPath);
// 清理程序创建的旧壁纸资源, 只保留 keepRelName (可为空)
void CleanupUnused(const std::wstring& dataDir, const std::wstring& keepRelName);

}  // namespace Wallpaper
