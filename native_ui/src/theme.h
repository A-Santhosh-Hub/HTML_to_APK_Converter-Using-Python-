#pragma once

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <windows.h>

#include <string>

namespace san {

enum class ThemeMode {
    Dark,
    Light
};

enum class IconId {
    Folder,
    Tools,
    Clock,
    Settings,
    Link,
    Layers,
    Package,
    Terminal,
    Code,
    File,
    Copy,
    External,
    Sun,
    Moon,
    Check,
    Rocket,
    ChevronDown
};

struct ColorPair {
    D2D1_COLOR_F d2d;
    COLORREF ref;
};

struct Palette {
    ColorPair canvas;
    ColorPair rail;
    ColorPair panel;
    ColorPair field;
    ColorPair line;
    ColorPair ink;
    ColorPair muted;
    ColorPair surface;
    ColorPair hover;
    ColorPair selected;
    ColorPair accent;
    ColorPair onAccent;
    ColorPair accentHover;
    ColorPair success;
    ColorPair successBg;
    ColorPair warning;
    ColorPair warningBg;
    ColorPair error;
    ColorPair console;
    ColorPair primaryStart;
    ColorPair primaryEnd;
    ColorPair primaryHover;
    ColorPair navStart;
    ColorPair navEnd;
    ColorPair navEdge;
    ColorPair link;
    D2D1_COLOR_F wave[5];
};

Palette MakePalette(ThemeMode mode);

struct ButtonVisual {
    D2D1_RECT_F rect{};
    std::wstring label;
    IconId icon = IconId::Folder;
    bool hasIcon = false;
    bool enabled = true;
    bool hovered = false;
    bool pressed = false;
    bool focused = false;
    bool primary = false;
    bool gradient = false;
    bool selected = false;
    bool navStyle = false;
    bool segmentStyle = false;
    bool dropdownStyle = false;
};

class ThemeResources {
public:
    ThemeResources() = default;
    ~ThemeResources();

    ThemeResources(const ThemeResources&) = delete;
    ThemeResources& operator=(const ThemeResources&) = delete;

    bool Initialize();
    void SetTheme(ThemeMode mode);
    ThemeMode Mode() const { return mode_; }
    const Palette& Colors() const { return palette_; }

    ID2D1Factory* D2DFactory() const { return d2dFactory_; }
    IDWriteFactory* DWriteFactory() const { return dwriteFactory_; }
    IWICImagingFactory* WICFactory() const { return wicFactory_; }

    IDWriteTextFormat* BodyFont() const { return bodyFont_; }
    IDWriteTextFormat* BodyBoldFont() const { return bodyBoldFont_; }
    IDWriteTextFormat* BodySmallFont() const { return bodySmallFont_; }
    IDWriteTextFormat* BodySmallBoldFont() const { return bodySmallBoldFont_; }
    IDWriteTextFormat* LinkFont() const { return linkFont_; }
    IDWriteTextFormat* HeadingFont() const { return headingFont_; }
    IDWriteTextFormat* TitleFont() const { return titleFont_; }
    IDWriteTextFormat* BrandFont() const { return brandFont_; }

    const std::wstring& BodyFontName() const { return bodyFontName_; }
    const std::wstring& MonoFontName() const { return monoFontName_; }

    void ApplyWindowTitleBarTheme(HWND hwnd) const;
    ID2D1Bitmap* LoadBitmapFromFile(ID2D1RenderTarget* rt, const std::wstring& path, float maxHeightDip) const;
    ID2D1Bitmap* LoadSquareBitmapFromFile(ID2D1RenderTarget* rt, const std::wstring& path, UINT targetPx) const;

    void DrawRoundedBox(ID2D1RenderTarget* rt, const D2D1_RECT_F& rect, float radius,
                        D2D1_COLOR_F fill, D2D1_COLOR_F stroke, float strokeWidth = 1.0f) const;
    void DrawIcon(ID2D1RenderTarget* rt, IconId id, const D2D1_RECT_F& box,
                  D2D1_COLOR_F color, float strokeWidth = 1.75f) const;
    void DrawButton(ID2D1RenderTarget* rt, const ButtonVisual& btn) const;
    void DrawBadge(ID2D1RenderTarget* rt, const D2D1_RECT_F& rect, const std::wstring& text,
                   D2D1_COLOR_F bg, D2D1_COLOR_F fg, bool showCheckIcon) const;
    void DrawCheckbox(ID2D1RenderTarget* rt, const D2D1_RECT_F& boxRect, const std::wstring& label,
                      bool checked, bool hovered, bool enabled = true) const;
    void DrawSanStudioMark(ID2D1RenderTarget* rt, const D2D1_RECT_F& rect) const;
    void DrawWaveBackground(ID2D1RenderTarget* rt, const D2D1_RECT_F& rect) const;
    void DrawTextLine(ID2D1RenderTarget* rt, const std::wstring& text, IDWriteTextFormat* fmt,
                      const D2D1_RECT_F& rect, D2D1_COLOR_F color,
                      DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING,
                      DWRITE_PARAGRAPH_ALIGNMENT valign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                      bool ellipsis = true) const;

private:
    std::wstring PickInstalledFont(const wchar_t* const* candidates, size_t count, const wchar_t* fallback) const;
    bool CreateFonts();
    bool CreateIconResources();

    ThemeMode mode_ = ThemeMode::Dark;
    Palette palette_ = MakePalette(ThemeMode::Dark);

    ID2D1Factory* d2dFactory_ = nullptr;
    IDWriteFactory* dwriteFactory_ = nullptr;
    IWICImagingFactory* wicFactory_ = nullptr;
    ID2D1StrokeStyle* iconStrokeStyle_ = nullptr;
    ID2D1PathGeometry* iconGeometries_[17]{};
    mutable float cachedWaveW_ = -1.0f;
    mutable float cachedWaveH_ = -1.0f;
    mutable ID2D1PathGeometry* waveGeometries_[5]{};

    std::wstring bodyFontName_;
    std::wstring displayFontName_;
    std::wstring monoFontName_;

    IDWriteTextFormat* bodyFont_ = nullptr;
    IDWriteTextFormat* bodyBoldFont_ = nullptr;
    IDWriteTextFormat* bodySmallFont_ = nullptr;
    IDWriteTextFormat* bodySmallBoldFont_ = nullptr;
    IDWriteTextFormat* linkFont_ = nullptr;
    IDWriteTextFormat* headingFont_ = nullptr;
    IDWriteTextFormat* titleFont_ = nullptr;
    IDWriteTextFormat* brandFont_ = nullptr;
};

class D2DBackbuffer {
public:
    D2DBackbuffer() = default;
    ~D2DBackbuffer();

    D2DBackbuffer(const D2DBackbuffer&) = delete;
    D2DBackbuffer& operator=(const D2DBackbuffer&) = delete;

    ID2D1DCRenderTarget* Begin(ID2D1Factory* factory, int widthPx, int heightPx, UINT dpi);
    void EndAndBlit(HDC targetDc);
    void Reset();
    ID2D1DCRenderTarget* RenderTarget() const { return rt_; }

private:
    ID2D1DCRenderTarget* rt_ = nullptr;
    HDC memDc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    UINT dpi_ = 96;
};

} // namespace san
