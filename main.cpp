// ============================================================================
//  ProcCmdLine —— 进程命令行查看器
//  纯 Win32 API + GDI+ 自绘，无第三方框架；CMake 构建。
//
//  功能：
//    · 枚举全部进程的完整命令行（WMI Win32_Process，后台线程执行）
//    · 关键字模糊过滤（进程名 / 命令行），输入即过滤
//    · 只匹配进程名、拆分参数、高亮关键字三个开关
//    · 结果直接显示在 Memo（RichEdit）区域，关键字高亮
//    · 一键复制、以管理员身份重启（提权后能看到 SYSTEM 进程命令行）
// ============================================================================

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <dwmapi.h>
#include <richedit.h>
#include <shellapi.h>
#include <objbase.h>
#include <rpc.h>
#include <wbemidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include <cwchar>
#include <cwctype>

using namespace Gdiplus;

// ---------------------------------------------------------------- 常量 / 主题
// 淡紫色主题
static const Color kBg        (255, 245, 240, 250);
static const Color kHeaderTop (255, 112,  79, 156);
static const Color kHeaderBot (255, 176, 148, 218);
static const Color kAccent    (255, 124,  80, 161);
static const Color kAccentDim (255, 165, 132, 208);
static const Color kCard      (255, 255, 255, 255);
static const Color kCardLine  (255, 228, 214, 242);
static const Color kText      (255,  58,  46,  72);
static const Color kTextDim   (255, 143, 128, 163);
static const Color kMemoBg    (255, 253, 252, 255);
static const Color kHilite    (255, 238, 227, 250);

// ---------------------------------------------------------------- 语言 / 文案
// 所有界面文字都从这里取，切换语言只需改 g_lang 再重建界面。
enum Lang { LANG_ZH = 0, LANG_EN = 1 };

struct Strings {
    const wchar_t* appTitle;
    const wchar_t* subtitle;
    const wchar_t* searchCue;

    const wchar_t* btnRefresh;
    const wchar_t* btnRefreshing;
    const wchar_t* btnCopy;
    const wchar_t* btnAdmin;
    const wchar_t* btnElevated;

    const wchar_t* tgNameOnly;
    const wchar_t* tgSplit;
    const wchar_t* tgHilite;

    const wchar_t* footHint;
    const wchar_t* brand;
    const wchar_t* brandSub;

    // 状态栏
    const wchar_t* stReady;
    const wchar_t* stBusy;
    const wchar_t* stNoData;
    const wchar_t* stCopied;
    const wchar_t* stWmiFail;
    const wchar_t* stElevFail;
    const wchar_t* countsFmt;     // %zu / %d / %llu
    const wchar_t* notElevated;

    // Memo 内容
    const wchar_t* memoUnreadable;
    const wchar_t* memoEnumerating;
    const wchar_t* memoEmpty;
    const wchar_t* memoNoMatch;

    // 托盘
    const wchar_t* trayShow;
    const wchar_t* trayRefresh;
    const wchar_t* trayExit;
    const wchar_t* trayBalloonTitle;
    const wchar_t* trayBalloonText;

    const wchar_t* uiFont;
};

static const Strings kStrZh = {
    L"进程命令行查看器",
    L"Win32 · CMake · WMI 枚举 · 输入关键字即时过滤",
    L"输入关键字，例如 supertank",

    L"查询", L"枚举中…", L"复制", L"以管理员运行", L"已提权",

    L"只匹配进程名", L"拆分参数", L"高亮关键字",

    L"Ctrl+C 复制当前结果", L"随遇而安 出品", L"QQ 168751",

    L"就绪", L"正在枚举进程…", L"尚无数据，点击「查询」开始", L"已复制到剪贴板",
    L"WMI 查询失败（服务可能被禁用）", L"提权被取消或失败",
    L"共 %zu 个进程 · 命中 %d 个 · 耗时 %llu ms",
    L"  ·  未提权，部分进程命令行不可读",

    L"     （不可读，需管理员权限）",
    L"(正在枚举进程…)",
    L"(没有可显示的进程)",
    L"(没有匹配的进程)",

    L"显示窗口", L"重新查询", L"退出",
    L"仍在后台运行", L"程序已最小化到托盘，双击图标可恢复。",

    L"Microsoft YaHei UI",
};

static const Strings kStrEn = {
    L"Process Command Line Viewer",
    L"Win32 · CMake · WMI enumeration · type to filter instantly",
    L"Type a keyword, e.g. supertank",

    L"Refresh", L"Scanning…", L"Copy", L"Run as admin", L"Elevated",

    L"Process name only", L"Split arguments", L"Highlight keyword",

    L"Ctrl+C copies current result", L"Made by 随遇而安", L"QQ 168751",

    L"Ready", L"Enumerating processes…", L"No data yet — click Refresh to start",
    L"Copied to clipboard",
    L"WMI query failed (service may be disabled)", L"Elevation cancelled or failed",
    L"%zu processes · %d matched · %llu ms",
    L"  ·  not elevated, some command lines are unreadable",

    L"     (unreadable, admin rights required)",
    L"(enumerating processes…)",
    L"(nothing to display)",
    L"(no matching process)",

    L"Show window", L"Refresh", L"Exit",
    L"Still running", L"Minimized to the tray — double-click the icon to restore.",

    L"Segoe UI",
};

static Lang g_lang = LANG_ZH;
static const Strings& T() { return g_lang == LANG_EN ? kStrEn : kStrZh; }

// ---------------------------------------------------------------- 控件 ID
enum : int {
    ID_BTN_REFRESH = 100,
    ID_BTN_COPY,
    ID_BTN_ADMIN,
    ID_TG_NAMEONLY,
    ID_TG_SPLIT,
    ID_TG_HILITE,
    ID_LANG_ZH,
    ID_LANG_EN,
};

// 托盘菜单
enum : int {
    ID_MENU_SHOW    = 200,
    ID_MENU_REFRESH = 201,
    ID_MENU_EXIT    = 202,
};

enum : UINT {
    WM_APP_RESULTS = WM_APP + 1,
    WM_APP_RENDER  = WM_APP + 2,
    WM_APP_TRAY    = WM_APP + 3,
    TID_FILTER     = 1,
    TID_TOAST      = 2,
};

// 资源 ID（见 app.rc）
#define IDI_APPICON 101

// ---------------------------------------------------------------- 数据结构
struct ProcEntry {
    DWORD        pid = 0;
    DWORD        ppid = 0;
    std::wstring name;
    std::wstring cmd;
};

struct ResultPayload {
    std::vector<ProcEntry> items;
    ULONGLONG              elapsedMs = 0;
    bool                   ok = false;
};

struct Hotspot {
    RECT rc{};
    int  id = 0;
    bool toggle = false;
};

// 后台渲染结果：整篇 RTF 一次生成，UI 线程只做一次 EM_STREAMIN
struct RenderResult {
    std::string rtf;
    int         matched = 0;
    unsigned    gen = 0;
};

// ---------------------------------------------------------------- 全局状态
static HINSTANCE g_hInst = nullptr;
static HWND      g_hwnd = nullptr;
static HWND      g_hSearch = nullptr;
static HWND      g_hMemo = nullptr;
static HBRUSH    g_brWhite = nullptr;

static int  g_dpi = 96;
static UINT g_hover = 0;
static UINT g_pressed = 0;

