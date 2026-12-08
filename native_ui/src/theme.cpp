#include "theme.h"

#include <dwmapi.h>
#include <algorithm>
#include <vector>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

namespace san {

namespace {

inline ColorPair Hex(uint32_t rgb) {
    uint8_t r = static_cast<uint8_t>((rgb >> 16) & 0xFF);
    uint8_t g = static_cast<uint8_t>((rgb >> 8) & 0xFF);
    uint8_t b = static_cast<uint8_t>(rgb & 0xFF);
    return ColorPair{
        D2D1_COLOR_F{r / 255.0f, g / 255.0f, b / 255.0f, 1.0f},
        RGB(r, g, b)
    };
}

inline D2D1_COLOR_F HexD2D(uint32_t rgb, float alpha = 1.0f) {
    return D2D1_COLOR_F{
        ((rgb >> 16) & 0xFF) / 255.0f,
        ((rgb >> 8) & 0xFF) / 255.0f,
        (rgb & 0xFF) / 255.0f,
        alpha
    };
}

template <typename T>
void SafeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

struct Polyline {
    const float* pts;
    size_t count; // number of (x, y) pairs
};

void AddPolyline(ID2D1GeometrySink* sink, const float* coords, size_t pairs,
                 float ox, float oy, float scale) {
    if (pairs == 0) return;
    sink->BeginFigure(D2D1::Point2F(ox + coords[0] * scale, oy + coords[1] * scale), D2D1_FIGURE_BEGIN_HOLLOW);
    for (size_t i = 1; i < pairs; ++i) {
        sink->AddLine(D2D1::Point2F(ox + coords[i * 2] * scale, oy + coords[i * 2 + 1] * scale));
    }
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
}

} // namespace

Palette MakePalette(ThemeMode mode) {
    if (mode == ThemeMode::Dark) {
        return Palette{
            Hex(0x111123), // canvas
            Hex(0x121125), // rail
            Hex(0x1d1d35), // panel
            Hex(0x15162b), // field
            Hex(0x46436a), // line
            Hex(0xf4f0ff), // ink
            Hex(0xbeb9d5), // muted
            Hex(0x2b284a), // surface
            Hex(0x3d3061), // hover
            Hex(0x3d2b7f), // selected
            Hex(0xb898ff), // accent
            Hex(0xffffff), // onAccent
            Hex(0xa17df8), // accentHover
            Hex(0x71f1b3), // success
            Hex(0x173738), // successBg
            Hex(0xffd3a4), // warning
            Hex(0x483329), // warningBg
            Hex(0xffb6c7), // error
            Hex(0x131429), // console
            Hex(0x6645d8), // primaryStart
            Hex(0xa442d2), // primaryEnd
            Hex(0x7f56ed), // primaryHover
            Hex(0x6135a3), // navStart
            Hex(0x6647ce), // navEnd
            Hex(0x8558ef), // navEdge
            Hex(0xc2a7ff), // link
            {HexD2D(0x17142e), HexD2D(0x211746), HexD2D(0x35216e), HexD2D(0x5a2fa0), HexD2D(0x9250da)}
        };
    }
    return Palette{
        Hex(0xf2edf6), // canvas
        Hex(0xeae1f3), // rail
        Hex(0xfcf8ff), // panel
        Hex(0xf5eff9), // field
        Hex(0xc9bad8), // line
        Hex(0x271c35), // ink
        Hex(0x5c4c6c), // muted
        Hex(0xede4f6), // surface
        Hex(0xe3d5ef), // hover
        Hex(0xdfd0ef), // selected
        Hex(0x593586), // accent
        Hex(0xffffff), // onAccent
        Hex(0x7044a0), // accentHover
        Hex(0x19523e), // success
        Hex(0xdceee5), // successBg
        Hex(0x7e4219), // warning
        Hex(0xf6e7d7), // warningBg
        Hex(0xa12448), // error
        Hex(0xf1e8f8), // console
        Hex(0x623cb1), // primaryStart
        Hex(0x843dc2), // primaryEnd
        Hex(0x784acd), // primaryHover
        Hex(0xe9ddfc), // navStart
        Hex(0xded0f6), // navEnd
        Hex(0xb8a2e6), // navEdge
        Hex(0x623398), // link
        {HexD2D(0xf0e7f7), HexD2D(0xebdaf9), HexD2D(0xe6d1f4), HexD2D(0xdfc5f2), HexD2D(0xcea6eb)}
    };
}

ThemeResources::~ThemeResources() {
    for (auto*& g : waveGeometries_) SafeRelease(g);
    for (auto*& g : iconGeometries_) SafeRelease(g);
    SafeRelease(iconStrokeStyle_);
    SafeRelease(bodyFont_);
    SafeRelease(bodyBoldFont_);
    SafeRelease(bodySmallFont_);
    SafeRelease(bodySmallBoldFont_);
    SafeRelease(linkFont_);
    SafeRelease(headingFont_);
    SafeRelease(titleFont_);
    SafeRelease(brandFont_);
    SafeRelease(wicFactory_);
    SafeRelease(dwriteFactory_);
    SafeRelease(d2dFactory_);
}

bool ThemeResources::Initialize() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2dFactory_))) {
        return false;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(&dwriteFactory_)))) {
        return false;
    }
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&wicFactory_)))) {
        wicFactory_ = nullptr; // Image previews are optional if WIC fails.
    }
    CreateIconResources();
    return CreateFonts();
}

