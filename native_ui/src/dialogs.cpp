#include "dialogs.h"

#include <algorithm>
#include <vector>

namespace san {

namespace {

int DipsToPx(float dips, UINT dpi) {
    return MulDiv(static_cast<int>(dips + 0.5f), static_cast<int>(dpi), 96);
}

float PxToDips(int px, UINT dpi) {
    return static_cast<float>(px) * 96.0f / static_cast<float>(dpi);
}

HFONT CreateEditFont(const std::wstring& family, UINT dpi, int pt = 10) {
    int height = -MulDiv(pt, static_cast<int>(dpi), 72);
    return CreateFontW(height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, family.c_str());
}

void RunModalLoop(HWND parent, HWND dlg) {
    EnableWindow(parent, FALSE);
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);

    MSG msg{};
    while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
}

struct HitItem {
    int id = 0;
    D2D1_RECT_F rect{};
};

// ─────────────────────────────────────────────────────────────────────────────
// Advanced Options Modal
// ─────────────────────────────────────────────────────────────────────────────
struct AdvDialogState {
    ThemeResources* theme = nullptr;
    AdvancedOptions* out = nullptr;
    AdvancedOptions staged;
    bool accepted = false;

    HWND hwnd = nullptr;
    UINT dpi = 96;
    D2DBackbuffer backbuffer;
    HBRUSH fieldBrush = nullptr;
    HFONT editFont = nullptr;

    HWND editEntry = nullptr;
    HWND editIcon = nullptr;
    HWND editPerms = nullptr;

    D2D1_RECT_F rEntryBox{};
    D2D1_RECT_F rIconBox{};
    D2D1_RECT_F rBrowseIcon{};
    D2D1_RECT_F rOrient{};
    D2D1_RECT_F rPermsBox{};
    D2D1_RECT_F rPermsMenu{};
    D2D1_RECT_F rChkOffline{};
    D2D1_RECT_F rChkSpa{};
    D2D1_RECT_F rChkLowMem{};
    D2D1_RECT_F rApply{};

    int hoverId = 0;
    int pressedId = 0;
};

constexpr int kAdvBrowseIcon = 1;
constexpr int kAdvOrient = 2;
constexpr int kAdvPermsMenu = 3;
constexpr int kAdvOffline = 4;
constexpr int kAdvSpa = 5;
constexpr int kAdvLowMem = 6;
constexpr int kAdvApply = 7;

void LayoutAdvDialog(AdvDialogState* s, int clientW, int clientH) {
    float w = PxToDips(clientW, s->dpi);
    (void)clientH;
    float pad = 20.0f;
    float right = w - pad;

    s->rEntryBox = D2D1::RectF(pad, 44.0f, right, 78.0f);
    s->rIconBox = D2D1::RectF(pad, 108.0f, right - 96.0f, 142.0f);
    s->rBrowseIcon = D2D1::RectF(right - 88.0f, 108.0f, right, 142.0f);
    s->rOrient = D2D1::RectF(pad, 172.0f, right, 206.0f);
    s->rPermsBox = D2D1::RectF(pad, 236.0f, right - 38.0f, 270.0f);
    s->rPermsMenu = D2D1::RectF(right - 34.0f, 236.0f, right, 270.0f);

    s->rChkOffline = D2D1::RectF(pad, 300.0f, right, 324.0f);
    s->rChkSpa = D2D1::RectF(pad, 330.0f, right, 354.0f);
    s->rChkLowMem = D2D1::RectF(pad, 360.0f, right, 384.0f);
    s->rApply = D2D1::RectF(right - 110.0f, 400.0f, right, 438.0f);

    auto placeEdit = [&](HWND edit, const D2D1_RECT_F& r) {
        if (!edit) return;
        int x = DipsToPx(r.left + 8.0f, s->dpi);
        int y = DipsToPx(r.top + 8.0f, s->dpi);
        int ew = std::max(20, DipsToPx((r.right - r.left) - 16.0f, s->dpi));
        int eh = std::max(16, DipsToPx((r.bottom - r.top) - 16.0f, s->dpi));
        MoveWindow(edit, x, y, ew, eh, TRUE);
    };
    placeEdit(s->editEntry, s->rEntryBox);
    placeEdit(s->editIcon, s->rIconBox);
    placeEdit(s->editPerms, s->rPermsBox);
}

int HitTestAdv(const AdvDialogState* s, float x, float y) {
    const HitItem items[] = {
        {kAdvBrowseIcon, s->rBrowseIcon},
        {kAdvOrient, s->rOrient},
        {kAdvPermsMenu, s->rPermsMenu},
        {kAdvOffline, s->rChkOffline},
        {kAdvSpa, s->rChkSpa},
        {kAdvLowMem, s->rChkLowMem},
        {kAdvApply, s->rApply},
    };
    for (const auto& it : items) {
        if (x >= it.rect.left && x <= it.rect.right && y >= it.rect.top && y <= it.rect.bottom) {
            return it.id;
        }
    }
    return 0;
}

void PaintAdvDialog(AdvDialogState* s, HDC targetDc) {
    RECT rc{};
    GetClientRect(s->hwnd, &rc);
    ID2D1DCRenderTarget* rt = s->backbuffer.Begin(
        s->theme->D2DFactory(), std::max<int>(1, rc.right), std::max<int>(1, rc.bottom), s->dpi);
    if (!rt) return;

    const Palette& c = s->theme->Colors();
    float w = PxToDips(rc.right, s->dpi);
    float pad = 20.0f;

    rt->Clear(c.panel.d2d);

    s->theme->DrawTextLine(rt, L"Start page (relative to website folder)", s->theme->BodyFont(),
                           D2D1::RectF(pad, 20.0f, w - pad, 42.0f), c.ink.d2d);
    s->theme->DrawRoundedBox(rt, s->rEntryBox, 6.0f, c.field.d2d,
                             GetFocus() == s->editEntry ? c.accent.d2d : c.line.d2d, 1.0f);

    s->theme->DrawTextLine(rt, L"Launcher icon (PNG)", s->theme->BodyFont(),
                           D2D1::RectF(pad, 84.0f, w - pad, 106.0f), c.ink.d2d);
    s->theme->DrawRoundedBox(rt, s->rIconBox, 6.0f, c.field.d2d,
                             GetFocus() == s->editIcon ? c.accent.d2d : c.line.d2d, 1.0f);
    s->theme->DrawButton(rt, ButtonVisual{
        s->rBrowseIcon, L"Browse", IconId::Folder, false, true,
        s->hoverId == kAdvBrowseIcon, s->pressedId == kAdvBrowseIcon
    });

    s->theme->DrawTextLine(rt, L"Screen orientation", s->theme->BodyFont(),
                           D2D1::RectF(pad, 148.0f, w - pad, 170.0f), c.ink.d2d);
    ButtonVisual orientBtn{};
    orientBtn.rect = s->rOrient;
    orientBtn.label = s->staged.orientation;
    orientBtn.dropdownStyle = true;
    orientBtn.hovered = (s->hoverId == kAdvOrient);
    s->theme->DrawButton(rt, orientBtn);

    s->theme->DrawTextLine(rt, L"Device permissions", s->theme->BodyFont(),
                           D2D1::RectF(pad, 212.0f, w - pad, 234.0f), c.ink.d2d);
    s->theme->DrawRoundedBox(rt, s->rPermsBox, 6.0f, c.field.d2d,
                             GetFocus() == s->editPerms ? c.accent.d2d : c.line.d2d, 1.0f);
    ButtonVisual permDrop{};
    permDrop.rect = s->rPermsMenu;
    permDrop.icon = IconId::ChevronDown;
    permDrop.hasIcon = true;
    permDrop.hovered = (s->hoverId == kAdvPermsMenu);
    permDrop.pressed = (s->pressedId == kAdvPermsMenu);
    s->theme->DrawButton(rt, permDrop);

    s->theme->DrawTextLine(rt, L"Use auto, none, or a comma-separated list.", s->theme->BodySmallFont(),
                           D2D1::RectF(pad, 274.0f, w - pad, 294.0f), c.muted.d2d);

    s->theme->DrawCheckbox(rt, s->rChkOffline, L"Build without Internet permission",
                           s->staged.offline, s->hoverId == kAdvOffline);
    s->theme->DrawCheckbox(rt, s->rChkSpa, L"Enable single-page app routing",
                           s->staged.spa, s->hoverId == kAdvSpa);
    s->theme->DrawCheckbox(rt, s->rChkLowMem, L"Use less memory when building",
                           s->staged.lowMemory, s->hoverId == kAdvLowMem);

    ButtonVisual applyBtn{};
    applyBtn.rect = s->rApply;
    applyBtn.label = L"Apply";
    applyBtn.primary = true;
    applyBtn.hovered = (s->hoverId == kAdvApply);
    applyBtn.pressed = (s->pressedId == kAdvApply);
    s->theme->DrawButton(rt, applyBtn);

    s->backbuffer.EndAndBlit(targetDc);
}

std::wstring GetEditText(HWND edit) {
    int len = GetWindowTextLengthW(edit);
    if (len <= 0) return L"";
    std::wstring buf(len + 1, L'\0');
    GetWindowTextW(edit, buf.data(), len + 1);
    buf.resize(len);
    return buf;
}

LRESULT CALLBACK AdvDialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* s = reinterpret_cast<AdvDialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            s = reinterpret_cast<AdvDialogState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
            s->hwnd = hwnd;
            s->dpi = GetDpiForWindow(hwnd);
            s->theme->ApplyWindowTitleBarTheme(hwnd);
            s->fieldBrush = CreateSolidBrush(s->theme->Colors().field.ref);
            s->editFont = CreateEditFont(s->theme->BodyFontName(), s->dpi, 10);