static Font* g_fUI = nullptr;
static Font* g_fUIBold = nullptr;
static Font* g_fSmall = nullptr;
static Font* g_fTitle = nullptr;
static Font* g_fSub = nullptr;
static Font* g_fMono = nullptr;
static Font* g_fIcon = nullptr;

// 进程列表用 shared_ptr 快照，工作线程读取期间主线程替换也不会出问题
static std::shared_ptr<const std::vector<ProcEntry>> g_all;
static std::vector<Hotspot>   g_hots;
static std::atomic<unsigned>  g_renderGen{ 0 };

static RECT g_rcSearchCard{};
static RECT g_rcMemoCard{};
static RECT g_rcLangPill{};

// 状态栏内容用「类型 + 参数」保存，切换语言时能立刻重新生成
enum StatusKind { ST_READY, ST_BUSY, ST_NO_DATA, ST_COUNTS, ST_COPIED, ST_WMI_FAIL, ST_ELEV_FAIL };
static StatusKind g_statusKind = ST_READY;
static int        g_statusMatched = 0;

static UINT_PTR     g_toastTimer = 0;
static bool         g_elevated = false;

static bool g_nameOnly = false;
static bool g_split    = false;
static bool g_hilite   = true;

static std::atomic<bool> g_busy{ false };
static std::atomic<bool> g_alive{ false };

static ULONGLONG g_queryMs = 0;

// 托盘
static NOTIFYICONDATAW g_nid{};
static bool            g_trayAdded = false;
static HICON           g_hIconBig  = nullptr;
static HICON           g_hIconSmall = nullptr;
static bool            g_inTray = false;
static bool            g_balloonShown = false;
static RECT            g_normalRect{};

// ---------------------------------------------------------------- 小工具
static inline int S(int v) { return MulDiv(v, g_dpi, 96); }
static inline float SF(float v) { return v * (float) g_dpi / 96.0f; }

static bool ContainsNoCase(const std::wstring& hay, const std::wstring& needle)
{
    if (needle.empty()) return true;
    if (needle.size() > hay.size()) return false;
    auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
                          [](wchar_t a, wchar_t b) { return towlower(a) == towlower(b); });
    return it != hay.end();
}

static void Rects(RECT& r, int l, int t, int rr, int b) { r = RECT{ l, t, rr, b }; }

// ---------------------------------------------------------------- 语言设置持久化
// 存 HKCU\Software\SuiYuErAn\ProcCmdLine，值 "Lang" = "zh" / "en"；
// 没有这个值（首次运行）就按系统 UI 语言判断。
static const wchar_t* kRegKey = L"Software\\SuiYuErAn\\ProcCmdLine";

static bool SystemIsChinese()
{
    LANGID id = GetUserDefaultUILanguage();
    return (id & 0xFF) == 0x04;   // LANG_CHINESE
}

static void LoadLangSetting()
{
    DWORD type = 0;
    wchar_t buf[16]{};
    DWORD cb = sizeof(buf) - sizeof(wchar_t);
    if (RegGetValueW(HKEY_CURRENT_USER, kRegKey, L"Lang", RRF_RT_REG_SZ,
                     &type, buf, &cb) == ERROR_SUCCESS) {
        g_lang = (buf[0] == L'e' || buf[0] == L'E') ? LANG_EN : LANG_ZH;
        return;
    }
    g_lang = SystemIsChinese() ? LANG_ZH : LANG_EN;
}