void ThemeResources::SetTheme(ThemeMode mode) {
    mode_ = mode;
    palette_ = MakePalette(mode);
}

std::wstring ThemeResources::PickInstalledFont(const wchar_t* const* candidates, size_t count,
                                               const wchar_t* fallback) const {
    IDWriteFontCollection* collection = nullptr;
    if (!dwriteFactory_ || FAILED(dwriteFactory_->GetSystemFontCollection(&collection))) {
        return fallback;
    }
    std::wstring chosen = fallback;
    for (size_t i = 0; i < count; ++i) {
        UINT32 index = 0;
        BOOL exists = FALSE;
        if (SUCCEEDED(collection->FindFamilyName(candidates[i], &index, &exists)) && exists) {
            chosen = candidates[i];
            break;
        }
    }
    collection->Release();
    return chosen;
}

bool ThemeResources::CreateFonts() {
    const wchar_t* bodyCandidates[] = {L"Segoe UI Variable Text", L"Segoe UI Variable", L"Aptos", L"Inter", L"Segoe UI"};
    const wchar_t* displayCandidates[] = {L"Segoe UI Variable Display", L"Aptos Display", L"Bahnschrift", L"Segoe UI"};
    const wchar_t* monoCandidates[] = {L"Cascadia Mono", L"Consolas", L"Courier New"};

    bodyFontName_ = PickInstalledFont(bodyCandidates, _countof(bodyCandidates), L"Segoe UI");
    displayFontName_ = PickInstalledFont(displayCandidates, _countof(displayCandidates), bodyFontName_.c_str());
    monoFontName_ = PickInstalledFont(monoCandidates, _countof(monoCandidates), L"Consolas");

    auto makeFmt = [&](const std::wstring& family, float size, DWRITE_FONT_WEIGHT weight, IDWriteTextFormat** out) {
        return SUCCEEDED(dwriteFactory_->CreateTextFormat(
            family.c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            size, L"en-us", out));
    };

    if (!makeFmt(bodyFontName_, 13.5f, DWRITE_FONT_WEIGHT_NORMAL, &bodyFont_)) return false;
    if (!makeFmt(bodyFontName_, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &bodyBoldFont_)) return false;
    if (!makeFmt(bodyFontName_, 12.0f, DWRITE_FONT_WEIGHT_NORMAL, &bodySmallFont_)) return false;
    if (!makeFmt(bodyFontName_, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &bodySmallBoldFont_)) return false;
    if (!makeFmt(bodyFontName_, 12.0f, DWRITE_FONT_WEIGHT_NORMAL, &linkFont_)) return false;
    if (!makeFmt(displayFontName_, 18.5f, DWRITE_FONT_WEIGHT_BOLD, &headingFont_)) return false;
    if (!makeFmt(displayFontName_, 34.0f, DWRITE_FONT_WEIGHT_BOLD, &titleFont_)) return false;
    if (!makeFmt(displayFontName_, 21.0f, DWRITE_FONT_WEIGHT_BOLD, &brandFont_)) return false;
    return true;
}

void ThemeResources::ApplyWindowTitleBarTheme(HWND hwnd) const {
    if (!hwnd || !IsWindow(hwnd)) return;
    BOOL dark = (mode_ == ThemeMode::Dark) ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
}