            auto mkEdit = [&](const std::wstring& initial) {
                HWND e = CreateWindowExW(0, L"EDIT", initial.c_str(),
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                    0, 0, 100, 22, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
                SendMessageW(e, WM_SETFONT, reinterpret_cast<WPARAM>(s->editFont), TRUE);
                return e;
            };
            s->editEntry = mkEdit(s->staged.entry);
            s->editIcon = mkEdit(s->staged.icon);
            s->editPerms = mkEdit(s->staged.permissions);

            RECT rc{};
            GetClientRect(hwnd, &rc);
            LayoutAdvDialog(s, rc.right, rc.bottom);
            return 0;
        }
        case WM_SIZE:
            if (s) {
                LayoutAdvDialog(s, LOWORD(lParam), HIWORD(lParam));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_CTLCOLOREDIT:
            if (s) {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                SetTextColor(hdc, s->theme->Colors().ink.ref);
                SetBkColor(hdc, s->theme->Colors().field.ref);
                return reinterpret_cast<LRESULT>(s->fieldBrush);
            }
            break;
        case WM_COMMAND:
            if (s && HIWORD(wParam) == EN_SETFOCUS) {
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (s && HIWORD(wParam) == EN_KILLFOCUS) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            break;
        case WM_MOUSEMOVE:
            if (s) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                float x = PxToDips(static_cast<short>(LOWORD(lParam)), s->dpi);
                float y = PxToDips(static_cast<short>(HIWORD(lParam)), s->dpi);
                int hit = HitTestAdv(s, x, y);
                if (hit != s->hoverId) {
                    s->hoverId = hit;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        case WM_MOUSELEAVE:
            if (s && s->hoverId != 0) {
                s->hoverId = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN:
            if (s) {
                float x = PxToDips(static_cast<short>(LOWORD(lParam)), s->dpi);
                float y = PxToDips(static_cast<short>(HIWORD(lParam)), s->dpi);
                s->pressedId = HitTestAdv(s, x, y);
                SetFocus(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONUP:
            if (s) {
                float x = PxToDips(static_cast<short>(LOWORD(lParam)), s->dpi);
                float y = PxToDips(static_cast<short>(HIWORD(lParam)), s->dpi);
                int hit = HitTestAdv(s, x, y);
                int down = s->pressedId;
                s->pressedId = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
                if (hit != 0 && hit == down) {
                    if (hit == kAdvBrowseIcon) {
                        std::wstring path;
                        if (BrowseForOpenFile(
                                hwnd,
                                L"Choose an app icon image",
                                L"Image files (*.png;*.jpg;*.jpeg;*.ico;*.webp;*.bmp;*.gif)\0*.png;*.jpg;*.jpeg;*.ico;*.webp;*.bmp;*.gif\0All files (*.*)\0*.*\0",
                                path)) {
                            std::wstring cacheDir = IconCacheDir();
                            std::wstring outPng = JoinPath(cacheDir, L"app_icon.png");
                            std::wstring outIco = JoinPath(cacheDir, L"app_icon.ico");
                            std::wstring err;
                            if (ConvertAnyImageToAppIcon(path, outPng, outIco, err)) {
                                SetWindowTextW(s->editIcon, outPng.c_str());
                            } else {
                                MessageBoxW(hwnd, err.c_str(), L"Icon conversion", MB_OK | MB_ICONERROR);
                            }
                        }
                    } else if (hit == kAdvOrient) {
                        HMENU menu = CreatePopupMenu();
                        const wchar_t* opts[] = {L"auto", L"portrait", L"landscape"};
                        for (int i = 0; i < 3; ++i) {
                            UINT flags = MF_STRING | (s->staged.orientation == opts[i] ? MF_CHECKED : 0);
                            AppendMenuW(menu, flags, 100 + i, opts[i]);
                        }
                        POINT pt{DipsToPx(s->rOrient.left, s->dpi), DipsToPx(s->rOrient.bottom, s->dpi)};
                        ClientToScreen(hwnd, &pt);
                        int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                                                 pt.x, pt.y, 0, hwnd, nullptr);
                        DestroyMenu(menu);
                        if (cmd >= 100 && cmd < 103) {
                            s->staged.orientation = opts[cmd - 100];
                            InvalidateRect(hwnd, nullptr, FALSE);
                        }
                    } else if (hit == kAdvPermsMenu) {
                        HMENU menu = CreatePopupMenu();
                        const wchar_t* opts[] = {
                            L"auto", L"none", L"camera", L"microphone", L"location", L"camera,microphone,location"
                        };
                        for (int i = 0; i < 6; ++i) {
                            AppendMenuW(menu, MF_STRING, 200 + i, opts[i]);
                        }
                        POINT pt{DipsToPx(s->rPermsBox.left, s->dpi), DipsToPx(s->rPermsBox.bottom, s->dpi)};
                        ClientToScreen(hwnd, &pt);
                        int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                                                 pt.x, pt.y, 0, hwnd, nullptr);
                        DestroyMenu(menu);
                        if (cmd >= 200 && cmd < 206) {
                            SetWindowTextW(s->editPerms, opts[cmd - 200]);
                        }
                    } else if (hit == kAdvOffline) {
                        s->staged.offline = !s->staged.offline;
                    } else if (hit == kAdvSpa) {
                        s->staged.spa = !s->staged.spa;
                    } else if (hit == kAdvLowMem) {
                        s->staged.lowMemory = !s->staged.lowMemory;
                    } else if (hit == kAdvApply) {
                        s->staged.entry = Trim(GetEditText(s->editEntry));
                        s->staged.icon = Trim(GetEditText(s->editIcon));
                        s->staged.permissions = Trim(GetEditText(s->editPerms));
                        *s->out = s->staged;
                        s->accepted = true;
                        DestroyWindow(hwnd);
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_PAINT:
            if (s) {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                PaintAdvDialog(s, hdc);
                EndPaint(hwnd, &ps);
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_DESTROY:
            if (s) {
                s->backbuffer.Reset();
                if (s->fieldBrush) { DeleteObject(s->fieldBrush); s->fieldBrush = nullptr; }
                if (s->editFont) { DeleteObject(s->editFont); s->editFont = nullptr; }
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ─────────────────────────────────────────────────────────────────────────────
// License Review Modal
// ─────────────────────────────────────────────────────────────────────────────
struct LicDialogState {
    ThemeResources* theme = nullptr;
    std::wstring terms;
    bool accepted = false;

    HWND hwnd = nullptr;
    UINT dpi = 96;
    D2DBackbuffer backbuffer;
    HBRUSH fieldBrush = nullptr;
    HFONT textFont = nullptr;
    HWND editTerms = nullptr;

    D2D1_RECT_F rBox{};
    D2D1_RECT_F rDecline{};
    D2D1_RECT_F rAccept{};
    int hoverId = 0;
    int pressedId = 0;
};

constexpr int kLicDecline = 1;
constexpr int kLicAccept = 2;

void LayoutLicDialog(LicDialogState* s, int clientW, int clientH) {
    float w = PxToDips(clientW, s->dpi);
    float h = PxToDips(clientH, s->dpi);
    float pad = 18.0f;
    s->rBox = D2D1::RectF(pad, pad, w - pad, h - 72.0f);
    s->rDecline = D2D1::RectF(pad, h - 54.0f, pad + 110.0f, h - 18.0f);
    s->rAccept = D2D1::RectF(w - pad - 180.0f, h - 54.0f, w - pad, h - 18.0f);
    if (s->editTerms) {
        MoveWindow(s->editTerms,
                   DipsToPx(s->rBox.left + 8.0f, s->dpi),
                   DipsToPx(s->rBox.top + 8.0f, s->dpi),
                   std::max(40, DipsToPx((s->rBox.right - s->rBox.left) - 16.0f, s->dpi)),
                   std::max(40, DipsToPx((s->rBox.bottom - s->rBox.top) - 16.0f, s->dpi)),
                   TRUE);
    }
}

int HitTestLic(const LicDialogState* s, float x, float y) {
    if (x >= s->rDecline.left && x <= s->rDecline.right && y >= s->rDecline.top && y <= s->rDecline.bottom) return kLicDecline;
    if (x >= s->rAccept.left && x <= s->rAccept.right && y >= s->rAccept.top && y <= s->rAccept.bottom) return kLicAccept;
    return 0;
}

void PaintLicDialog(LicDialogState* s, HDC targetDc) {
    RECT rc{};
    GetClientRect(s->hwnd, &rc);
    ID2D1DCRenderTarget* rt = s->backbuffer.Begin(
        s->theme->D2DFactory(), std::max<int>(1, rc.right), std::max<int>(1, rc.bottom), s->dpi);
    if (!rt) return;

    const Palette& c = s->theme->Colors();
    rt->Clear(c.panel.d2d);
    s->theme->DrawRoundedBox(rt, s->rBox, 8.0f, c.field.d2d, c.line.d2d, 1.0f);

    ButtonVisual dec{};
    dec.rect = s->rDecline;
    dec.label = L"Decline";
    dec.hovered = (s->hoverId == kLicDecline);
    dec.pressed = (s->pressedId == kLicDecline);
    s->theme->DrawButton(rt, dec);

    ButtonVisual acc{};
    acc.rect = s->rAccept;
    acc.label = L"Accept and continue";
    acc.primary = true;
    acc.hovered = (s->hoverId == kLicAccept);
    acc.pressed = (s->pressedId == kLicAccept);
    s->theme->DrawButton(rt, acc);

    s->backbuffer.EndAndBlit(targetDc);
}

LRESULT CALLBACK LicDialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* s = reinterpret_cast<LicDialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            s = reinterpret_cast<LicDialogState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
            s->hwnd = hwnd;
            s->dpi = GetDpiForWindow(hwnd);
            s->theme->ApplyWindowTitleBarTheme(hwnd);
            s->fieldBrush = CreateSolidBrush(s->theme->Colors().field.ref);
            s->textFont = CreateEditFont(s->theme->BodyFontName(), s->dpi, 10);

            // Normalize \n -> \r\n for Win32 multiline EDIT.
            std::wstring crlf;
            for (size_t i = 0; i < s->terms.size(); ++i) {
                if (s->terms[i] == L'\n' && (i == 0 || s->terms[i - 1] != L'\r')) crlf.push_back(L'\r');
                crlf.push_back(s->terms[i]);
            }
            s->editTerms = CreateWindowExW(0, L"EDIT", crlf.c_str(),
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                0, 0, 100, 100, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
            SendMessageW(s->editTerms, WM_SETFONT, reinterpret_cast<WPARAM>(s->textFont), TRUE);

            RECT rc{};
            GetClientRect(hwnd, &rc);
            LayoutLicDialog(s, rc.right, rc.bottom);
            return 0;
        }
        case WM_SIZE:
            if (s) {
                LayoutLicDialog(s, LOWORD(lParam), HIWORD(lParam));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
            if (s) {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                SetTextColor(hdc, s->theme->Colors().ink.ref);
                SetBkColor(hdc, s->theme->Colors().field.ref);
                return reinterpret_cast<LRESULT>(s->fieldBrush);
            }
            break;
        case WM_MOUSEMOVE:
            if (s) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                float x = PxToDips(static_cast<short>(LOWORD(lParam)), s->dpi);
                float y = PxToDips(static_cast<short>(HIWORD(lParam)), s->dpi);
                int hit = HitTestLic(s, x, y);
                if (hit != s->hoverId) {
                    s->hoverId = hit;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        case WM_LBUTTONDOWN:
            if (s) {
                float x = PxToDips(static_cast<short>(LOWORD(lParam)), s->dpi);
                float y = PxToDips(static_cast<short>(HIWORD(lParam)), s->dpi);
                s->pressedId = HitTestLic(s, x, y);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONUP:
            if (s) {
                float x = PxToDips(static_cast<short>(LOWORD(lParam)), s->dpi);
                float y = PxToDips(static_cast<short>(HIWORD(lParam)), s->dpi);
                int hit = HitTestLic(s, x, y);
                int down = s->pressedId;
                s->pressedId = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
                if (hit != 0 && hit == down) {
                    s->accepted = (hit == kLicAccept);
                    DestroyWindow(hwnd);
                }
            }
            return 0;
        case WM_CLOSE:
            if (s) s->accepted = false;
            DestroyWindow(hwnd);
            return 0;
        case WM_PAINT:
            if (s) {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                PaintLicDialog(s, hdc);
                EndPaint(hwnd, &ps);
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_DESTROY:
            if (s) {
                s->backbuffer.Reset();
                if (s->fieldBrush) { DeleteObject(s->fieldBrush); s->fieldBrush = nullptr; }
                if (s->textFont) { DeleteObject(s->textFont); s->textFont = nullptr; }
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void RegisterDialogClass(const wchar_t* name, WNDPROC proc) {
    static bool initialized = false;
    WNDCLASSEXW wc{};
    if (GetClassInfoExW(GetModuleHandleW(nullptr), name, &wc)) return;
    (void)initialized;
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = name;
    RegisterClassExW(&wc);
}

} // namespace

bool ShowAdvancedDialog(HWND parent, ThemeResources& theme, AdvancedOptions& options) {
    RegisterDialogClass(L"SanAdvDialog", AdvDialogProc);
    AdvDialogState state{};
    state.theme = &theme;
    state.out = &options;
    state.staged = options;

    UINT dpi = GetDpiForWindow(parent);
    RECT pr{};
    GetWindowRect(parent, &pr);
    int w = DipsToPx(540.0f, dpi);
    int h = DipsToPx(495.0f, dpi);
    int x = pr.left + ((pr.right - pr.left) - w) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - h) / 2;

    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"SanAdvDialog", L"Advanced options",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
        x, y, w, h, parent, nullptr, GetModuleHandleW(nullptr), &state);
    if (!dlg) return false;
    RunModalLoop(parent, dlg);
    return state.accepted;
}

bool ShowLicenseDialog(HWND parent, ThemeResources& theme, const std::wstring& terms) {
    RegisterDialogClass(L"SanLicDialog", LicDialogProc);
    LicDialogState state{};
    state.theme = &theme;
    state.terms = terms;

    UINT dpi = GetDpiForWindow(parent);
    RECT pr{};
    GetWindowRect(parent, &pr);
    int w = DipsToPx(690.0f, dpi);
    int h = DipsToPx(520.0f, dpi);
    int x = pr.left + ((pr.right - pr.left) - w) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - h) / 2;

    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"SanLicDialog", L"Review Android SDK package license",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_CLIPCHILDREN,
        x, y, w, h, parent, nullptr, GetModuleHandleW(nullptr), &state);
    if (!dlg) return false;
    RunModalLoop(parent, dlg);
    return state.accepted;
}

// ─────────────────────────────────────────────────────────────────────────────
// 1-Click Quick Setup Modal
// ─────────────────────────────────────────────────────────────────────────────
struct QuickDialogState {
    ThemeResources* theme = nullptr;
    QuickSetupParams* params = nullptr;
    QuickSetupAction action = QuickSetupAction::Cancel;

    HWND hwnd = nullptr;
    UINT dpi = 96;
    D2DBackbuffer backbuffer;
    HBRUSH fieldBrush = nullptr;
    HFONT editFont = nullptr;
    HWND editDest = nullptr;

    D2D1_RECT_F rDestBox{};
    D2D1_RECT_F rDestBrowse{};
    D2D1_RECT_F rReadLic{};
    D2D1_RECT_F rAcceptLic{};
    D2D1_RECT_F rScanBtn{};
    D2D1_RECT_F rManualBtn{};
    D2D1_RECT_F rInstallBtn{};

    int hoverId = 0;
    int pressedId = 0;
};

constexpr int kQuickBrowse = 1;
constexpr int kQuickReadLic = 2;
constexpr int kQuickAcceptLic = 3;
constexpr int kQuickScan = 4;
constexpr int kQuickManual = 5;
constexpr int kQuickInstall = 6;

void LayoutQuickDialog(QuickDialogState* s, int clientW, int clientH) {
    float w = PxToDips(clientW, s->dpi);
    float h = PxToDips(clientH, s->dpi);
    float pad = 22.0f;
    float right = w - pad;

    s->rDestBox = D2D1::RectF(pad, 206.0f, right - 94.0f, 240.0f);
    s->rDestBrowse = D2D1::RectF(right - 86.0f, 206.0f, right, 240.0f);
    s->rReadLic = D2D1::RectF(pad, 254.0f, pad + 196.0f, 288.0f);
    s->rAcceptLic = D2D1::RectF(pad, 298.0f, right, 326.0f);

    s->rScanBtn = D2D1::RectF(pad, h - 58.0f, pad + 148.0f, h - 20.0f);
    s->rManualBtn = D2D1::RectF(pad + 156.0f, h - 58.0f, pad + 292.0f, h - 20.0f);
    s->rInstallBtn = D2D1::RectF(right - 210.0f, h - 58.0f, right, h - 20.0f);

    if (s->editDest) {
        MoveWindow(s->editDest,
                   DipsToPx(s->rDestBox.left + 8.0f, s->dpi),
                   DipsToPx(s->rDestBox.top + 8.0f, s->dpi),
                   std::max(30, DipsToPx((s->rDestBox.right - s->rDestBox.left) - 16.0f, s->dpi)),
                   std::max(16, DipsToPx((s->rDestBox.bottom - s->rDestBox.top) - 16.0f, s->dpi)),
                   TRUE);
    }
}

int HitTestQuick(const QuickDialogState* s, float x, float y) {
    const HitItem items[] = {
        {kQuickBrowse, s->rDestBrowse},
        {kQuickReadLic, s->rReadLic},
        {kQuickAcceptLic, s->rAcceptLic},
        {kQuickScan, s->rScanBtn},
        {kQuickManual, s->rManualBtn},
        {kQuickInstall, s->rInstallBtn},
    };
    for (const auto& it : items) {
        if (x >= it.rect.left && x <= it.rect.right && y >= it.rect.top && y <= it.rect.bottom) {
            return it.id;
        }
    }
    return 0;
}

void PaintQuickDialog(QuickDialogState* s, HDC targetDc) {
    RECT rc{};
    GetClientRect(s->hwnd, &rc);
    ID2D1DCRenderTarget* rt = s->backbuffer.Begin(
        s->theme->D2DFactory(), std::max<int>(1, rc.right), std::max<int>(1, rc.bottom), s->dpi);
    if (!rt) return;

    const Palette& c = s->theme->Colors();
    float w = PxToDips(rc.right, s->dpi);
    float pad = 22.0f;
    float right = w - pad;

    rt->Clear(c.panel.d2d);

    s->theme->DrawIcon(rt, IconId::Rocket, D2D1::RectF(pad, 20.0f, pad + 28.0f, 48.0f), c.link.d2d, 1.9f);
    s->theme->DrawTextLine(rt, L"One-Click Android Tools Setup", s->theme->HeadingFont(),
                           D2D1::RectF(pad + 36.0f, 18.0f, right, 46.0f), c.ink.d2d);
    s->theme->DrawTextLine(
        rt,
        L"Downloads Java 17 & Android SDK 34 once, sets JAVA_HOME & ANDROID_HOME automatically.",
        s->theme->BodySmallFont(),
        D2D1::RectF(pad, 52.0f, right, 74.0f), c.muted.d2d);

    D2D1_RECT_F card{pad, 84.0f, right, 174.0f};
    s->theme->DrawRoundedBox(rt, card, 10.0f, c.field.d2d, c.line.d2d, 1.0f);

    double gb = static_cast<double>(s->params->hardware.totalRamMb) / 1024.0;
    wchar_t hwBuf[160]{};
    swprintf_s(hwBuf, L"System: %.1f GB RAM, %u CPU cores%s",
               gb, s->params->hardware.cpuCores,
               s->params->hardware.lowSpec ? L"  (Low-RAM Gradle tuning active)" : L"");
    s->theme->DrawTextLine(rt, hwBuf, s->theme->BodySmallBoldFont(),
                           D2D1::RectF(card.left + 12.0f, card.top + 8.0f, card.right - 12.0f, card.top + 30.0f),
                           c.ink.d2d);

    s->theme->DrawTextLine(rt,
                           s->params->hasJava ? L"Java 17 JDK: Ready" : L"Java 17 JDK: Missing (will download Temurin JDK 17)",
                           s->theme->BodySmallFont(),
                           D2D1::RectF(card.left + 12.0f, card.top + 34.0f, card.right - 12.0f, card.top + 56.0f),
                           s->params->hasJava ? c.success.d2d : c.warning.d2d);

    s->theme->DrawTextLine(rt,
                           s->params->hasSdk ? L"Android SDK 34: Ready" : L"Android SDK 34: Missing (will download Android SDK 34)",
                           s->theme->BodySmallFont(),
                           D2D1::RectF(card.left + 12.0f, card.top + 58.0f, card.right - 12.0f, card.top + 80.0f),
                           s->params->hasSdk ? c.success.d2d : c.warning.d2d);

    s->theme->DrawTextLine(rt, L"Install tools into folder", s->theme->BodyFont(),
                           D2D1::RectF(pad, 182.0f, right, 204.0f), c.ink.d2d);
    s->theme->DrawRoundedBox(rt, s->rDestBox, 6.0f, c.field.d2d,
                             GetFocus() == s->editDest ? c.accent.d2d : c.line.d2d, 1.0f);
    s->theme->DrawButton(rt, ButtonVisual{
        s->rDestBrowse, L"Browse", IconId::Folder, false, true,
        s->hoverId == kQuickBrowse, s->pressedId == kQuickBrowse
    });

    s->theme->DrawButton(rt, ButtonVisual{
        s->rReadLic, L"Read Android SDK license", IconId::External, false, true,
        s->hoverId == kQuickReadLic, s->pressedId == kQuickReadLic
    });
    s->theme->DrawCheckbox(rt, s->rAcceptLic,
                           L"I accept the Android SDK license & allow setting user env vars.",
                           s->params->acceptedLicense, s->hoverId == kQuickAcceptLic);

    s->theme->DrawButton(rt, ButtonVisual{
        s->rScanBtn, L"Scan PC (C:\\, D:\\)", IconId::Folder, true, true,
        s->hoverId == kQuickScan, s->pressedId == kQuickScan
    });
    s->theme->DrawButton(rt, ButtonVisual{
        s->rManualBtn, L"Manual setup", IconId::Settings, false, true,
        s->hoverId == kQuickManual, s->pressedId == kQuickManual
    });

    ButtonVisual go{};
    go.rect = s->rInstallBtn;
    go.label = s->params->buildAfterSetup ? L"Auto-Setup & Build" : L"Auto-Setup Tools";
    go.icon = IconId::Rocket;
    go.hasIcon = true;
    go.gradient = true;
    go.hovered = (s->hoverId == kQuickInstall);
    go.pressed = (s->pressedId == kQuickInstall);
    s->theme->DrawButton(rt, go);

    s->backbuffer.EndAndBlit(targetDc);
}

LRESULT CALLBACK QuickDialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* s = reinterpret_cast<QuickDialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            s = reinterpret_cast<QuickDialogState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
            s->hwnd = hwnd;
            s->dpi = GetDpiForWindow(hwnd);
            s->theme->ApplyWindowTitleBarTheme(hwnd);
            s->fieldBrush = CreateSolidBrush(s->theme->Colors().field.ref);
            s->editFont = CreateEditFont(s->theme->BodyFontName(), s->dpi, 10);

            s->editDest = CreateWindowExW(0, L"EDIT", s->params->destination.c_str(),
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                0, 0, 100, 22, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
            SendMessageW(s->editDest, WM_SETFONT, reinterpret_cast<WPARAM>(s->editFont), TRUE);

            RECT rc{};
            GetClientRect(hwnd, &rc);
            LayoutQuickDialog(s, rc.right, rc.bottom);
            return 0;
        }
        case WM_SIZE:
            if (s) {
                LayoutQuickDialog(s, LOWORD(lParam), HIWORD(lParam));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_CTLCOLOREDIT:
            if (s) {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                SetTextColor(hdc, s->theme->Colors().ink.ref);
                SetBkColor(hdc, s->theme->Colors().field.ref);
                return reinterpret_cast<LRESULT>(s->fieldBrush);
            }
            break;
        case WM_MOUSEMOVE:
            if (s) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                float x = PxToDips(static_cast<short>(LOWORD(lParam)), s->dpi);
                float y = PxToDips(static_cast<short>(HIWORD(lParam)), s->dpi);
                int hit = HitTestQuick(s, x, y);
                if (hit != s->hoverId) {
                    s->hoverId = hit;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        case WM_MOUSELEAVE:
            if (s && s->hoverId != 0) {
                s->hoverId = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN:
            if (s) {
                float x = PxToDips(static_cast<short>(LOWORD(lParam)), s->dpi);
                float y = PxToDips(static_cast<short>(HIWORD(lParam)), s->dpi);
                s->pressedId = HitTestQuick(s, x, y);
                SetFocus(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONUP:
            if (s) {
                float x = PxToDips(static_cast<short>(LOWORD(lParam)), s->dpi);
                float y = PxToDips(static_cast<short>(HIWORD(lParam)), s->dpi);
                int hit = HitTestQuick(s, x, y);
                int down = s->pressedId;
                s->pressedId = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
                if (hit != 0 && hit == down) {
                    if (hit == kQuickBrowse) {
                        std::wstring p;
                        if (BrowseForFolder(hwnd, L"Download missing tools to", p)) {
                            SetWindowTextW(s->editDest, p.c_str());
                        }
                    } else if (hit == kQuickReadLic) {
                        OpenExternalUrl(kAndroidLicenseUrl);
                    } else if (hit == kQuickAcceptLic) {
                        s->params->acceptedLicense = !s->params->acceptedLicense;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else if (hit == kQuickScan) {
                        s->params->destination = Trim(GetEditText(s->editDest));
                        s->action = QuickSetupAction::ScanPc;
                        DestroyWindow(hwnd);
                    } else if (hit == kQuickManual) {
                        s->params->destination = Trim(GetEditText(s->editDest));
                        s->action = QuickSetupAction::ManualPage;
                        DestroyWindow(hwnd);
                    } else if (hit == kQuickInstall) {
                        if (!s->params->hasSdk && !s->params->acceptedLicense) {
                            MessageBoxW(hwnd, L"Review and accept the Android SDK license to continue.",
                                        L"Android SDK license", MB_OK | MB_ICONINFORMATION);
                            return 0;
                        }
                        s->params->destination = Trim(GetEditText(s->editDest));
                        s->action = QuickSetupAction::AutoInstall;
                        DestroyWindow(hwnd);
                    }
                }
            }
            return 0;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_PAINT:
            if (s) {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                PaintQuickDialog(s, hdc);
                EndPaint(hwnd, &ps);
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_DESTROY:
            if (s) {
                s->backbuffer.Reset();
                if (s->fieldBrush) { DeleteObject(s->fieldBrush); s->fieldBrush = nullptr; }
                if (s->editFont) { DeleteObject(s->editFont); s->editFont = nullptr; }
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

QuickSetupAction ShowQuickSetupDialog(HWND parent, ThemeResources& theme, QuickSetupParams& params) {
    RegisterDialogClass(L"SanQuickSetupDialog", QuickDialogProc);
    QuickDialogState state{};
    state.theme = &theme;
    state.params = &params;

    UINT dpi = GetDpiForWindow(parent);
    RECT pr{};
    GetWindowRect(parent, &pr);
    int w = DipsToPx(580.0f, dpi);
    int h = DipsToPx(415.0f, dpi);
    int x = pr.left + ((pr.right - pr.left) - w) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - h) / 2;

    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"SanQuickSetupDialog", L"Android Build Tools Setup",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
        x, y, w, h, parent, nullptr, GetModuleHandleW(nullptr), &state);
    if (!dlg) return QuickSetupAction::Cancel;
    RunModalLoop(parent, dlg);
    return state.action;
}

// ─────────────────────────────────────────────────────────────────────────────
// App Icon Picker & Live Preview Modal
// ─────────────────────────────────────────────────────────────────────────────
struct IconDialogState {
    ThemeResources* theme = nullptr;
    AppIconDialogParams* params = nullptr;
    bool confirmed = false;

    HWND hwnd = nullptr;
    UINT dpi = 96;
    D2DBackbuffer backbuffer;
    ID2D1Bitmap* previewBmp = nullptr;
    std::wstring loadedBmpPath;

    D2D1_RECT_F rImportBtn{};
    D2D1_RECT_F rDefaultBtn{};
    D2D1_RECT_F rDoneBtn{};

    int hoverId = 0;
    int pressedId = 0;
};

constexpr int kIconDlgImport = 1;
constexpr int kIconDlgDefault = 2;
constexpr int kIconDlgDone = 3;

void LayoutIconDialog(IconDialogState* s, int clientW, int clientH) {
    float w = PxToDips(clientW, s->dpi);
    float h = PxToDips(clientH, s->dpi);
    float pad = 22.0f;
    float right = w - pad;

    s->rImportBtn = D2D1::RectF(pad + 150.0f, 128.0f, right, 164.0f);
    s->rDefaultBtn = D2D1::RectF(pad + 150.0f, 174.0f, right, 210.0f);
    s->rDoneBtn = D2D1::RectF(right - 170.0f, h - 56.0f, right, h - 18.0f);
}

int HitTestIconDlg(const IconDialogState* s, float x, float y) {
    const HitItem items[] = {
        {kIconDlgImport, s->rImportBtn},
        {kIconDlgDefault, s->rDefaultBtn},
        {kIconDlgDone, s->rDoneBtn},
    };
    for (const auto& it : items) {
        if (x >= it.rect.left && x <= it.rect.right && y >= it.rect.top && y <= it.rect.bottom) {
            return it.id;
        }
    }
    return 0;
}

void PaintIconDialog(IconDialogState* s, HDC targetDc) {
    RECT rc{};
    GetClientRect(s->hwnd, &rc);
    ID2D1DCRenderTarget* rt = s->backbuffer.Begin(
        s->theme->D2DFactory(), std::max<int>(1, rc.right), std::max<int>(1, rc.bottom), s->dpi);
    if (!rt) return;

    std::wstring desired = s->params->usingDefault ? s->params->defaultPngPath : s->params->customPngPath;
    if (!desired.empty() && desired != s->loadedBmpPath) {
        if (s->previewBmp) { s->previewBmp->Release(); s->previewBmp = nullptr; }
        s->previewBmp = s->theme->LoadSquareBitmapFromFile(rt, desired, 128);
        s->loadedBmpPath = desired;
    }

    const Palette& c = s->theme->Colors();
    float w = PxToDips(rc.right, s->dpi);
    float pad = 22.0f;
    float right = w - pad;

    rt->Clear(c.panel.d2d);

    s->theme->DrawIcon(rt, IconId::Package, D2D1::RectF(pad, 20.0f, pad + 26.0f, 46.0f), c.link.d2d, 1.9f);
    s->theme->DrawTextLine(rt, L"Choose App Icon", s->theme->HeadingFont(),
                           D2D1::RectF(pad + 34.0f, 18.0f, right, 46.0f), c.ink.d2d);
    s->theme->DrawTextLine(
        rt,
        L"Import any image (PNG, JPG, ICO, WebP, BMP) — converted automatically to PNG & .ICO.",
        s->theme->BodySmallFont(),
        D2D1::RectF(pad, 50.0f, right, 72.0f), c.muted.d2d);

    // Launcher preview tile on left
    D2D1_RECT_F card{pad, 86.0f, pad + 132.0f, 246.0f};
    s->theme->DrawRoundedBox(rt, card, 14.0f, c.field.d2d, c.line.d2d, 1.0f);

    D2D1_RECT_F iconBox{card.left + 20.0f, card.top + 18.0f, card.left + 112.0f, card.top + 110.0f};
    s->theme->DrawRoundedBox(rt, iconBox, 20.0f, c.surface.d2d, c.line.d2d, 1.0f);
    if (s->previewBmp) {
        rt->DrawBitmap(s->previewBmp, iconBox);
    }
    std::wstring previewLabel = s->params->appName.empty() ? L"My Web App" : s->params->appName;
    s->theme->DrawTextLine(rt, previewLabel, s->theme->BodySmallBoldFont(),
                           D2D1::RectF(card.left + 8.0f, iconBox.bottom + 8.0f, card.right - 8.0f, card.bottom - 10.0f),
                           c.ink.d2d, DWRITE_TEXT_ALIGNMENT_CENTER);

    // Right side status + buttons
    s->theme->DrawTextLine(rt,
                           s->params->usingDefault ? L"Using default SanStudio icon" : L"Custom icon converted (PNG + .ICO)",
                           s->theme->BodyBoldFont(),
                           D2D1::RectF(pad + 150.0f, 86.0f, right, 108.0f),
                           s->params->usingDefault ? c.ink.d2d : c.success.d2d);
    s->theme->DrawTextLine(rt,
                           s->params->usingDefault ? L"desktop_assets\\default-app-icon.png" : s->params->sourceLabel,
                           s->theme->BodySmallFont(),
                           D2D1::RectF(pad + 150.0f, 106.0f, right, 124.0f), c.muted.d2d);

    s->theme->DrawButton(rt, ButtonVisual{
        s->rImportBtn, L"Import image (PNG / JPG / ICO...)", IconId::Folder, true, true,
        s->hoverId == kIconDlgImport, s->pressedId == kIconDlgImport
    });
    s->theme->DrawButton(rt, ButtonVisual{
        s->rDefaultBtn, L"Use default SanStudio icon", IconId::Check, true, !s->params->usingDefault,
        s->hoverId == kIconDlgDefault, s->pressedId == kIconDlgDefault
    });

    ButtonVisual done{};
    done.rect = s->rDoneBtn;
    done.label = L"Use this icon";
    done.icon = IconId::Check;
    done.hasIcon = true;
    done.gradient = true;
    done.hovered = (s->hoverId == kIconDlgDone);
    done.pressed = (s->pressedId == kIconDlgDone);
    s->theme->DrawButton(rt, done);

    s->backbuffer.EndAndBlit(targetDc);
}

LRESULT CALLBACK IconDialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* s = reinterpret_cast<IconDialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            s = reinterpret_cast<IconDialogState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
            s->hwnd = hwnd;
            s->dpi = GetDpiForWindow(hwnd);
            s->theme->ApplyWindowTitleBarTheme(hwnd);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            LayoutIconDialog(s, rc.right, rc.bottom);
            return 0;
        }
        case WM_SIZE:
            if (s) {
                LayoutIconDialog(s, LOWORD(lParam), HIWORD(lParam));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_MOUSEMOVE:
            if (s) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                float x = PxToDips(static_cast<short>(LOWORD(lParam)), s->dpi);
                float y = PxToDips(static_cast<short>(HIWORD(lParam)), s->dpi);
                int hit = HitTestIconDlg(s, x, y);
                if (hit != s->hoverId) {
                    s->hoverId = hit;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        case WM_MOUSELEAVE:
            if (s && s->hoverId != 0) {
                s->hoverId = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN:
            if (s) {
                float x = PxToDips(static_cast<short>(LOWORD(lParam)), s->dpi);
                float y = PxToDips(static_cast<short>(HIWORD(lParam)), s->dpi);
                s->pressedId = HitTestIconDlg(s, x, y);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONUP:
            if (s) {
                float x = PxToDips(static_cast<short>(LOWORD(lParam)), s->dpi);
                float y = PxToDips(static_cast<short>(HIWORD(lParam)), s->dpi);
                int hit = HitTestIconDlg(s, x, y);
                int down = s->pressedId;
                s->pressedId = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
                if (hit != 0 && hit == down) {
                    if (hit == kIconDlgImport) {
                        std::wstring picked;
                        if (BrowseForOpenFile(
                                hwnd,
                                L"Choose an app icon image",
                                L"Image files (*.png;*.jpg;*.jpeg;*.ico;*.webp;*.bmp;*.gif)\0*.png;*.jpg;*.jpeg;*.ico;*.webp;*.bmp;*.gif\0All files (*.*)\0*.*\0",
                                picked)) {
                            std::wstring cacheDir = IconCacheDir();
                            std::wstring outPng = JoinPath(cacheDir, L"app_icon.png");
                            std::wstring outIco = JoinPath(cacheDir, L"app_icon.ico");
                            std::wstring err;
                            if (ConvertAnyImageToAppIcon(picked, outPng, outIco, err)) {
                                s->params->customPngPath = outPng;
                                s->params->customIcoPath = outIco;
                                s->params->sourceLabel = FileNameOnly(picked);
                                s->params->usingDefault = false;
                                s->loadedBmpPath.clear();
                                InvalidateRect(hwnd, nullptr, FALSE);
                            } else {
                                MessageBoxW(hwnd, err.c_str(), L"Icon conversion", MB_OK | MB_ICONERROR);
                            }
                        }
                    } else if (hit == kIconDlgDefault) {
                        s->params->usingDefault = true;
                        s->params->customPngPath.clear();
                        s->params->customIcoPath.clear();
                        s->params->sourceLabel.clear();
                        s->loadedBmpPath.clear();
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else if (hit == kIconDlgDone) {
                        s->confirmed = true;
                        DestroyWindow(hwnd);
                    }
                }
            }
            return 0;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_PAINT:
            if (s) {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                PaintIconDialog(s, hdc);
                EndPaint(hwnd, &ps);
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_DESTROY:
            if (s) {
                if (s->previewBmp) { s->previewBmp->Release(); s->previewBmp = nullptr; }
                s->backbuffer.Reset();
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool ShowAppIconDialog(HWND parent, ThemeResources& theme, AppIconDialogParams& params) {
    RegisterDialogClass(L"SanAppIconDialog", IconDialogProc);
    IconDialogState state{};
    state.theme = &theme;
    state.params = &params;

    UINT dpi = GetDpiForWindow(parent);
    RECT pr{};
    GetWindowRect(parent, &pr);
    int w = DipsToPx(560.0f, dpi);
    int h = DipsToPx(340.0f, dpi);
    int x = pr.left + ((pr.right - pr.left) - w) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - h) / 2;

    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"SanAppIconDialog", L"App Icon & Preview",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
        x, y, w, h, parent, nullptr, GetModuleHandleW(nullptr), &state);
    if (!dlg) return false;
    RunModalLoop(parent, dlg);
    return state.confirmed;
}

} // namespace san