static void SaveLangSetting()
{
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegKey, 0, nullptr, 0, KEY_SET_VALUE,
                        nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    const wchar_t* v = (g_lang == LANG_EN) ? L"en" : L"zh";
    RegSetValueExW(k, L"Lang", 0, REG_SZ, (const BYTE*) v,
                   (DWORD) ((wcslen(v) + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
}

// 状态栏文字由「类型 + 参数」现算，切语言时直接刷新
static std::wstring StatusText()
{
    const Strings& s = T();
    wchar_t buf[512]{};
    switch (g_statusKind) {
    case ST_BUSY:      return s.stBusy;
    case ST_NO_DATA:   return s.stNoData;
    case ST_COPIED:    return s.stCopied;
    case ST_WMI_FAIL:  return s.stWmiFail;
    case ST_ELEV_FAIL: return s.stElevFail;
    case ST_COUNTS: {
        if (g_busy) return s.stBusy;
        if (!g_all || g_all->empty()) return s.stNoData;
        swprintf_s(buf, s.countsFmt, g_all->size(), g_statusMatched, g_queryMs);
        std::wstring out = buf;
        if (!g_elevated) out += s.notElevated;
        return out;
    }
    case ST_READY:
    default:           return s.stReady;
    }
}

static void SetStatus(StatusKind k, int matched = 0)
{
    g_statusKind = k;
    g_statusMatched = matched;
}

static void AddRoundRect(GraphicsPath& path, const RectF& r, float rad)
{
    float d = rad * 2.0f;
    if (d > r.Width)  d = r.Width;
    if (d > r.Height) d = r.Height;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static RectF ToRectF(const RECT& r)
{
    return RectF((REAL) r.left, (REAL) r.top,
                 (REAL) (r.right - r.left), (REAL) (r.bottom - r.top));
}

// ---------------------------------------------------------------- 字体
static void DeleteFonts()
{
    delete g_fUI;      g_fUI = nullptr;
    delete g_fUIBold;  g_fUIBold = nullptr;
    delete g_fSmall;   g_fSmall = nullptr;
    delete g_fTitle;   g_fTitle = nullptr;
    delete g_fSub;     g_fSub = nullptr;
    delete g_fMono;    g_fMono = nullptr;
    delete g_fIcon;    g_fIcon = nullptr;
}

static void CreateFonts()
{
    DeleteFonts();
    const wchar_t* ui   = T().uiFont;
    const wchar_t* mono = L"Consolas";

    g_fUI     = new Font(ui,   SF(13.0f), FontStyleRegular,  UnitPixel);
    g_fUIBold = new Font(ui,   SF(13.0f), FontStyleBold,     UnitPixel);
    g_fSmall  = new Font(ui,   SF(12.0f), FontStyleRegular,  UnitPixel);
    g_fTitle  = new Font(ui,   SF(21.0f), FontStyleBold,     UnitPixel);
    g_fSub    = new Font(ui,   SF(12.0f), FontStyleRegular,  UnitPixel);
    g_fMono   = new Font(mono, SF(14.0f), FontStyleRegular,  UnitPixel);
    g_fIcon   = new Font(mono, SF(17.0f), FontStyleBold,     UnitPixel);
}

static HFONT MakeGdiFont(int px, bool bold, const wchar_t* face)
{
    LOGFONTW lf{};
    lf.lfHeight = -px;
    lf.lfWeight = bold ? FW_BOLD : FW_NORMAL;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcsncpy_s(lf.lfFaceName, face, _TRUNCATE);
    return CreateFontIndirectW(&lf);
}

// ---------------------------------------------------------------- 布局
static int HeaderHeight() { return S(80); }

static void RebuildHotspots(int W, int H)
{
    g_hots.clear();

    int pad  = S(24);
    int y    = HeaderHeight() + S(16);
    int btnH = S(40);
    int gap  = S(10);

    const Strings& s = T();
    HDC hdc = GetDC(nullptr);
    Graphics mg(hdc);

    // 按钮宽度跟着文字长度走（中英文长度差很大）
    auto btnW = [&](const wchar_t* text, int minW) {
        RectF b;
        mg.MeasureString(text, -1, g_fUI, PointF(0, 0), nullptr, &b);
        int w = (int) (b.Width + 0.5f) + S(36);
        return w < minW ? minW : w;
    };

    int wAdmin   = btnW(g_elevated ? s.btnElevated : s.btnAdmin, S(96));
    int wCopy    = btnW(s.btnCopy, S(76));
    int wRefresh = btnW(g_busy ? s.btnRefreshing : s.btnRefresh, S(84));

    int right = W - pad;

    RECT rcAdmin{};   Rects(rcAdmin,   right - wAdmin,          y, right, y + btnH); right = rcAdmin.left - gap;
    RECT rcCopy{};    Rects(rcCopy,    right - wCopy,           y, right, y + btnH); right = rcCopy.left - gap;
    RECT rcRefresh{}; Rects(rcRefresh, right - wRefresh,        y, right, y + btnH); right = rcRefresh.left - S(12);

    g_rcSearchCard = RECT{ pad, y, right, y + btnH };

    g_hots.push_back({ rcRefresh, ID_BTN_REFRESH, false });
    g_hots.push_back({ rcCopy,    ID_BTN_COPY,    false });
    g_hots.push_back({ rcAdmin,   ID_BTN_ADMIN,   false });

    // 开关行
    int ty = y + btnH + S(16);
    int box = S(18);
    int cx = pad;

    struct { int id; const wchar_t* label; bool on; } items[] = {
        { ID_TG_NAMEONLY, s.tgNameOnly, g_nameOnly },
        { ID_TG_SPLIT,    s.tgSplit,    g_split    },
        { ID_TG_HILITE,   s.tgHilite,   g_hilite   },
    };

    for (auto& it : items) {
        RectF bound;
        mg.MeasureString(it.label, -1, g_fUI, PointF(0, 0), nullptr, &bound);
        int lw = (int) (bound.Width + 0.5f) + S(2);
        RECT rc{ cx, ty - S(5), cx + box + S(8) + lw, ty + box + S(5) };
        g_hots.push_back({ rc, it.id, true });
        cx = rc.right + S(26);
    }
    ReleaseDC(nullptr, hdc);

    // 右下角语言切换（分段胶囊：中 | EN）
    {
        int segW = S(40), pillH = S(22);
        int px = W - S(26) - segW * 2;
        int py = H - S(30) + (S(22) - pillH) / 2;
        if (py < H - S(32)) py = H - S(32);
        RECT z1{ px, py, px + segW, py + pillH };
        RECT z2{ px + segW, py, px + segW * 2, py + pillH };
        g_hots.push_back({ z1, ID_LANG_ZH, false });
        g_hots.push_back({ z2, ID_LANG_EN, false });
        g_rcLangPill = RECT{ px, py, px + segW * 2, py + pillH };
    }
}

static void LayoutChildren(HWND hwnd)
{
    RECT rc{}; GetClientRect(hwnd, &rc);
    int W = rc.right, H = rc.bottom;

    RebuildHotspots(W, H);

    // 搜索框
    int ix = g_rcSearchCard.left + S(38);
    int iy = g_rcSearchCard.top + S(9);
    int iw = g_rcSearchCard.right - S(14) - ix;
    int ih = g_rcSearchCard.bottom - g_rcSearchCard.top - S(18);
    if (iw < S(40)) iw = S(40);
    MoveWindow(g_hSearch, ix, iy, iw, ih, TRUE);

    // Memo 卡片
    int top    = g_rcSearchCard.bottom + S(16) + S(18) + S(14);
    int bottom = H - S(36);
    if (bottom < top + S(60)) bottom = top + S(60);
    g_rcMemoCard = RECT{ S(24), top, W - S(24), bottom };

    RECT m = g_rcMemoCard;
    InflateRect(&m, -S(1), -S(1));
    MoveWindow(g_hMemo, m.left + S(12), m.top + S(10),
               (m.right - m.left) - S(24), (m.bottom - m.top) - S(20), TRUE);
}

// ---------------------------------------------------------------- 绘制：按钮 / 开关
static void DrawButton(Graphics& g, const RECT& rc, const wchar_t* text,
                       bool primary, bool hot, bool down)
{
    GraphicsPath path;
    AddRoundRect(path, ToRectF(rc), SF(9.0f));

    if (primary) {
        Color c1 = down ? Color(255, 108, 68, 143)
                  : hot  ? Color(255, 142, 100, 182)
                         : Color(255, 124, 80, 161);
        Color c2 = down ? Color(255, 124, 80, 161)
                  : hot  ? Color(255, 160, 120, 200)
                         : Color(255, 145, 108, 190);
        RectF r = ToRectF(rc);
        LinearGradientBrush br(PointF(r.X, r.Y), PointF(r.X, r.Y + r.Height + 1.0f), c1, c2);
        g.FillPath(&br, &path);
    } else {
        SolidBrush fill(Color(255, 255, 255, 255));
        g.FillPath(&fill, &path);
        Pen pen(hot ? kAccent : kAccentDim, SF(1.4f));
        g.DrawPath(&pen, &path);
    }

    SolidBrush txt(primary ? Color(255, 255, 255, 255) : kAccent);
    StringFormat sf;
    sf.SetAlignment(StringAlignmentCenter);
    sf.SetLineAlignment(StringAlignmentCenter);
    sf.SetFormatFlags(StringFormatFlagsNoWrap);
    g.DrawString(text, -1, g_fUI, ToRectF(rc), &sf, &txt);
}

static void DrawToggle(Graphics& g, const RECT& rcHot, int boxSize, bool on,
                       const wchar_t* label, bool hot)
{
    int boxTop = rcHot.top + S(5);
    RectF box((REAL) rcHot.left, (REAL) boxTop, (REAL) boxSize, (REAL) boxSize);

    GraphicsPath path;
    AddRoundRect(path, box, SF(5.0f));

    if (on) {
        Color c1(255, 132, 88, 172), c2(255, 166, 130, 208);
        LinearGradientBrush br(PointF(box.X, box.Y), PointF(box.X, box.Y + box.Height), c1, c2);
        g.FillPath(&br, &path);
        Pen pen(Color(255, 255, 255, 255), SF(2.2f));
        pen.SetLineCap(LineCapRound, LineCapRound, DashCapFlat);
        REAL w = box.Width;
        PointF pts[3] = {
            { box.X + w * 0.26f, box.Y + w * 0.53f },
            { box.X + w * 0.44f, box.Y + w * 0.71f },
            { box.X + w * 0.75f, box.Y + w * 0.31f },
        };
        g.DrawLines(&pen, pts, 3);
    } else {
        SolidBrush fill(Color(255, 255, 255, 255));
        g.FillPath(&fill, &path);
        Pen pen(hot ? kAccentDim : Color(255, 205, 184, 228), SF(1.4f));
        g.DrawPath(&pen, &path);
    }

    SolidBrush txt(on ? kAccent : kText);
    RectF tr((REAL) (box.X + boxSize + S(8)), (REAL) rcHot.top,
             (REAL) (rcHot.right - (LONG) (box.X + boxSize + S(8))), (REAL) (rcHot.bottom - rcHot.top));
    StringFormat sf;
    sf.SetAlignment(StringAlignmentNear);
    sf.SetLineAlignment(StringAlignmentCenter);
    sf.SetFormatFlags(StringFormatFlagsNoWrap);
    g.DrawString(label, -1, g_fUI, tr, &sf, &txt);
}

// ---------------------------------------------------------------- 绘制主场景
static void DrawScene(Graphics& g, int W, int H)
{
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);

    SolidBrush bg(kBg);
    g.FillRectangle(&bg, 0, 0, W, H);

    // ---- 顶部渐变条 ----
    int hh = HeaderHeight();
    {
        LinearGradientBrush br(PointF(0, 0), PointF((REAL) W, (REAL) hh), kHeaderTop, kHeaderBot);
        g.SetClip(RectF(0, 0, (REAL) W, (REAL) hh));
        g.FillRectangle(&br, 0, 0, W, hh);
        SolidBrush deco(Color(20, 255, 255, 255));
        g.FillEllipse(&deco, (REAL) (W - S(150)), (REAL) (-S(60)), (REAL) S(240), (REAL) S(240));
        g.FillEllipse(&deco, (REAL) (W - S(250)), (REAL) (S(24)), (REAL) S(120), (REAL) S(120));
        SolidBrush deco2(Color(14, 255, 255, 255));
        g.FillEllipse(&deco2, (REAL) (W - S(330)), (REAL) (-S(20)), (REAL) S(110), (REAL) S(110));
        g.ResetClip();
    }

    // ---- 图标 ----
    {
        RECT ir{ S(24), S(18), S(64), S(58) };
        GraphicsPath p;
        AddRoundRect(p, ToRectF(ir), SF(11.0f));
        SolidBrush b(Color(48, 255, 255, 255));
        g.FillPath(&b, &p);
        Pen pen(Color(255, 255, 255, 255), SF(1.2f));
        g.DrawPath(&pen, &p);

        SolidBrush white(Color(255, 255, 255, 255));
        StringFormat sf;
        sf.SetAlignment(StringAlignmentCenter);
        sf.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(L">_", -1, g_fIcon, ToRectF(ir), &sf, &white);
    }

    // ---- 标题 ----
    {
        const Strings& s = T();
        SolidBrush white(Color(255, 255, 255, 255));
        SolidBrush sub(Color(210, 255, 255, 255));
        StringFormat sf;
        sf.SetAlignment(StringAlignmentNear);
        sf.SetLineAlignment(StringAlignmentNear);
        g.DrawString(s.appTitle, -1, g_fTitle, PointF(SF(78.0f), SF(15.0f)), &sf, &white);
        g.DrawString(s.subtitle, -1, g_fSub,
                     PointF(SF(79.0f), SF(45.0f)), &sf, &sub);
    }

    // ---- 右上角版权（随遇而安 / QQ 168751）----
    {
        const Strings& s = T();
        SolidBrush l1(Color(232, 255, 255, 255));
        SolidBrush l2(Color(190, 255, 255, 255));
        StringFormat sf;
        sf.SetAlignment(StringAlignmentFar);
        sf.SetLineAlignment(StringAlignmentNear);

        RectF r1((REAL) S(0), (REAL) S(20), (REAL) (W - S(26)), (REAL) S(22));
        g.DrawString(s.brand, -1, g_fUI, r1, &sf, &l1);

        RectF r2((REAL) S(0), (REAL) S(45), (REAL) (W - S(26)), (REAL) S(20));
        g.DrawString(s.brandSub, -1, g_fSmall, r2, &sf, &l2);
    }

    // ---- 搜索卡片 ----
    {
        GraphicsPath p;
        AddRoundRect(p, ToRectF(g_rcSearchCard), SF(10.0f));
        SolidBrush fill(Color(255, 255, 255, 255));
        g.FillPath(&fill, &p);
        Pen pen(kCardLine, SF(1.2f));
        g.DrawPath(&pen, &p);

        // 放大镜
        REAL cx = (REAL) (g_rcSearchCard.left + S(21));
        REAL cy = (REAL) ((g_rcSearchCard.top + g_rcSearchCard.bottom) / 2 - S(1));
        REAL r  = (REAL) S(7);
        Pen pen2(Color(255, 168, 140, 205), SF(1.8f));
        g.DrawEllipse(&pen2, cx - r, cy - r, r * 2, r * 2);
        g.DrawLine(&pen2, cx + r * 0.72f, cy + r * 0.72f, cx + r * 1.55f, cy + r * 1.55f);
    }

    // ---- 按钮 ----
    for (auto& h : g_hots) {
        if (h.toggle) continue;
        const wchar_t* label = L"";
        bool primary = false;
        switch (h.id) {
            case ID_BTN_REFRESH: label = g_busy ? T().btnRefreshing : T().btnRefresh; primary = true; break;
            case ID_BTN_COPY:    label = T().btnCopy;   break;
            case ID_BTN_ADMIN:   label = g_elevated ? T().btnElevated : T().btnAdmin; break;
            default: break;
        }
        if (h.id == ID_LANG_ZH || h.id == ID_LANG_EN || !label[0]) continue;
        DrawButton(g, h.rc, label, primary,
                   g_hover == (UINT) h.id, g_pressed == (UINT) h.id);
    }

    // ---- 开关 ----
    for (auto& h : g_hots) {
        if (!h.toggle) continue;
        const wchar_t* label = L"";
        bool on = false;
        switch (h.id) {
            case ID_TG_NAMEONLY: label = T().tgNameOnly; on = g_nameOnly; break;
            case ID_TG_SPLIT:    label = T().tgSplit;    on = g_split;    break;
            case ID_TG_HILITE:   label = T().tgHilite;   on = g_hilite;   break;
            default: break;
        }
        DrawToggle(g, h.rc, S(18), on, label, g_hover == (UINT) h.id);
    }

    // ---- Memo 卡片 ----
    {
        GraphicsPath p;
        AddRoundRect(p, ToRectF(g_rcMemoCard), SF(12.0f));
        SolidBrush fill(kMemoBg);
        g.FillPath(&fill, &p);
        Pen pen(kCardLine, SF(1.2f));
        g.DrawPath(&pen, &p);
    }

    // ---- 状态栏 ----
    {
        SolidBrush txt(kTextDim);
        StringFormat sf;
        sf.SetAlignment(StringAlignmentNear);
        sf.SetLineAlignment(StringAlignmentCenter);
        RectF r((REAL) S(26), (REAL) (H - S(30)), (REAL) (W - S(52)), (REAL) S(22));
        const std::wstring status = StatusText();
        g.DrawString(status.c_str(), -1, g_fSmall, r, &sf, &txt);

        // 右侧提示文字（给语言胶囊留位置）
        RectF rh((REAL) S(26), (REAL) (H - S(30)),
                 (REAL) (g_rcLangPill.left - S(12) - S(26)), (REAL) S(22));
        StringFormat sf2;
        sf2.SetAlignment(StringAlignmentFar);
        sf2.SetLineAlignment(StringAlignmentCenter);
        sf2.SetFormatFlags(StringFormatFlagsNoWrap);
        g.DrawString(T().footHint, -1, g_fSmall, rh, &sf2, &txt);
    }

    // ---- 语言切换胶囊：中 | EN ----
    {
        GraphicsPath p;
        AddRoundRect(p, ToRectF(g_rcLangPill), SF(11.0f));
        SolidBrush fill(Color(255, 255, 255, 255));
        g.FillPath(&fill, &p);
        Pen pen(kCardLine, SF(1.2f));
        g.DrawPath(&pen, &p);

        const int segW = g_rcLangPill.right - g_rcLangPill.left;
        const int half = segW / 2;

        RECT rz{ g_rcLangPill.left, g_rcLangPill.top,
                 g_rcLangPill.left + half, g_rcLangPill.bottom };
        RECT re{ g_rcLangPill.left + half, g_rcLangPill.top,
                 g_rcLangPill.right, g_rcLangPill.bottom };

        auto seg = [&](const RECT& rc, const wchar_t* text, bool on) {
            if (on) {
                GraphicsPath q;
                AddRoundRect(q, ToRectF(rc), SF(11.0f));
                Color c1(255, 132, 88, 172), c2(255, 166, 130, 208);
                LinearGradientBrush br(PointF((REAL) rc.left, (REAL) rc.top),
                                       PointF((REAL) rc.left, (REAL) rc.bottom), c1, c2);
                g.FillPath(&br, &q);
            }
            SolidBrush t(on ? Color(255, 255, 255, 255) : kAccent);
            StringFormat f;
            f.SetAlignment(StringAlignmentCenter);
            f.SetLineAlignment(StringAlignmentCenter);
            f.SetFormatFlags(StringFormatFlagsNoWrap);
            g.DrawString(text, -1, g_fSmall, ToRectF(rc), &f, &t);
        };

        seg(rz, L"中", g_lang == LANG_ZH);
        seg(re, L"EN", g_lang == LANG_EN);
    }
}

static void OnPaint(HWND hwnd)
{
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(hwnd, &ps);

    RECT rc{}; GetClientRect(hwnd, &rc);
    int W = rc.right, H = rc.bottom;

    HDC     memDC = CreateCompatibleDC(hdc);
    HBITMAP bmp   = CreateCompatibleBitmap(hdc, W > 0 ? W : 1, H > 0 ? H : 1);
    HGDIOBJ old   = SelectObject(memDC, bmp);

    {
        Graphics g(memDC);
        DrawScene(g, W, H);
    }

    BitBlt(hdc, 0, 0, W, H, memDC, 0, 0, SRCCOPY);

    SelectObject(memDC, old);
    DeleteObject(bmp);
    DeleteDC(memDC);
    EndPaint(hwnd, &ps);
}

// ---------------------------------------------------------------- WMI 枚举
static DWORD VarToDword(VARIANT& v)
{
    if (v.vt == VT_I4)   return (DWORD) v.lVal;
    if (v.vt == VT_UI4)  return (DWORD) v.ulVal;
    if (v.vt == VT_I2)   return (DWORD) v.iVal;
    if (v.vt == VT_NULL || v.vt == VT_EMPTY) return 0;
    return 0;
}

static std::wstring VarToStr(VARIANT& v)
{
    if (v.vt == VT_BSTR && v.bstrVal) return std::wstring(v.bstrVal, SysStringLen(v.bstrVal));
    return std::wstring();
}

static bool QueryProcesses(std::vector<ProcEntry>& out)
{
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(hr);

    IWbemLocator*         pLoc  = nullptr;
    IWbemServices*        pSvc  = nullptr;
    IEnumWbemClassObject* pEnum = nullptr;
    bool ok = false;

    do {
        hr = CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
                              IID_IWbemLocator, (void**) &pLoc);
        if (FAILED(hr)) break;

        BSTR ns = SysAllocString(L"ROOT\\CIMV2");
        hr = pLoc->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &pSvc);
        SysFreeString(ns);
        if (FAILED(hr) || !pSvc) break;

        hr = CoSetProxyBlanket(pSvc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                               RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE,
                               nullptr, EOAC_NONE);
        if (FAILED(hr)) break;

        BSTR lang = SysAllocString(L"WQL");
        BSTR q    = SysAllocString(
            L"SELECT ProcessId, ParentProcessId, Name, CommandLine FROM Win32_Process");
        hr = pSvc->ExecQuery(lang, q,
                             WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                             nullptr, &pEnum);
        SysFreeString(lang);
        SysFreeString(q);
        if (FAILED(hr) || !pEnum) break;

        IWbemClassObject* pObj = nullptr;
        ULONG returned = 0;
        while (pEnum->Next(WBEM_INFINITE, 1, &pObj, &returned) == S_OK && returned == 1 && pObj) {
            ProcEntry e;
            VARIANT v;
            VariantInit(&v);
            if (SUCCEEDED(pObj->Get(L"ProcessId", 0, &v, nullptr, nullptr))) {
                e.pid = VarToDword(v);
                VariantClear(&v); VariantInit(&v);
            }
            if (SUCCEEDED(pObj->Get(L"ParentProcessId", 0, &v, nullptr, nullptr))) {
                e.ppid = VarToDword(v);
                VariantClear(&v); VariantInit(&v);
            }
            if (SUCCEEDED(pObj->Get(L"Name", 0, &v, nullptr, nullptr))) {
                e.name = VarToStr(v);
                VariantClear(&v); VariantInit(&v);
            }
            if (SUCCEEDED(pObj->Get(L"CommandLine", 0, &v, nullptr, nullptr))) {
                e.cmd = VarToStr(v);
                VariantClear(&v);
            }
            out.push_back(std::move(e));
            pObj->Release();
            pObj = nullptr;
        }
        ok = true;
    } while (false);

    if (pEnum) pEnum->Release();
    if (pSvc)  pSvc->Release();
    if (pLoc)  pLoc->Release();
    if (needUninit) CoUninitialize();
    return ok;
}

// ---------------------------------------------------------------- 命令行拆参
struct LocalFreeDeleter { void operator()(LPWSTR p) const { if (p) LocalFree(p); } };

static std::vector<std::wstring> SplitArgs(const std::wstring& cmdline)
{
    std::vector<std::wstring> out;
    if (cmdline.empty()) return out;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(cmdline.c_str(), &argc);
    if (!argv) return out;
    for (int i = 0; i < argc; ++i) out.emplace_back(argv[i]);
    LocalFree(argv);
    return out;
}

// ---------------------------------------------------------------- RTF 渲染
// 思路：整篇结果拼成一份 RTF（纯 ASCII 文本，中文走 \uNNNN 转义），
//      在工作线程里生成，UI 线程只做一次 EM_STREAMIN —— 不再逐段 EM_SETCHARFORMAT，
//      输入中文/长命令行时也不会卡。

static std::wstring TrimCopy(const std::wstring& s)
{
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == L' ' || s[b] == L'\t')) ++b;
    while (e > b && (s[e - 1] == L' ' || s[e - 1] == L'\t')) --e;
    return s.substr(b, e - b);
}