ID2D1Bitmap* ThemeResources::LoadBitmapFromFile(ID2D1RenderTarget* rt, const std::wstring& path,
                                                float maxHeightDip) const {
    if (!rt || !wicFactory_) return nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    ID2D1Bitmap* bitmap = nullptr;

    if (SUCCEEDED(wicFactory_->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                         WICDecodeMetadataCacheOnLoad, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame))) {
        UINT w = 0, h = 0;
        frame->GetSize(&w, &h);
        if (w > 0 && h > 0) {
            UINT cropTop = h / 6;
            UINT cropBottom = (h * 8) / 9;
            UINT cropH = (cropBottom > cropTop) ? (cropBottom - cropTop) : h;

            IWICBitmapClipper* clipper = nullptr;
            WICRect clipRect{0, static_cast<INT>(cropTop), static_cast<INT>(w), static_cast<INT>(cropH)};
            IWICBitmapSource* source = frame;
            if (SUCCEEDED(wicFactory_->CreateBitmapClipper(&clipper)) &&
                SUCCEEDED(clipper->Initialize(frame, &clipRect))) {
                source = clipper;
            }

            UINT targetH = static_cast<UINT>(maxHeightDip);
            UINT targetW = std::max<UINT>(1, (w * targetH) / std::max<UINT>(1, cropH));
            if (SUCCEEDED(wicFactory_->CreateBitmapScaler(&scaler)) &&
                SUCCEEDED(scaler->Initialize(source, targetW, targetH, WICBitmapInterpolationModeFant)) &&
                SUCCEEDED(wicFactory_->CreateFormatConverter(&converter)) &&
                SUCCEEDED(converter->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA,
                                                WICBitmapDitherTypeNone, nullptr, 0.0,
                                                WICBitmapPaletteTypeCustom))) {
                rt->CreateBitmapFromWicBitmap(converter, nullptr, &bitmap);
            }
            SafeRelease(clipper);
        }
    }
    SafeRelease(converter);
    SafeRelease(scaler);
    SafeRelease(frame);
    SafeRelease(decoder);
    return bitmap;
}

ID2D1Bitmap* ThemeResources::LoadSquareBitmapFromFile(ID2D1RenderTarget* rt, const std::wstring& path, UINT targetPx) const {
    if (!rt || !wicFactory_ || targetPx == 0) return nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    ID2D1Bitmap* bitmap = nullptr;

    if (SUCCEEDED(wicFactory_->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                         WICDecodeMetadataCacheOnLoad, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame))) {
        UINT w = 0, h = 0;
        frame->GetSize(&w, &h);
        if (w > 0 && h > 0) {
            if (SUCCEEDED(wicFactory_->CreateBitmapScaler(&scaler)) &&
                SUCCEEDED(scaler->Initialize(frame, targetPx, targetPx, WICBitmapInterpolationModeFant)) &&
                SUCCEEDED(wicFactory_->CreateFormatConverter(&converter)) &&
                SUCCEEDED(converter->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA,
                                                WICBitmapDitherTypeNone, nullptr, 0.0,
                                                WICBitmapPaletteTypeCustom))) {
                rt->CreateBitmapFromWicBitmap(converter, nullptr, &bitmap);
            }
        }
    }
    SafeRelease(converter);
    SafeRelease(scaler);
    SafeRelease(frame);
    SafeRelease(decoder);
    return bitmap;
}

void ThemeResources::DrawRoundedBox(ID2D1RenderTarget* rt, const D2D1_RECT_F& rect, float radius,
                                    D2D1_COLOR_F fill, D2D1_COLOR_F stroke, float strokeWidth) const {
    D2D1_ROUNDED_RECT rr{rect, radius, radius};
    ID2D1SolidColorBrush* brush = nullptr;
    if (fill.a > 0.0f && SUCCEEDED(rt->CreateSolidColorBrush(fill, &brush))) {
        rt->FillRoundedRectangle(rr, brush);
        brush->Release();
    }
    if (stroke.a > 0.0f && strokeWidth > 0.0f && SUCCEEDED(rt->CreateSolidColorBrush(stroke, &brush))) {
        D2D1_ROUNDED_RECT borderRect{
            D2D1::RectF(rect.left + 0.5f, rect.top + 0.5f, rect.right - 0.5f, rect.bottom - 0.5f),
            radius, radius
        };
        rt->DrawRoundedRectangle(borderRect, brush, strokeWidth);
        brush->Release();
    }
}

bool ThemeResources::CreateIconResources() {
    if (!d2dFactory_) return false;
    D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    d2dFactory_->CreateStrokeStyle(props, nullptr, 0, &iconStrokeStyle_);

    auto build = [&](IconId id, std::initializer_list<std::initializer_list<float>> polylines) {
        size_t idx = static_cast<size_t>(id);
        if (idx >= _countof(iconGeometries_)) return;
        ID2D1PathGeometry* path = nullptr;
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&path)) && SUCCEEDED(path->Open(&sink))) {
            for (const auto& coords : polylines) {
                AddPolyline(sink, coords.begin(), coords.size() / 2, 0.0f, 0.0f, 1.0f);
            }
            sink->Close();
            sink->Release();
            iconGeometries_[idx] = path;
        } else {
            SafeRelease(path);
        }
    };

    build(IconId::Folder, {{3, 7, 10, 7, 12, 10, 21, 10, 21, 20, 3, 20, 3, 7}});
    build(IconId::Tools, {{14, 3, 11, 6, 12, 10, 5, 17, 5, 20, 8, 20, 15, 13, 19, 13, 21, 10, 17, 10, 14, 7, 14, 3}});
    build(IconId::Clock, {{12, 3, 17, 4, 20, 8, 21, 12, 20, 16, 17, 20, 12, 21, 7, 20, 4, 16, 3, 12, 4, 8, 7, 4, 12, 3},
                          {12, 7, 12, 12, 16, 14}});
    build(IconId::Settings, {{12, 3, 15, 5, 18, 5, 19, 8, 21, 10, 21, 14, 19, 16, 18, 19, 15, 19, 12, 21, 9, 19,
                              6, 19, 5, 16, 3, 14, 3, 10, 5, 8, 6, 5, 9, 5, 12, 3},
                             {12, 9, 15, 12, 12, 15, 9, 12, 12, 9}});
    build(IconId::Link, {{13, 6, 16, 3, 19, 3, 21, 5, 21, 8, 15, 14, 12, 14},
                         {11, 18, 8, 21, 5, 21, 3, 19, 3, 16, 9, 10, 12, 10},
                         {8, 16, 16, 8}});
    build(IconId::Layers, {{3, 8, 12, 3, 21, 8, 12, 13, 3, 8},
                           {3, 13, 12, 18, 21, 13},
                           {3, 17, 12, 22, 21, 17}});
    build(IconId::Package, {{12, 3, 21, 8, 21, 17, 12, 22, 3, 17, 3, 8, 12, 3},
                            {3, 8, 12, 13, 21, 8},
                            {12, 13, 12, 22},
                            {7, 6, 16, 11}});
    build(IconId::Terminal, {{3, 4, 21, 4, 21, 20, 3, 20, 3, 4},
                             {7, 8, 11, 12, 7, 16},
                             {14, 16, 18, 16}});
    build(IconId::Code, {{9, 6, 3, 12, 9, 18}, {15, 6, 21, 12, 15, 18}});
    build(IconId::File, {{6, 3, 14, 3, 19, 8, 19, 21, 6, 21, 6, 3}, {14, 3, 14, 8, 19, 8}});
    build(IconId::Copy, {{9, 7, 20, 7, 20, 21, 9, 21, 9, 7}, {16, 3, 4, 3, 4, 17, 7, 17}});
    build(IconId::External, {{11, 4, 5, 4, 5, 20, 20, 20, 20, 13}, {14, 4, 20, 4, 20, 10}, {20, 4, 11, 13}});
    build(IconId::Sun, {{12, 7, 15, 8, 17, 12, 15, 16, 12, 17, 9, 16, 7, 12, 9, 8, 12, 7},
                        {12, 2, 12, 4}, {12, 20, 12, 22}, {2, 12, 4, 12}, {20, 12, 22, 12},
                        {5, 5, 6, 6}, {18, 18, 19, 19}, {5, 19, 6, 18}, {18, 6, 19, 5}});
    build(IconId::Moon, {{19, 15, 15, 16, 11, 14, 8, 10, 9, 5, 6, 6, 3, 10, 3, 15, 6, 19, 11, 21, 16, 19, 19, 15}});
    build(IconId::Check, {{4, 12, 9, 17, 20, 6}});
    build(IconId::Rocket, {{8, 16, 7, 12, 14, 5, 20, 4, 19, 10, 12, 17, 8, 16},
                           {7, 12, 4, 13, 3, 17, 7, 16},
                           {12, 17, 11, 21, 15, 20, 17, 14},
                           {7, 18, 4, 21}, {15, 8, 16, 9}});
    build(IconId::ChevronDown, {{6, 9, 12, 15, 18, 9}});
    return true;
}