// 把 [begin, begin+len) 写进 RTF，非 ASCII 自动切到中文字体并转 \uNNNN
static void RtfEscaped(std::string& out, const std::wstring& s, size_t begin, size_t len)
{
    bool inCJK = false;
    for (size_t i = begin; i < begin + len; ++i) {
        const wchar_t ch = s[i];
        const bool wide = (ch >= 0x80);

        if (wide && !inCJK)      { out.append("{\\f1 "); inCJK = true; }
        else if (!wide && inCJK) { out.push_back('}');   inCJK = false; }

        switch (ch) {
        case L'\\': out.append("\\\\");     break;
        case L'{':  out.append("\\{");      break;
        case L'}':  out.append("\\}");      break;
        case L'\t': out.append("\\tab ");   break;
        default:
            if (ch < 0x20) {
                out.push_back(' ');
            } else if (ch < 0x80) {
                out.push_back((char) ch);
            } else {
                out.append("\\u");
                out.append(std::to_string((int) (short) ch));   // RTF 的 \uN 是 16 位有符号
                out.push_back('?');
            }
        }
    }
    if (inCJK) out.push_back('}');
}

static void RtfEmitLine(std::string& out, const std::wstring& line,
                        bool header, const std::wstring& kw, bool hilite)
{
    auto run = [&](size_t b, size_t l, bool hl) {
        if (l == 0) return;
        if (hl) {
            out.append("\\b\\cf3\\highlight4 ");
            RtfEscaped(out, line, b, l);
            out.append(header ? "\\highlight0\\cf2 "
                              : "\\highlight0\\cf1\\b0 ");
        } else if (header) {
            out.append("\\b\\cf2 ");
            RtfEscaped(out, line, b, l);
            out.append("\\b0\\cf1 ");
        } else {
            RtfEscaped(out, line, b, l);
        }
    };

    if (hilite && !kw.empty()) {
        size_t pos = 0;
        while (pos < line.size()) {
            auto it = std::search(line.begin() + (ptrdiff_t) pos, line.end(),
                                  kw.begin(), kw.end(),
                                  [](wchar_t a, wchar_t b) { return towlower(a) == towlower(b); });
            if (it == line.end()) break;
            const size_t at = (size_t) (it - line.begin());
            run(pos, at - pos, false);
            run(at, kw.size(), true);
            pos = at + kw.size();
        }
        run(pos, line.size() - pos, false);
    } else {
        run(0, line.size(), false);
    }
    out.append("\\par\r\n");
}