void ThemeResources::DrawIcon(ID2D1RenderTarget* rt, IconId id, const D2D1_RECT_F& box,
                              D2D1_COLOR_F color, float strokeWidth) const {
    if (!rt) return;
    size_t idx = static_cast<size_t>(id);
    if (idx >= _countof(iconGeometries_) || !iconGeometries_[idx]) return;

    float size = std::min(box.right - box.left, box.bottom - box.top);
    float ox = box.left + ((box.right - box.left) - size) * 0.5f;
    float oy = box.top + ((box.bottom - box.top) - size) * 0.5f;
    float scale = std::max(0.05f, size / 24.0f);

    ID2D1SolidColorBrush* brush = nullptr;
    if (SUCCEEDED(rt->CreateSolidColorBrush(color, &brush))) {
        D2D1_MATRIX_3X2_F prev{};
        rt->GetTransform(&prev);
        rt->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(ox, oy));
        rt->DrawGeometry(iconGeometries_[idx], brush, strokeWidth / scale, iconStrokeStyle_);
        rt->SetTransform(prev);
        brush->Release();
    }
}

void ThemeResources::DrawTextLine(ID2D1RenderTarget* rt, const std::wstring& text, IDWriteTextFormat* fmt,
                                  const D2D1_RECT_F& rect, D2D1_COLOR_F color,
                                  DWRITE_TEXT_ALIGNMENT align,
                                  DWRITE_PARAGRAPH_ALIGNMENT valign,
                                  bool ellipsis) const {
    if (!rt || !fmt || text.empty()) return;
    fmt->SetTextAlignment(align);
    fmt->SetParagraphAlignment(valign);
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

    IDWriteTextLayout* layout = nullptr;
    float width = std::max(1.0f, rect.right - rect.left);
    float height = std::max(1.0f, rect.bottom - rect.top);
    if (SUCCEEDED(dwriteFactory_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                                                   fmt, width, height, &layout))) {
        if (ellipsis) {
            DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            IDWriteInlineObject* sign = nullptr;
            if (SUCCEEDED(dwriteFactory_->CreateEllipsisTrimmingSign(fmt, &sign))) {
                layout->SetTrimming(&trimming, sign);
                sign->Release();
            }
        }
        ID2D1SolidColorBrush* brush = nullptr;
        if (SUCCEEDED(rt->CreateSolidColorBrush(color, &brush))) {
            rt->DrawTextLayout(D2D1::Point2F(rect.left, rect.top), layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            brush->Release();
        }
        layout->Release();
    }
}

void ThemeResources::DrawButton(ID2D1RenderTarget* rt, const ButtonVisual& btn) const {
    const Palette& c = palette_;
    D2D1_COLOR_F fillLeft = c.surface.d2d;
    D2D1_COLOR_F fillRight = c.surface.d2d;
    D2D1_COLOR_F border = c.line.d2d;
    D2D1_COLOR_F fg = c.ink.d2d;

    if (!btn.enabled) {
        fillLeft = fillRight = c.field.d2d;
        border = c.line.d2d;
        fg = c.muted.d2d;
    } else if (btn.gradient) {
        fillLeft = btn.hovered ? c.primaryHover.d2d : c.primaryStart.d2d;
        fillRight = c.primaryEnd.d2d;
        border = btn.focused ? c.ink.d2d : (btn.hovered ? c.accent.d2d : c.navEdge.d2d);
        fg = c.onAccent.d2d;
    } else if (btn.primary) {
        fillLeft = fillRight = btn.hovered ? c.primaryHover.d2d : c.primaryStart.d2d;
        border = btn.focused ? c.ink.d2d : (btn.hovered ? c.accent.d2d : c.navEdge.d2d);
        fg = c.onAccent.d2d;
    } else if (btn.navStyle || btn.segmentStyle) {
        if (btn.selected) {
            fillLeft = fillRight = c.navEnd.d2d;
            border = btn.focused ? c.ink.d2d : c.navEdge.d2d;
        } else if (btn.hovered) {
            fillLeft = fillRight = c.hover.d2d;
            border = c.navEdge.d2d;
        } else {
            fillLeft = fillRight = c.rail.d2d;
            border = btn.focused ? c.accent.d2d : c.rail.d2d;
        }
    } else if (btn.dropdownStyle) {
        fillLeft = fillRight = btn.hovered ? c.hover.d2d : c.field.d2d;
        border = btn.focused ? c.accent.d2d : c.line.d2d;
    } else {
        fillLeft = fillRight = btn.pressed ? c.selected.d2d : (btn.hovered ? c.hover.d2d : c.surface.d2d);
        border = btn.focused ? c.accent.d2d : (btn.hovered ? c.navEdge.d2d : c.line.d2d);
    }

    D2D1_ROUNDED_RECT rr{btn.rect, 8.0f, 8.0f};
    if (btn.gradient && btn.enabled) {
        D2D1_GRADIENT_STOP stops[2] = {{0.0f, fillLeft}, {1.0f, fillRight}};
        ID2D1GradientStopCollection* collection = nullptr;
        ID2D1LinearGradientBrush* gradBrush = nullptr;
        if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, &collection)) &&
            SUCCEEDED(rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(
                    D2D1::Point2F(btn.rect.left, btn.rect.top),
                    D2D1::Point2F(btn.rect.right, btn.rect.top + (btn.rect.bottom - btn.rect.top) * 0.25f)),
                collection, &gradBrush))) {
            rt->FillRoundedRectangle(rr, gradBrush);
            gradBrush->Release();
        }
        SafeRelease(collection);
        DrawRoundedBox(rt, btn.rect, 8.0f, D2D1::ColorF(0, 0, 0, 0), border, 1.0f);
    } else {
        DrawRoundedBox(rt, btn.rect, 8.0f, fillLeft, border, 1.0f);
    }

    IDWriteTextFormat* fmt = (btn.primary || btn.gradient || (btn.selected && (btn.navStyle || btn.segmentStyle)))
        ? (btn.segmentStyle ? bodySmallBoldFont_ : bodyBoldFont_)
        : (btn.segmentStyle ? bodySmallFont_ : bodyFont_);

    if (btn.navStyle) {
        float padX = 12.0f;
        if (btn.hasIcon) {
            float iconSize = 18.0f;
            float iy = (btn.rect.top + btn.rect.bottom - iconSize) * 0.5f;
            DrawIcon(rt, btn.icon, D2D1::RectF(btn.rect.left + padX, iy, btn.rect.left + padX + iconSize, iy + iconSize), fg, 1.8f);
            padX += iconSize + 10.0f;
        }
        D2D1_RECT_F tr{btn.rect.left + padX, btn.rect.top, btn.rect.right - 8.0f, btn.rect.bottom};
        DrawTextLine(rt, btn.label, fmt, tr, fg, DWRITE_TEXT_ALIGNMENT_LEADING);
        return;
    }

    if (btn.dropdownStyle) {
        D2D1_RECT_F tr{btn.rect.left + 10.0f, btn.rect.top, btn.rect.right - 26.0f, btn.rect.bottom};
        DrawTextLine(rt, btn.label, bodyFont_, tr, fg, DWRITE_TEXT_ALIGNMENT_LEADING);
        float iy = (btn.rect.top + btn.rect.bottom - 14.0f) * 0.5f;
        DrawIcon(rt, IconId::ChevronDown,
                 D2D1::RectF(btn.rect.right - 22.0f, iy, btn.rect.right - 8.0f, iy + 14.0f),
                 c.muted.d2d, 1.8f);
        return;
    }

    float iconSize = btn.segmentStyle ? 14.0f : 16.0f;
    float gap = btn.hasIcon && !btn.label.empty() ? 7.0f : 0.0f;
    float textWidth = 0.0f;
    if (!btn.label.empty()) {
        IDWriteTextLayout* layout = nullptr;
        if (SUCCEEDED(dwriteFactory_->CreateTextLayout(btn.label.c_str(), static_cast<UINT32>(btn.label.size()),
                                                       fmt, 500.0f, 40.0f, &layout))) {
            DWRITE_TEXT_METRICS metrics{};
            layout->GetMetrics(&metrics);
            textWidth = metrics.widthIncludingTrailingWhitespace;
            layout->Release();
        }
    }
    float totalW = (btn.hasIcon ? iconSize : 0.0f) + gap + textWidth;
    float availW = std::max(10.0f, (btn.rect.right - btn.rect.left) - 16.0f);
    float startX = btn.rect.left + std::max(8.0f, (btn.rect.right - btn.rect.left - std::min(totalW, availW)) * 0.5f);
    if (btn.hasIcon) {
        float iy = (btn.rect.top + btn.rect.bottom - iconSize) * 0.5f;
        DrawIcon(rt, btn.icon, D2D1::RectF(startX, iy, startX + iconSize, iy + iconSize), fg, 1.75f);
        startX += iconSize + gap;
    }
    if (!btn.label.empty()) {
        D2D1_RECT_F tr{startX, btn.rect.top, btn.rect.right - 8.0f, btn.rect.bottom};
        DrawTextLine(rt, btn.label, fmt, tr, fg, DWRITE_TEXT_ALIGNMENT_LEADING);
    }
}