static std::string BuildRtf(const std::vector<ProcEntry>& all, const std::wstring& kw,
                            bool nameOnly, bool split, bool hilite,
                            const Strings& s, int& matched)
{
    std::string rtf;
    rtf.reserve(1 << 17);
    rtf.append("{\\rtf1\\ansi\\ansicpg1252\\deff0\\uc1\r\n");
    rtf.append("{\\fonttbl{\\f0\\fmodern\\fcharset0 Consolas;}"
               "{\\f1\\fnil\\fcharset134 Microsoft YaHei UI;}}\r\n");
    rtf.append("{\\colortbl ;\\red58\\green46\\blue72;"      // 1 正文
               "\\red112\\green68\\blue150;"                  // 2 标题行
               "\\red108\\green64\\blue148;"                  // 3 关键字文字
               "\\red237\\green226\\blue250;}\r\n");          // 4 关键字底色
    rtf.append("\\viewkind4\\pard\\f0\\fs21\\cf1\\sa45\\sl0\r\n");

    matched = 0;
    for (const auto& e : all) {
        const bool hit = kw.empty()
                      || ContainsNoCase(e.name, kw)
                      || (!nameOnly && ContainsNoCase(e.cmd, kw));
        if (!hit) continue;
        ++matched;

        wchar_t head[64]{};
        swprintf_s(head, L"[%lu]  ", (unsigned long) e.pid);
        std::wstring title = head + e.name;
        if (e.cmd.empty()) title += s.memoUnreadable;
        RtfEmitLine(rtf, title, true, kw, hilite);

        if (!e.cmd.empty()) {
            if (split) {
                auto args = SplitArgs(e.cmd);
                if (args.empty()) {
                    RtfEmitLine(rtf, L"    " + e.cmd, false, kw, hilite);
                } else {
                    for (size_t i = 0; i < args.size(); ++i) {
                        wchar_t idx[32]{};
                        swprintf_s(idx, L"    [%2zu]  ", i);
                        RtfEmitLine(rtf, idx + args[i], false, kw, hilite);
                    }
                }
            } else {
                RtfEmitLine(rtf, L"    " + e.cmd, false, kw, hilite);
            }
        }
    }

    if (matched == 0) {
        const wchar_t* msg = kw.empty()
            ? (all.empty() ? s.memoEnumerating : s.memoEmpty)
            : s.memoNoMatch;
        RtfEmitLine(rtf, msg, false, L"", false);
    }

    rtf.append("}\r\n");
    return rtf;
}