void ThemeResources::DrawBadge(ID2D1RenderTarget* rt, const D2D1_RECT_F& rect, const std::wstring& text,
                               D2D1_COLOR_F bg, D2D1_COLOR_F fg, bool showCheckIcon) const {
    float radius = (rect.bottom - rect.top) * 0.5f;
    DrawRoundedBox(rt, rect, radius, bg, D2D1::ColorF(0, 0, 0, 0), 0.0f);
    float left = rect.left + 12.0f;
    if (showCheckIcon) {
        float iy = (rect.top + rect.bottom - 14.0f) * 0.5f;
        DrawIcon(rt, IconId::Check, D2D1::RectF(left, iy, left + 14.0f, iy + 14.0f), fg, 2.0f);
        left += 20.0f;
    }
    DrawTextLine(rt, text, bodySmallBoldFont_,
                 D2D1::RectF(left, rect.top, rect.right - 12.0f, rect.bottom),
                 fg, DWRITE_TEXT_ALIGNMENT_LEADING);
}

void ThemeResources::DrawCheckbox(ID2D1RenderTarget* rt, const D2D1_RECT_F& boxRect, const std::wstring& label,
                                  bool checked, bool hovered, bool enabled) const {
    const Palette& c = palette_;
    float boxSize = 16.0f;
    float by = (boxRect.top + boxRect.bottom - boxSize) * 0.5f;
    D2D1_RECT_F sq{boxRect.left, by, boxRect.left + boxSize, by + boxSize};
    D2D1_COLOR_F bg = checked ? c.selected.d2d : c.field.d2d;
    D2D1_COLOR_F border = hovered ? c.accent.d2d : (checked ? c.accent.d2d : c.line.d2d);
    DrawRoundedBox(rt, sq, 4.0f, bg, border, 1.2f);
    if (checked) {
        DrawIcon(rt, IconId::Check, D2D1::RectF(sq.left + 2.0f, sq.top + 2.0f, sq.right - 2.0f, sq.bottom - 2.0f),
                 c.ink.d2d, 2.0f);
    }
    DrawTextLine(rt, label, bodyFont_,
                 D2D1::RectF(boxRect.left + boxSize + 8.0f, boxRect.top, boxRect.right, boxRect.bottom),
                 enabled ? c.ink.d2d : c.muted.d2d, DWRITE_TEXT_ALIGNMENT_LEADING);
}

void ThemeResources::DrawSanStudioMark(ID2D1RenderTarget* rt, const D2D1_RECT_F& rect) const {
    if (!d2dFactory_ || !rt) return;
    const Palette& c = palette_;
    float sx = (rect.right - rect.left) / 41.0f;
    float sy = (rect.bottom - rect.top) / 41.0f;
    const float pts[][2] = {{9, 3}, {30, 3}, {39, 12}, {39, 29}, {30, 38}, {9, 38}, {2, 29}, {2, 12}};

    ID2D1PathGeometry* poly = nullptr;
    ID2D1GeometrySink* sink = nullptr;
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&poly)) && SUCCEEDED(poly->Open(&sink))) {
        sink->BeginFigure(D2D1::Point2F(rect.left + pts[0][0] * sx, rect.top + pts[0][1] * sy), D2D1_FIGURE_BEGIN_FILLED);
        for (int i = 1; i < 8; ++i) {
            sink->AddLine(D2D1::Point2F(rect.left + pts[i][0] * sx, rect.top + pts[i][1] * sy));
        }
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->Close();
        sink->Release();

        ID2D1SolidColorBrush* fill = nullptr;
        ID2D1SolidColorBrush* edge = nullptr;
        if (SUCCEEDED(rt->CreateSolidColorBrush(c.primaryEnd.d2d, &fill))) {
            rt->FillGeometry(poly, fill);
            fill->Release();
        }
        if (SUCCEEDED(rt->CreateSolidColorBrush(c.navEdge.d2d, &edge))) {
            rt->DrawGeometry(poly, edge, 1.3f);
            edge->Release();
        }
        poly->Release();
    }

    ID2D1PathGeometry* chev = nullptr;
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&chev)) && SUCCEEDED(chev->Open(&sink))) {
        const float left[] = {17, 14, 11, 20, 17, 26};
        const float right[] = {24, 14, 30, 20, 24, 26};
        AddPolyline(sink, left, 3, rect.left, rect.top, sx);
        AddPolyline(sink, right, 3, rect.left, rect.top, sx);
        sink->Close();
        sink->Release();

        ID2D1SolidColorBrush* ink = nullptr;
        if (SUCCEEDED(rt->CreateSolidColorBrush(c.onAccent.d2d, &ink))) {
            rt->DrawGeometry(chev, ink, 2.0f);
            ink->Release();
        }
        chev->Release();
    }
}