// ---------------------------------------------------------------- 写回 Memo
static DWORD CALLBACK RtfStreamCB(DWORD_PTR cookie, LPBYTE pb, LONG cb, LONG* pcb)
{
    auto* st = reinterpret_cast<std::pair<const std::string*, size_t>*>(cookie);
    const size_t remain = st->first->size() - st->second;
    const LONG n = (LONG) std::min<size_t>(remain, (size_t) cb);
    if (n > 0) memcpy(pb, st->first->data() + st->second, (size_t) n);
    st->second += (size_t) n;
    *pcb = n;
    return 0;
}

static void ApplyRtf(const std::string& rtf, int matched)
{
    SendMessageW(g_hMemo, WM_SETREDRAW, FALSE, 0);

    std::pair<const std::string*, size_t> st{ &rtf, 0 };
    EDITSTREAM es{};
    es.dwCookie    = (DWORD_PTR) &st;
    es.pfnCallback = RtfStreamCB;
    SendMessageW(g_hMemo, EM_STREAMIN, SF_RTF, (LPARAM) &es);

    CHARRANGE top{ 0, 0 };
    SendMessageW(g_hMemo, EM_EXSETSEL, 0, (LPARAM) &top);
    SendMessageW(g_hMemo, WM_VSCROLL, (WPARAM) SB_TOP, 0);

    SendMessageW(g_hMemo, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_hMemo, nullptr, FALSE);

    SetStatus(ST_COUNTS, matched);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// 过滤 + 渲染全部丢到工作线程；用 generation 丢弃过期结果
static void ApplyFilter()
{
    if (!g_hMemo) return;

    wchar_t buf[256]{};
    if (g_hSearch) GetWindowTextW(g_hSearch, buf, 255);

    auto entries = g_all ? g_all : std::make_shared<const std::vector<ProcEntry>>();
    const std::wstring kw     = TrimCopy(buf);
    const bool nameOnly = g_nameOnly;
    const bool split    = g_split;
    const bool hilite   = g_hilite;
    const unsigned gen  = ++g_renderGen;
    const Strings* sp   = &T();          // 快照当前语言，线程里不再读全局

    std::thread([entries, kw, nameOnly, split, hilite, gen, sp]() {
        auto* res = new RenderResult();
        res->gen  = gen;
        res->rtf  = BuildRtf(*entries, kw, nameOnly, split, hilite, *sp, res->matched);

        if (g_alive.load() && g_hwnd) {
            PostMessageW(g_hwnd, WM_APP_RENDER, 0, (LPARAM) res);
        } else {
            delete res;
        }
    }).detach();
}

// ---------------------------------------------------------------- 查询调度
static void StartQuery()
{
    if (g_busy.exchange(true)) return;
    SetStatus(ST_BUSY);
    InvalidateRect(g_hwnd, nullptr, FALSE);

    std::thread([]() {
        auto* payload = new ResultPayload();
        ULONGLONG t0 = GetTickCount64();
        payload->ok = QueryProcesses(payload->items);
        payload->elapsedMs = GetTickCount64() - t0;

        if (g_alive.load() && g_hwnd) {
            PostMessageW(g_hwnd, WM_APP_RESULTS, 0, (LPARAM) payload);
        } else {
            delete payload;
        }
    }).detach();
}

static void CopyMemoToClipboard()
{
    // RichEdit 不响应 GetWindowTextLength，必须走 WM_GETTEXTLENGTH / WM_GETTEXT
    int len = (int) SendMessageW(g_hMemo, WM_GETTEXTLENGTH, 0, 0);
    if (len <= 0) return;

    std::wstring buf((size_t) len + 1, L'\0');
    SendMessageW(g_hMemo, WM_GETTEXT, (WPARAM) (len + 1), (LPARAM) &buf[0]);
    buf.resize((size_t) len);

    // 注意：WM_GETTEXT 返回的已经是 Windows 换行 \r\n，不要再做转换，否则会出现空行
    if (OpenClipboard(g_hwnd)) {
        EmptyClipboard();
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (buf.size() + 1) * sizeof(wchar_t));
        if (h) {
            void* p = GlobalLock(h);
            if (p) {
                memcpy(p, buf.c_str(), (buf.size() + 1) * sizeof(wchar_t));
                GlobalUnlock(h);
                SetClipboardData(CF_UNICODETEXT, h);
            }
        }
        CloseClipboard();
    }

    SetStatus(ST_COPIED);
    g_toastTimer = SetTimer(g_hwnd, TID_TOAST, 1600, nullptr);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void RestartAsAdmin()
{
    if (g_elevated) return;
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    HINSTANCE r = ShellExecuteW(nullptr, L"runas", path, nullptr, nullptr, SW_SHOWNORMAL);
    if ((INT_PTR) r > 32) {
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    } else {
        g_statusKind = ST_ELEV_FAIL;
        InvalidateRect(g_hwnd, nullptr, FALSE);
    }
}

static bool IsElevated()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION te{};
    DWORD sz = 0;
    BOOL ok = GetTokenInformation(token, TokenElevation, &te, sizeof(te), &sz);
    CloseHandle(token);
    return ok && te.TokenIsElevated != 0;
}

// ---------------------------------------------------------------- 托盘
static void AddTrayIcon()
{
    if (g_trayAdded) return;
    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize           = sizeof(g_nid);
    g_nid.hWnd             = g_hwnd;
    g_nid.uID              = 1;
    g_nid.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    g_nid.hIcon            = g_hIconSmall ? g_hIconSmall : LoadIconW(nullptr, IDI_APPLICATION);
    wcsncpy_s(g_nid.szTip, T().appTitle, _TRUNCATE);
    g_trayAdded = Shell_NotifyIconW(NIM_ADD, &g_nid) != FALSE;
}

static void RemoveTrayIcon()
{
    if (!g_trayAdded) return;
    Shell_NotifyIconW(NIM_DELETE, &g_nid);
    g_trayAdded = false;
}

static void UpdateTrayTip()
{
    if (!g_trayAdded) return;
    wcsncpy_s(g_nid.szTip, T().appTitle, _TRUNCATE);
    g_nid.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
}

static void ShowMainWindow()
{
    g_inTray = false;
    if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
    if (!IsWindowVisible(g_hwnd)) ShowWindow(g_hwnd, SW_SHOW);

    // 从托盘回来时把窗口放回原来的位置和大小（SW_RESTORE 会把它压回最小尺寸）
    if (g_normalRect.right > g_normalRect.left) {
        SetWindowPos(g_hwnd, nullptr, g_normalRect.left, g_normalRect.top,
                     g_normalRect.right - g_normalRect.left,
                     g_normalRect.bottom - g_normalRect.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    SetForegroundWindow(g_hwnd);
}

static void HideToTray()
{
    g_inTray = true;
    if (!IsIconic(g_hwnd)) GetWindowRect(g_hwnd, &g_normalRect);   // 记住正常尺寸
    ShowWindow(g_hwnd, SW_HIDE);
    if (!g_balloonShown && g_trayAdded) {
        g_balloonShown = true;
        NOTIFYICONDATAW nid = g_nid;
        nid.uFlags      = NIF_INFO;
        nid.dwInfoFlags = NIIF_INFO;
        wcsncpy_s(nid.szInfoTitle, T().trayBalloonTitle, _TRUNCATE);
        wcsncpy_s(nid.szInfo, T().trayBalloonText, _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }
}

static void ShowTrayMenu()
{
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_MENU_SHOW,    T().trayShow);
    AppendMenuW(m, MF_STRING, ID_MENU_REFRESH, T().trayRefresh);
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_MENU_EXIT,    T().trayExit);
    SetMenuDefaultItem(m, ID_MENU_SHOW, FALSE);

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);   // 不前置的话菜单点外面不会消失
    TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, g_hwnd, nullptr);
    DestroyMenu(m);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
}

// ---------------------------------------------------------------- 切换语言
static void ApplyLanguage()
{
    SetWindowTextW(g_hwnd, T().appTitle);

    if (g_hSearch) {
        SendMessageW(g_hSearch, EM_SETCUEBANNER, TRUE, (LPARAM) T().searchCue);
        HFONT old = (HFONT) SendMessageW(g_hSearch, WM_GETFONT, 0, 0);
        HFONT hf  = MakeGdiFont(S(17), false, T().uiFont);
        SendMessageW(g_hSearch, WM_SETFONT, (WPARAM) hf, TRUE);
        if (old) DeleteObject(old);
    }

    CreateFonts();
    UpdateTrayTip();
    LayoutChildren(g_hwnd);
    InvalidateRect(g_hwnd, nullptr, TRUE);
    ApplyFilter();                     // Memo 里的提示文字也跟着换
}