void ThemeResources::DrawWaveBackground(ID2D1RenderTarget* rt, const D2D1_RECT_F& rect) const {
    float width = rect.right - rect.left;
    float height = rect.bottom - rect.top;
    if (width < 20.0f || height < 80.0f || !d2dFactory_) return;

    if (cachedWaveW_ != width || cachedWaveH_ != height) {
        for (int i = 0; i < 5; ++i) {
            SafeRelease(waveGeometries_[i]);
            float y = height * 0.75f - i * 6.0f;
            ID2D1PathGeometry* wave = nullptr;
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&wave)) && SUCCEEDED(wave->Open(&sink))) {
                auto pt = [&](float fx, float dy) {
                    return D2D1::Point2F(fx, y + dy);
                };
                sink->BeginFigure(pt(-36.0f, -16.0f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddBezier(D2D1::BezierSegment(pt(width * 0.12f, 18.0f), pt(width * 0.35f, -2.0f), pt(width * 0.50f, -5.0f)));
                sink->AddBezier(D2D1::BezierSegment(pt(width * 0.68f, -20.0f), pt(width * 0.85f, -68.0f), pt(width + 23.0f, -86.0f)));
                sink->AddLine(pt(width + 23.0f, -53.0f));
                sink->AddBezier(D2D1::BezierSegment(pt(width * 0.82f, -32.0f), pt(width * 0.56f, 22.0f), pt(width * 0.42f, 28.0f)));
                sink->AddBezier(D2D1::BezierSegment(pt(width * 0.24f, 40.0f), pt(width * 0.05f, 36.0f), pt(-36.0f, 22.0f)));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                sink->Release();
                waveGeometries_[i] = wave;
            } else {
                SafeRelease(wave);
            }
        }
        cachedWaveW_ = width;
        cachedWaveH_ = height;
    }

    rt->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    D2D1_MATRIX_3X2_F prev{};
    rt->GetTransform(&prev);
    rt->SetTransform(D2D1::Matrix3x2F::Translation(rect.left, rect.top));
    for (int i = 0; i < 5; ++i) {
        if (!waveGeometries_[i]) continue;
        ID2D1SolidColorBrush* brush = nullptr;
        if (SUCCEEDED(rt->CreateSolidColorBrush(palette_.wave[i], &brush))) {
            rt->FillGeometry(waveGeometries_[i], brush);
            brush->Release();
        }
    }
    rt->SetTransform(prev);
    rt->PopAxisAlignedClip();
}

D2DBackbuffer::~D2DBackbuffer() {
    Reset();
    SafeRelease(rt_);
}

void D2DBackbuffer::Reset() {
    if (memDc_) {
        if (oldBmp_) {
            SelectObject(memDc_, oldBmp_);
            oldBmp_ = nullptr;
        }
        if (dib_) {
            DeleteObject(dib_);
            dib_ = nullptr;
        }
        DeleteDC(memDc_);
        memDc_ = nullptr;
    }
    width_ = 0;
    height_ = 0;
}

ID2D1DCRenderTarget* D2DBackbuffer::Begin(ID2D1Factory* factory, int widthPx, int heightPx, UINT dpi) {
    if (!factory || widthPx <= 0 || heightPx <= 0) return nullptr;

    if (!rt_) {
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
            static_cast<float>(dpi), static_cast<float>(dpi),
            D2D1_RENDER_TARGET_USAGE_NONE, D2D1_FEATURE_LEVEL_DEFAULT);
        if (FAILED(factory->CreateDCRenderTarget(&props, &rt_))) {
            return nullptr;
        }
        dpi_ = dpi;
    } else if (dpi_ != dpi) {
        rt_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
        dpi_ = dpi;
    }

    if (width_ != widthPx || height_ != heightPx || !memDc_) {
        Reset();
        HDC screenDc = GetDC(nullptr);
        memDc_ = CreateCompatibleDC(screenDc);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = widthPx;
        bmi.bmiHeader.biHeight = -heightPx;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        dib_ = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, screenDc);
        if (!memDc_ || !dib_) {
            Reset();
            return nullptr;
        }
        oldBmp_ = SelectObject(memDc_, dib_);
        width_ = widthPx;
        height_ = heightPx;
    }

    RECT rc{0, 0, widthPx, heightPx};
    if (FAILED(rt_->BindDC(memDc_, &rc))) {
        return nullptr;
    }
    rt_->BeginDraw();
    return rt_;
}

void D2DBackbuffer::EndAndBlit(HDC targetDc) {
    if (!rt_) return;
    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        SafeRelease(rt_);
        return;
    }
    if (targetDc && memDc_) {
        BitBlt(targetDc, 0, 0, width_, height_, memDc_, 0, 0, SRCCOPY);
    }
}

} // namespace san