// ---------------------------------------------------------------- 窗口过程
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        g_alive = true;
        g_elevated = IsElevated();

        INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_STANDARD_CLASSES };
        InitCommonControlsEx(&icc);

        LoadLibraryW(L"Msftedit.dll");

        g_hSearch = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_LEFT,
            0, 0, 10, 10, hwnd, (HMENU) 1001, g_hInst, nullptr);
        SendMessageW(g_hSearch, EM_SETCUEBANNER, TRUE, (LPARAM) T().searchCue);
        HFONT hfUI = MakeGdiFont(S(17), false, T().uiFont);
        SendMessageW(g_hSearch, WM_SETFONT, (WPARAM) hfUI, TRUE);
        SendMessageW(g_hSearch, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELONG(0, S(4)));

        g_hMemo = CreateWindowExW(0, L"RICHEDIT50W", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_NOHIDESEL,
            0, 0, 10, 10, hwnd, (HMENU) 1002, g_hInst, nullptr);
        HFONT hfMono = MakeGdiFont(S(18), false, L"Consolas");
        SendMessageW(g_hMemo, WM_SETFONT, (WPARAM) hfMono, TRUE);
        SendMessageW(g_hMemo, EM_SETBKGNDCOLOR, 0, (LPARAM) RGB(253, 252, 255));
        SendMessageW(g_hMemo, EM_EXLIMITTEXT, 0, (LPARAM) (16 * 1024 * 1024));

        SetWindowTheme(g_hMemo, L"Explorer", nullptr);
        SetWindowTheme(g_hSearch, L"", L"");

        CreateFonts();
        LayoutChildren(hwnd);
        AddTrayIcon();

        // Win11：把标题栏染成主题紫（Win10 及更早会静默失败，不影响功能）
        {
            BOOL dark = FALSE;
            DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
            COLORREF cap = RGB(112, 79, 156);
            DwmSetWindowAttribute(hwnd, 35, &cap, sizeof(cap));
            COLORREF capTxt = RGB(255, 255, 255);
            DwmSetWindowAttribute(hwnd, 36, &capTxt, sizeof(capTxt));
        }

        StartQuery();
        return 0;
    }

    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) { HideToTray(); return 0; }
        LayoutChildren(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_CLOSE:
        HideToTray();      // 关闭按钮进托盘，真正退出走托盘菜单
        return 0;

    case WM_APP_TRAY:
        switch (LOWORD(lParam)) {
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK: ShowMainWindow(); break;
        case WM_RBUTTONUP:     ShowTrayMenu();   break;
        default: break;
        }
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
        OnPaint(hwnd);
        return 0;

    case WM_GETMINMAXINFO: {
        auto* mmi = (MINMAXINFO*) lParam;
        mmi->ptMinTrackSize.x = S(720);
        mmi->ptMinTrackSize.y = S(500);
        return 0;
    }

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && g_hover) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;

    case WM_MOUSEMOVE: {
        POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        UINT newHover = 0;
        for (auto& h : g_hots) {
            if (PtInRect(&h.rc, pt)) { newHover = (UINT) h.id; break; }
        }
        if (newHover != g_hover) {
            g_hover = newHover;
            SetCursor(newHover ? LoadCursorW(nullptr, IDC_HAND) : LoadCursorW(nullptr, IDC_ARROW));
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&tme);
        return 0;
    }

    case WM_MOUSELEAVE:
        if (g_hover) { g_hover = 0; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;

    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        for (auto& h : g_hots) {
            if (PtInRect(&h.rc, pt)) {
                g_pressed = (UINT) h.id;
                InvalidateRect(hwnd, nullptr, FALSE);
                break;
            }
        }
        SetFocus(hwnd);
        return 0;
    }

    case WM_LBUTTONUP: {
        POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        UINT pressed = g_pressed;
        g_pressed = 0;
        InvalidateRect(hwnd, nullptr, FALSE);
        if (!pressed) return 0;

        bool inside = false;
        for (auto& h : g_hots) {
            if ((UINT) h.id == pressed && PtInRect(&h.rc, pt)) { inside = true; break; }
        }
        if (!inside) return 0;

        switch ((int) pressed) {
        case ID_BTN_REFRESH: StartQuery(); break;
        case ID_BTN_COPY:    CopyMemoToClipboard(); break;
        case ID_BTN_ADMIN:   RestartAsAdmin(); break;
        case ID_TG_NAMEONLY: g_nameOnly = !g_nameOnly; ApplyFilter(); break;
        case ID_TG_SPLIT:    g_split = !g_split;       ApplyFilter(); break;
        case ID_TG_HILITE:   g_hilite = !g_hilite;     ApplyFilter(); break;
        case ID_LANG_ZH:
            if (g_lang != LANG_ZH) { g_lang = LANG_ZH; SaveLangSetting(); ApplyLanguage(); }
            break;
        case ID_LANG_EN:
            if (g_lang != LANG_EN) { g_lang = LANG_EN; SaveLangSetting(); ApplyLanguage(); }
            break;
        default: break;
        }
        return 0;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        int code = HIWORD(wParam);

        // 托盘菜单
        if (id == ID_MENU_SHOW)    { ShowMainWindow(); return 0; }
        if (id == ID_MENU_REFRESH) { ShowMainWindow(); StartQuery(); return 0; }
        if (id == ID_MENU_EXIT)    { RemoveTrayIcon(); DestroyWindow(hwnd); return 0; }

        if (id == 1001 && code == EN_CHANGE) {
            SetTimer(hwnd, TID_FILTER, 220, nullptr);   // 防抖：停止输入 220ms 才渲染
        }
        return 0;
    }

    case WM_TIMER:
        if (wParam == TID_FILTER) {
            KillTimer(hwnd, TID_FILTER);
            ApplyFilter();
        } else if (wParam == TID_TOAST) {
            KillTimer(hwnd, TID_TOAST);
            g_toastTimer = 0;
            ApplyFilter();
        }
        return 0;

    case WM_CTLCOLOREDIT: {
        HDC hdc = (HDC) wParam;
        SetTextColor(hdc, RGB(58, 46, 72));
        SetBkColor(hdc, RGB(255, 255, 255));
        return (LRESULT) g_brWhite;
    }

    case WM_APP_RESULTS: {
        auto* p = (ResultPayload*) lParam;
        g_busy = false;
        if (p) {
            if (p->ok) {
                g_all = std::make_shared<const std::vector<ProcEntry>>(std::move(p->items));
                g_queryMs = p->elapsedMs;
            } else {
                SetStatus(ST_WMI_FAIL);
            }
            delete p;
        }
        ApplyFilter();
        return 0;
    }

    case WM_APP_RENDER: {
        auto* r = (RenderResult*) lParam;
        if (!r) return 0;
        if (r->gen == g_renderGen.load()) {   // 丢弃过期结果（用户还在输入）
            ApplyRtf(r->rtf, r->matched);
        }
        delete r;
        return 0;
    }

    case WM_KEYDOWN:
        if (GetKeyState(VK_CONTROL) < 0 && (wParam == 'C' || wParam == 'c')) {
            if (GetFocus() != g_hMemo) { CopyMemoToClipboard(); return 0; }
        }
        break;

    case WM_DESTROY:
        g_alive = false;
        RemoveTrayIcon();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---------------------------------------------------------------- 入口
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int)
{
    g_hInst = hInst;

    // 优先使用 per-monitor v2（manifest 里已声明，这里做兼容兜底）
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32) {
        typedef BOOL (WINAPI* PFN_SetCtx)(DPI_AWARENESS_CONTEXT);
        auto pfn = (PFN_SetCtx)(void*) GetProcAddress(u32, "SetProcessDpiAwarenessContext");
        if (pfn) pfn((DPI_AWARENESS_CONTEXT) -4);
    }

    GdiplusStartupInput gsi;
    ULONG_PTR gpToken = 0;
    if (GdiplusStartup(&gpToken, &gsi, nullptr) != Ok) {
        MessageBoxW(nullptr, L"GDI+ init failed / GDI+ 初始化失败", L"ProcCmdLine", MB_ICONERROR);
        return 1;
    }

    g_brWhite = CreateSolidBrush(RGB(255, 255, 255));

    // DPI
    {
        HDC hdc = GetDC(nullptr);
        g_dpi = GetDeviceCaps(hdc, LOGPIXELSX);
        ReleaseDC(nullptr, hdc);
        if (g_dpi <= 0) g_dpi = 96;
    }

    // 界面语言：用户存过的优先，没存过就看系统 UI 语言
    LoadLangSetting();

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"ProcCmdLineWnd";
    wc.hIcon         = (HICON) LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                          0, 0, LR_DEFAULTSIZE | LR_DEFAULTCOLOR);
    wc.hIconSm       = (HICON) LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                          GetSystemMetrics(SM_CXSMICON),
                                          GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = wc.hIconSm ? wc.hIconSm : wc.hIcon;
    g_hIconBig   = wc.hIcon;
    g_hIconSmall = wc.hIconSm;
    if (!RegisterClassExW(&wc)) return 1;

    // 窗口按 DPI 缩放，并在当前显示器工作区居中
    int W = S(1000), H = S(720);
    RECT wr{ 0, 0, W, H };
    AdjustWindowRectEx(&wr, WS_OVERLAPPEDWINDOW, FALSE, 0);
    const int winW = wr.right - wr.left;
    const int winH = wr.bottom - wr.top;

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    if (work.right - work.left <= 0 || work.bottom - work.top <= 0) {
        work = RECT{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    }
    int cx = work.left + ((work.right - work.left) - winW) / 2;
    int cy = work.top  + ((work.bottom - work.top) - winH) / 2;
    if (cx < work.left) cx = work.left;
    if (cy < work.top)  cy = work.top;

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, T().appTitle,
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        cx, cy, winW, winH,
        nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    DeleteObject(g_brWhite);
    DeleteFonts();
    GdiplusShutdown(gpToken);
    return (int) msg.wParam;
}