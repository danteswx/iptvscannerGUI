// Native Windows GUI. All Engine calls and all controls are owned by the UI thread.
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <richedit.h>
// Accessibility annotations use COM; no oleacc import-library dependency is needed.
#include <oleacc.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstddef>
#include <exception>
#include <limits>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <stdexcept>
#include <utility>
#include <vector>
#include "core.h"
#include "engine.h"
#include "resource.h"
#include "ui_rules.h"

#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {
constexpr wchar_t MainClass[] = L"IPTVScanner.Native.Window";
constexpr wchar_t ViewClass[] = L"IPTVScanner.Native.ScrollView";
constexpr UINT InitializeMessage = WM_APP + 1;
constexpr UINT_PTR PollTimer = 1;
constexpr COLORREF Background = RGB(243, 245, 248);
constexpr COLORREF Paper = RGB(255, 255, 255);
constexpr COLORREF Ink = RGB(32, 45, 64);
constexpr COLORREF Blue = RGB(40, 101, 223);
constexpr COLORREF Muted = RGB(119, 131, 150);
constexpr COLORREF Border = RGB(227, 232, 239);
constexpr COLORREF BlueSoft = RGB(237, 243, 255);
constexpr COLORREF BlueLine = RGB(217, 228, 246);
constexpr COLORREF HeaderFill = RGB(246, 248, 251);
constexpr COLORREF Good = RGB(38, 132, 114);
constexpr COLORREF LabelText = RGB(84, 97, 120);
constexpr COLORREF NameText = RGB(54, 75, 104);
constexpr COLORREF TableText = RGB(82, 98, 123);
constexpr COLORREF TableHeaderText = RGB(115, 130, 154);
constexpr COLORREF CurrentRow = RGB(234, 242, 255);
constexpr COLORREF CurrentText = RGB(44, 87, 142);
constexpr COLORREF CurrentBar = RGB(64, 123, 230);
constexpr COLORREF IndexText = RGB(160, 175, 194);
constexpr COLORREF SoftLabel = RGB(154, 166, 181);
constexpr COLORREF ClockText = RGB(50, 92, 156);
constexpr COLORREF DetailMono = RGB(123, 140, 163);
constexpr COLORREF PanelShadow = RGB(232, 237, 244);
constexpr COLORREF FieldLine = RGB(213, 220, 231);
// PROPID_ACC_NAME, defined locally so linking does not depend on oleacc.lib.
constexpr GUID AccessibleNameProperty{0x608d3df8, 0x8128, 0x4aa7, {0xa4, 0x28, 0xf5, 0x5e, 0x49, 0x26, 0x72, 0x91}};

enum Id {
    Title = 100, BrandMark, Subtitle, Start, Stop, ProbeSelected, Save, Feedback,
    ScanTitle, AdapterLabel, AdapterBox, Refresh, FirstLabel, First, LastLabel, Last,
    PortLabel, Port, IntervalLabel, Interval, ThreadsLabel, Threads, ScanHint, Estimate,
    ProbeTitle, ProbeEnabled, ConcurrencyLabel, Concurrency, TimeoutLabel, Timeout, ProbeHint,
    OutputTitle, DirectoryLabel, Directory, Browse, FilenameLabel, Filename, AutoName,
    PrefixLabel, Prefix, NamePreference, OutputHint, Target,
    ProgressTitle, ScanStatus, Progress, QueueStatus,
    ResultsTitle, SelectionStatus, SelectAll, SelectNone /* reserved control ID */, Results, ResultsHint,
    InspectorTitle, Inspector, PreviewTitle, Copy, Preview,
    ScanElapsed, Resolution, Rename, Capture, Thumbnail, CaptureStatus, OutputStatus,
    InspectorName, InspectorAddress, DetailState, ProgressHint, TimerHint, TargetTitle, SyncStatus
};
enum class FontKind { Normal, Small, Tiny, Heading, Detail, Title, Mono, Clock };

std::wstring text(HWND window) {
    const int length = GetWindowTextLengthW(window);
    std::wstring value(static_cast<size_t>(length) + 1, L'\0');
    const int copied = GetWindowTextW(window, value.data(), length + 1);
    value.resize(static_cast<size_t>(std::max(0, copied)));
    return value;
}
void setText(HWND window, const std::wstring& value) {
    if (text(window) != value) SetWindowTextW(window, value.c_str());
}
std::wstring trim(const std::wstring& value) {
    const auto begin = value.find_first_not_of(L" \t\r\n");
    if (begin == std::wstring::npos) return {};
    return value.substr(begin, value.find_last_not_of(L" \t\r\n") - begin + 1);
}
bool unsignedNumber(const std::wstring& input, unsigned low, unsigned high, unsigned& value) {
    const std::wstring source = trim(input);
    if (source.empty()) return false;
    unsigned result = 0;
    for (const wchar_t ch : source) {
        if (ch < L'0' || ch > L'9') return false;
        const unsigned digit = static_cast<unsigned>(ch - L'0');
        if (result > (std::numeric_limits<unsigned>::max() - digit) / 10u) return false;
        result = result * 10u + digit;
    }
    if (result < low || result > high) return false;
    value = result;
    return true;
}
std::wstring known(const std::wstring& value) { return value.empty() ? L"未知" : value; }
std::wstring windowsLines(const std::wstring& value) {
    std::wstring result;
    result.reserve(value.size());
    wchar_t previous = 0;
    for (wchar_t ch : value) {
        if (ch == L'\n' && previous != L'\r') result += L'\r';
        result += ch;
        previous = ch;
    }
    return result;
}
UINT windowDpi(HWND window) {
    using GetDpi = UINT(WINAPI*)(HWND);
    const auto function = reinterpret_cast<GetDpi>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    if (function) return function(window);
    HDC dc = GetDC(window);
    const UINT dpi = dc ? static_cast<UINT>(GetDeviceCaps(dc, LOGPIXELSX)) : 96u;
    if (dc) ReleaseDC(window, dc);
    return dpi ? dpi : 96u;
}

struct Control { int id; HWND window; FontKind font; };
struct Row {
    scanner::Channel channel;
    std::array<std::wstring, 7> cells;
};
struct App;
LRESULT CALLBACK mainProcedure(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK viewProcedure(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK controlProcedure(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);

LRESULT CALLBACK headerProcedure(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
struct App {
    HINSTANCE instance = nullptr;
    HWND window = nullptr, view = nullptr;
    UINT dpi = 96;
    HMODULE richEditModule = nullptr;
    HIMAGELIST rowHeightImages = nullptr;
    bool detailFormatting = false;
    HFONT normalFont = nullptr, smallFont = nullptr, tinyFont = nullptr, headingFont = nullptr, detailFont = nullptr, titleFont = nullptr, monoFont = nullptr, clockFont = nullptr;
    HBRUSH backgroundBrush = CreateSolidBrush(Background), paperBrush = CreateSolidBrush(Paper), codeBrush = CreateSolidBrush(HeaderFill);
    IAccPropServices* accessibility = nullptr;
    std::vector<Control> controls;
    std::vector<RECT> cards;
    struct Placement { HWND control; int x, y, width, height; };
    scanner::SelectionMode selectionMode = scanner::SelectionMode::All;
    unsigned resolutionMask = 0;
    HWND resolutionPanel = nullptr;
    std::array<HWND, 4> resolutionChecks{};
    std::unordered_map<std::uint64_t, std::wstring> manualNames;
    std::unordered_map<std::uint64_t, std::shared_ptr<const scanner::VideoFrame>> frames;
    int progressPermille = 0;
    std::unordered_map<std::uint64_t, std::wstring> captureNotes;
    std::uint64_t captureJob = 0, captureKey = 0, completedCaptureJob = 0, editingKey = 0;
    bool captureBusy = false, captureCancelled = false, editComposing = false;
    std::vector<Placement> contentPositions;
    scanner::Engine engine;
    std::vector<scanner::Adapter> adapters;
    scanner::Statistics statistics;
    std::vector<Row> rows;
    std::unordered_set<std::uint64_t> checked;
    bool initialized = false, ready = false, syncing = false, layoutActive = false;
    bool stopRequested = false, closing = false, checkNewRows = true, smoke = false;
    bool outputDirty = true, refreshingOutput = false;
    unsigned smokeTicks = 0;
    unsigned modalDepth = 0;
    int scroll = 0, contentHeight = 0, viewportHeight = 0, wheelRemainder = 0;
    std::wstring autoFilename, playlistText, previousEngineError;

    std::uint64_t shownCaptureKey = 0;
    std::shared_ptr<const scanner::VideoFrame> shownFrame;
    ~App() {
        if (accessibility) accessibility->Release();
        if (richEditModule) FreeLibrary(richEditModule);
        if (rowHeightImages) ImageList_Destroy(rowHeightImages);
        if (tinyFont) DeleteObject(tinyFont);
        DeleteObject(codeBrush);
        if (normalFont) DeleteObject(normalFont);
        if (smallFont) DeleteObject(smallFont);
        if (headingFont) DeleteObject(headingFont);
        if (detailFont) DeleteObject(detailFont);
        if (titleFont) DeleteObject(titleFont);
        if (monoFont) DeleteObject(monoFont);
        if (clockFont) DeleteObject(clockFont);
        DeleteObject(backgroundBrush);
        DeleteObject(paperBrush);
    }
    #include "ui_features.inl"
    #include "ui_theme.inl"
    #include "ui_controls.inl"
    int px(int value) const { return MulDiv(value, static_cast<int>(dpi), 96); }
    HWND get(int id) const {
        for (const auto& item : controls) if (item.id == id) return item.window;
        return nullptr;
    }
    HFONT font(FontKind kind) const {
        switch (kind) {
        case FontKind::Small: return smallFont;
        case FontKind::Tiny: return tinyFont;
        case FontKind::Heading: return headingFont;
        case FontKind::Detail: return detailFont;
        case FontKind::Title: return titleFont;
        case FontKind::Mono: return monoFont;
        case FontKind::Clock: return clockFont;
        default: return normalFont;
        }
    }
    HWND add(int id, const wchar_t* className, const wchar_t* caption, DWORD style,
             const wchar_t* accessibleName = nullptr, FontKind kind = FontKind::Normal,
             bool fixed = false, DWORD extended = 0) {
        HWND child = CreateWindowExW(extended, className, caption, WS_CHILD | WS_VISIBLE | style,
            0, 0, 10, 10, fixed ? window : view,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
        if (!child) return nullptr;
        controls.push_back({id, child, kind});
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font(kind)), FALSE);
        SetWindowSubclass(child, controlProcedure, 1, reinterpret_cast<DWORD_PTR>(this));
        if (accessibility && accessibleName) {
            accessibility->SetHwndPropStr(child, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF, AccessibleNameProperty, accessibleName);
        }
        return child;
    }
    void label(int id, const wchar_t* caption, FontKind kind = FontKind::Small) {
        add(id, L"STATIC", caption, SS_LEFT | SS_NOPREFIX, caption, kind);
    }
    void sectionTitle(int id, const wchar_t* index, const wchar_t* caption) {
        add(id, L"STATIC", (std::wstring(index) + L"\x1" + caption).c_str(), SS_OWNERDRAW, caption, FontKind::Heading);
    }
    void edit(int id, const wchar_t* initial, const wchar_t* name, bool numeric = false, FontKind kind = FontKind::Normal) {
        HWND control = add(id, L"EDIT", initial, WS_TABSTOP | ES_AUTOHSCROLL | (numeric ? ES_NUMBER : 0),
            name, kind);
        SendMessageW(control, EM_SETLIMITTEXT, numeric ? 16 : 32760, 0);
        SendMessageW(control, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(px(6), px(5)));
        SetWindowPos(control, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    void button(int id, const wchar_t* caption, bool fixed = false) {
        add(id, L"BUTTON", caption, WS_TABSTOP | BS_OWNERDRAW, caption, fixed ? FontKind::Normal : FontKind::Small, fixed);
    }
    void readOnly(int id, const wchar_t* name, FontKind kind = FontKind::Normal, bool fixed = false) {
        const bool rich = id == Inspector || id == Preview;
        HWND control = add(id, rich ? MSFTEDIT_CLASS : L"EDIT", L"", WS_TABSTOP | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
            name, kind, fixed);
        SendMessageW(control, EM_SETLIMITTEXT, 0x7ffffffe, 0);
        if (rich) {
            SendMessageW(control, EM_SETBKGNDCOLOR, 0, id == Preview ? HeaderFill : Paper);
            SendMessageW(control, EM_SETTARGETDEVICE, 0, 0);
            SendMessageW(control, EM_AUTOURLDETECT, FALSE, 0);
        }
    }
    void makeFonts() {
        const HFONT old[] = {normalFont, smallFont, tinyFont, headingFont, detailFont, titleFont, monoFont, clockFont};
        auto createFont = [&](int size, int weight, const wchar_t* face) {
            return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
        };
        normalFont = createFont(12, FW_NORMAL, L"Microsoft YaHei UI");
        smallFont = createFont(11, FW_NORMAL, L"Microsoft YaHei UI");
        tinyFont = createFont(10, FW_NORMAL, L"Microsoft YaHei UI");
        headingFont = createFont(13, FW_SEMIBOLD, L"Microsoft YaHei UI");
        detailFont = createFont(15, FW_SEMIBOLD, L"Microsoft YaHei UI");
        titleFont = createFont(21, FW_SEMIBOLD, L"Segoe UI");
        monoFont = createFont(11, FW_NORMAL, L"Consolas");
        clockFont = createFont(22, FW_NORMAL, L"Consolas");
        for (const auto& item : controls) SendMessageW(item.window, WM_SETFONT, reinterpret_cast<WPARAM>(font(item.font)), FALSE);
        for (HFONT oldFont : old) if (oldFont) DeleteObject(oldFont);
        if (get(AdapterBox)) {
            SendMessageW(get(AdapterBox), CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), px(24));
            SendMessageW(get(AdapterBox), CB_SETITEMHEIGHT, 0, px(28));
        }
        if (get(Results)) configureListMetrics();
        if (get(Inspector)) formatDetail();
        if (get(Preview)) formatPreview();
    }
    bool create() {
        dpi = windowDpi(window);
        makeFonts();
        richEditModule = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!richEditModule) return false;
        CoCreateInstance(__uuidof(CAccPropServices), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IAccPropServices),
            reinterpret_cast<void**>(&accessibility));
        // The list buffers itself; recursively compositing all siblings delays list scrolling.
        // Outer-page moves remain protected by moveContent's redraw transaction.
        view = CreateWindowExW(WS_EX_CONTROLPARENT, ViewClass, L"扫描设置与频道结果，可垂直滚动",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN, 0, 0, 10, 10, window, nullptr, instance, this);
        if (!view) return false;
        add(Title, L"STATIC", L"IPTV Scanner", SS_LEFT, L"IPTV 组播频道扫描器", FontKind::Title, true);
        add(BrandMark, L"STATIC", L"", SS_OWNERDRAW, L"IPTV Scanner 雷达图标", FontKind::Normal, true);
        add(Subtitle, L"STATIC", L"发现频道，看清细节。原生 Windows · 独立扫描与详情队列", SS_LEFT | SS_NOPREFIX,
            nullptr, FontKind::Small, true);
        button(Start, L"开始扫描(&S)", true);
        button(Stop, L"全部停止(&T)", true);
        button(ProbeSelected, L"补全所选详情(&P)", true);
        button(Save, L"保存 M3U(&E)", true);
        add(Feedback, L"STATIC", L"就绪 · 可开始扫描或选择频道查看详情。", SS_LEFT | SS_NOPREFIX,
            L"操作反馈与错误信息", FontKind::Small, true);
        sectionTitle(ScanTitle, L"01", L"扫描设置");
        label(AdapterLabel, L"网络接口 / IPv4");
        add(AdapterBox, WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL, L"网络接口与 IPv4 地址");
        button(Refresh, L"刷新(&R)");
        label(FirstLabel, L"开始地址"); edit(First, L"239.49.0.0", L"扫描开始 IPv4 地址", false, FontKind::Mono);
        label(LastLabel, L"结束地址"); edit(Last, L"239.49.0.255", L"扫描结束 IPv4 地址", false, FontKind::Mono);
        label(PortLabel, L"端口（可选）"); edit(Port, L"", L"组播端口，留空自动发现", true, FontKind::Mono);
        SendMessageW(get(Port), EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"自动发现"));
        label(IntervalLabel, L"观察时间 / ms"); edit(Interval, L"3000", L"每个地址观察时间，150 至 60000 毫秒", true, FontKind::Mono);
        label(ThreadsLabel, L"线程 / 1–32", FontKind::Small); edit(Threads, L"4", L"扫描线程数，1 至 32", true, FontKind::Mono);
        label(ScanHint, L"并发越高，占用带宽越多。", FontKind::Tiny);
        label(Estimate, L"", FontKind::Small);
        sectionTitle(ProbeTitle, L"02", L"频道详情");
        add(ProbeEnabled, L"BUTTON", L"获取频道详情（独立队列）", WS_TABSTOP | BS_AUTOCHECKBOX, L"启用频道详情探测");
        Button_SetCheck(get(ProbeEnabled), BST_CHECKED);
        label(ConcurrencyLabel, L"探测并发 / 1–4"); edit(Concurrency, L"2", L"独立详情探测并发，1 至 4", true, FontKind::Mono);
        label(TimeoutLabel, L"单频道超时 / 秒"); edit(Timeout, L"8", L"单频道详情探测超时，1 至 30 秒", true, FontKind::Mono);
        label(ProbeHint, L"独立于扫描计时。失败不删频道，不影响导出。", FontKind::Tiny);
        sectionTitle(OutputTitle, L"03", L"输出设置");
        label(DirectoryLabel, L"输出目录"); edit(Directory, L".\\", L"输出目录，点反斜杠表示程序所在目录");
        button(Browse, L"浏览…");
        label(FilenameLabel, L"输出文件名"); edit(Filename, L"", L"输出文件名，留空使用本次固定自动名称");
        button(AutoName, L"自动命名");
        label(PrefixLabel, L"前置地址（可选）"); edit(Prefix, L"http://192.168.10.1:5140", L"HTTP 转发前置地址，留空导出原始组播地址", false, FontKind::Mono);
        add(NamePreference, L"BUTTON", L"优先使用频道名；未知回退为地址", WS_TABSTOP | BS_AUTOCHECKBOX, L"导出时优先使用频道名称");
        Button_SetCheck(get(NamePreference), BST_CHECKED);
        label(OutputHint, L".\\ 相对于程序目录。前置地址留空使用 rtp:// 或 udp://；自动名称仅在加载 / 开始扫描时确定。");
        readOnly(Target, L"完整输出文件路径与校验信息", FontKind::Mono);
        label(ProgressTitle, L"扫描进度", FontKind::Heading);
        label(ScanStatus, L"等待开始 · 尚未发现频道");
        add(Progress, L"STATIC", L"", SS_OWNERDRAW, L"扫描地址完成进度");
        label(QueueStatus, L"");
        label(ResultsTitle, L"频道列表", FontKind::Heading);
        label(SelectionStatus, L"已发现 0 · 已勾选 0");
        add(SelectAll, L"BUTTON", L"全选", BS_AUTOCHECKBOX | WS_TABSTOP, L"全选或取消全选所有频道");
        add(ScanElapsed, L"STATIC", L"已用时  00:00:00", SS_OWNERDRAW, L"扫描已用时间", FontKind::Clock);
        add(Results, WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_SHAREIMAGELISTS,
            L"频道结果，空格切换勾选，左右滚动查看媒体列", FontKind::Normal);
        ListView_SetExtendedListViewStyle(get(Results), LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        ListView_SetBkColor(get(Results), Paper);
        ListView_SetTextBkColor(get(Results), Paper);
        ListView_SetTextColor(get(Results), TableText);
        const wchar_t* columns[] = {L"频道名称", L"RTP / UDP 地址", L"视频编码", L"分辨率", L"帧率", L"接收码率（估算）", L"音频"};
        const int widths[] = {220, 230, 94, 110, 64, 124, 228};
        for (int i = 0; i < static_cast<int>(std::size(columns)); ++i) {
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            column.pszText = const_cast<wchar_t*>(columns[i]);
            column.cx = i == 1 ? addressColumnWidth() : px(widths[i]); column.iSubItem = i;
            ListView_InsertColumn(get(Results), i, &column);
        }
        HWND resultsHeader = ListView_GetHeader(get(Results));
        SendMessageW(resultsHeader, WM_SETFONT, reinterpret_cast<WPARAM>(smallFont), TRUE);
        SetWindowSubclass(resultsHeader, headerProcedure, 2, reinterpret_cast<DWORD_PTR>(this));
        configureListMetrics();
        label(ResultsHint, L"勾选用于导出；截图 / 改名仅作用于当前高亮行。双击名称或 F2 编辑。", FontKind::Tiny);
        label(InspectorTitle, L"当前频道详情", FontKind::Heading);
        readOnly(InspectorName, L"当前频道名称", FontKind::Detail);
        readOnly(InspectorAddress, L"当前频道完整组播地址", FontKind::Mono);
        readOnly(Inspector, L"当前选中频道的媒体信息、探测状态及备注", FontKind::Small);
        button(Resolution, L"按分辨率选择…"); button(Rename, L"编辑名称"); button(Capture, L"重新获取截图");
        add(Thumbnail, L"STATIC", L"当前频道截图", SS_OWNERDRAW, L"当前高亮频道截图，保持完整画面比例");
        label(CaptureStatus, L"高亮选中一个频道后手动获取截图。");
        SetWindowLongPtrW(get(Results), GWL_STYLE, GetWindowLongPtrW(get(Results), GWL_STYLE) | LVS_EDITLABELS);
        SetWindowSubclass(get(Results), featureControlProcedure, 71, reinterpret_cast<DWORD_PTR>(this));
        SetWindowSubclass(get(Resolution), featureControlProcedure, 71, reinterpret_cast<DWORD_PTR>(this));
        createResolutionPanel();
        label(PreviewTitle, L"M3U 播放列表预览", FontKind::Heading);
        button(Copy, L"复制内容(&C)");
        readOnly(Preview, L"仅含勾选频道的 M3U 播放列表预览", FontKind::Mono);
        label(OutputStatus, L"");
        add(DetailState, L"STATIC", L"", SS_OWNERDRAW, L"当前频道详情状态", FontKind::Tiny);
        label(ProgressHint, L"独立详情队列", FontKind::Tiny);
        label(TimerHint, L"扫描结束即停止计时", FontKind::Tiny);
        label(TargetTitle, L"输出目标", FontKind::Tiny);
        label(SyncStatus, L"与勾选和频道名同步", FontKind::Tiny);
        if (controls.size() != static_cast<size_t>(SyncStatus - Title)) return false;
        autoFilename = scanner::automaticFilename();
        layout();
        SendMessageW(get(AdapterBox), CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), px(24));
        SendMessageW(get(Filename), EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(autoFilename.c_str()));
        SendMessageW(get(AdapterBox), CB_SETITEMHEIGHT, 0, px(28));
        SendMessageW(get(AdapterBox), CB_SETDROPPEDWIDTH, px(620), 0);
        updateEstimate(); updateInspector(); updateOutput(); updateEnabled();
        setText(get(Feedback), L"正在初始化抓包引擎并枚举本机网卡；不会自动扫描或加入组播。");
        layout();
        if (!SetTimer(window, PollTimer, 200, nullptr)) return false;
        PostMessageW(window, InitializeMessage, 0, 0);
        return true;
    }

    void place(int id, int x, int y, int width, int height, bool fixed = false) {
        const Placement item{get(id), px(x), px(y) - (fixed ? 0 : scroll), px(std::max(1, width)), px(height)};
        if (fixed) SetWindowPos(item.control, nullptr, item.x, item.y, item.width, item.height,
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_NOCOPYBITS);
        else contentPositions.push_back(item);
    }
    void card(int x, int y, int width, int height) {
        cards.push_back({px(x), px(y) - scroll, px(x + width), px(y + height) - scroll});
    }
    #include "ui_layout.inl"
    void moveContent() const {
        // Same-parent batch: do not copy old pixels or repaint halfway through.
        // Some themed controls erase on WM_WINDOWPOSCHANGED even with
        // SWP_NOREDRAW. Freeze the whole subtree during the geometry transaction.
        std::vector<HWND> redraw;
        for (const auto& item : contentPositions)
            if (GetWindowLongPtrW(item.control, GWL_STYLE) & WS_VISIBLE) redraw.push_back(item.control);
        const bool visible = (GetWindowLongPtrW(view, GWL_STYLE) & WS_VISIBLE) != 0;
        for (HWND control : redraw) SendMessageW(control, WM_SETREDRAW, FALSE, 0);
        if (visible) SendMessageW(view, WM_SETREDRAW, FALSE, 0);
        constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_NOCOPYBITS;
        HDWP batch = BeginDeferWindowPos(static_cast<int>(contentPositions.size()));
        for (const auto& item : contentPositions) {
            if (!batch) break;
            batch = DeferWindowPos(batch, item.control, nullptr, item.x, item.y, item.width, item.height, flags);
        }
        if (!batch || !EndDeferWindowPos(batch)) {
            // Low-resource fallback keeps the same drawing transaction.
            for (const auto& item : contentPositions)
                SetWindowPos(item.control, nullptr, item.x, item.y, item.width, item.height, flags);
        }
        for (HWND control : redraw) SendMessageW(control, WM_SETREDRAW, TRUE, 0);
        if (visible) SendMessageW(view, WM_SETREDRAW, TRUE, 0);
    }
    static void repaintTree(HWND target) {
        RedrawWindow(target, nullptr, nullptr,
            RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }
    void scrollTo(int position) {
        const int next = std::clamp(position, 0, std::max(0, contentHeight - viewportHeight));
        if (next == scroll) return;
        const int delta = scroll - next;
        layoutActive = true;
        scroll = next;
        for (auto& item : contentPositions) item.y += delta;
        for (auto& card : cards) OffsetRect(&card, 0, delta);
        moveContent();
        SCROLLINFO info{sizeof(SCROLLINFO), SIF_POS}; info.nPos = scroll;
        SetScrollInfo(view, SB_VERT, &info, FALSE);
        layoutActive = false;
        // Invalidate exposed background AND all descendants (including partially
        // clipped edits/list view). Do not use ScrollWindowEx/SW_SCROLLCHILDREN.
        repaintTree(view);
    }
    void scrollMessage(WPARAM parameter) {
        SCROLLINFO info{sizeof(SCROLLINFO), SIF_ALL}; GetScrollInfo(view, SB_VERT, &info);
        int next = scroll;
        switch (LOWORD(parameter)) {
        case SB_LINEUP: next -= px(36); break;
        case SB_LINEDOWN: next += px(36); break;
        case SB_PAGEUP: next -= std::max(px(36), viewportHeight - px(36)); break;
        case SB_PAGEDOWN: next += std::max(px(36), viewportHeight - px(36)); break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: next = info.nTrackPos; break;
        case SB_TOP: next = 0; break;
        case SB_BOTTOM: next = contentHeight; break;
        default: return;
        }
        scrollTo(next);
    }
    void wheel(WPARAM parameter) {
        wheelRemainder += GET_WHEEL_DELTA_WPARAM(parameter);
        const int notches = wheelRemainder / WHEEL_DELTA;
        wheelRemainder %= WHEEL_DELTA;
        closeResolution(false);
        UINT lines = 3; SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        const int amount = lines == WHEEL_PAGESCROLL ? std::max(px(36), viewportHeight - px(36)) : px(18) * static_cast<int>(std::min(lines, 20u));
        scrollTo(scroll - notches * amount);
    }
    void reveal(HWND control) {
        if (!view || GetParent(control) != view || layoutActive) return;
        RECT area{}; GetWindowRect(control, &area);
        MapWindowPoints(nullptr, view, reinterpret_cast<POINT*>(&area), 2);
        if (area.top < px(6)) scrollTo(scroll + area.top - px(6));
        else if (area.bottom > viewportHeight - px(6)) scrollTo(scroll + area.bottom - viewportHeight + px(6));
    }
    void paintView(HDC dc) const {
        RECT client{}; GetClientRect(view, &client); FillRect(dc, &client, backgroundBrush);
        HPEN pen = CreatePen(PS_SOLID, 1, Border);
        HGDIOBJ oldPen = SelectObject(dc, pen), oldBrush = SelectObject(dc, paperBrush);
        for (const RECT& area : cards) RoundRect(dc, area.left, area.top, area.right, area.bottom, px(14), px(14));
        SelectObject(dc, oldPen); SelectObject(dc, oldBrush); DeleteObject(pen);
        HPEN shade = CreatePen(PS_SOLID, 1, PanelShadow);
        oldPen = SelectObject(dc, shade);
        for (const RECT& area : cards) { MoveToEx(dc, area.left + px(8), area.bottom + 1, nullptr); LineTo(dc, area.right - px(8), area.bottom + 1); }
        SelectObject(dc, oldPen); DeleteObject(shade);
        auto bounds = [&](int id) { RECT r{}; GetWindowRect(get(id), &r); MapWindowPoints(nullptr, view, reinterpret_cast<POINT*>(&r), 2); return r; };
        for (int id : {Results, Preview}) { RECT r = bounds(id); InflateRect(&r, 1, 1); rounded(dc, r, id == Preview ? HeaderFill : Paper, Border, 4); }
        RECT target = bounds(Target), title = bounds(TargetTitle); target.top = title.top - px(8); InflateRect(&target, px(9), px(8));
        rounded(dc, target, HeaderFill, HeaderFill, 4);
        RECT heading = bounds(InspectorTitle), name = bounds(InspectorName), detail = bounds(Inspector);
        HPEN rule = CreatePen(PS_SOLID, 1, RGB(239,242,247)); auto previous = SelectObject(dc, rule);
        MoveToEx(dc, heading.left, name.top - px(10), nullptr); LineTo(dc, detail.right, name.top - px(10));
        SelectObject(dc, previous); DeleteObject(rule);
    }
    void paintHeader(HDC dc) const {
        HWND header = get(Results) ? ListView_GetHeader(get(Results)) : nullptr;
        if (!header) return;
        RECT area{}; GetClientRect(header, &area);
        HBRUSH fill = CreateSolidBrush(HeaderFill); FillRect(dc, &area, fill); DeleteObject(fill);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, TableHeaderText);
        HGDIOBJ oldFont = SelectObject(dc, tinyFont);
        const int columns = Header_GetItemCount(header);
        for (int i = 0; i < columns; ++i) {
            RECT cell{};
            if (!Header_GetItemRect(header, i, &cell)) continue;
            wchar_t label[128]{};
            HDITEMW item{}; item.mask = HDI_TEXT; item.pszText = label; item.cchTextMax = 128;
            Header_GetItem(header, i, &item);
            cell.left += px(i == 0 ? 28 : 7); cell.right -= px(7);
            DrawTextW(dc, label, -1, &cell, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
        SelectObject(dc, oldFont);
        HPEN rule = CreatePen(PS_SOLID, 1, Border);
        HGDIOBJ oldPen = SelectObject(dc, rule);
        MoveToEx(dc, area.left, area.bottom - 1, nullptr); LineTo(dc, area.right, area.bottom - 1);
        SelectObject(dc, oldPen); DeleteObject(rule);
    }
    LRESULT colorControl(UINT message, WPARAM parameter, LPARAM child) const {
        HDC dc = reinterpret_cast<HDC>(parameter);
        HWND target = reinterpret_cast<HWND>(child);
        SetTextColor(dc, IsWindowEnabled(target) ? Ink : Muted);
        if (target == get(Title)) SetTextColor(dc, Ink);
        for (const auto& item : controls) {
            if (item.window != target) continue;
            if (item.font == FontKind::Heading) SetTextColor(dc, Ink);
            if (item.font == FontKind::Detail) SetTextColor(dc, NameText);
            if (item.font == FontKind::Small) SetTextColor(dc, LabelText);
            if (item.font == FontKind::Mono && (target == get(InspectorAddress) || target == get(Target))) SetTextColor(dc, DetailMono);
            if (item.font == FontKind::Clock) SetTextColor(dc, ClockText);
        }
        if (target == get(ScanHint) || target == get(Estimate) || target == get(OutputHint) ||
            target == get(ProbeHint) || target == get(ResultsHint) || target == get(ScanStatus) ||
            target == get(QueueStatus) || target == get(Feedback)) SetTextColor(dc, Muted);
        if (target == get(SelectionStatus) || target == get(CaptureStatus) || target == get(Subtitle) || target == get(ProgressHint) || target == get(TimerHint) || target == get(TargetTitle)) SetTextColor(dc, Muted);
        if (target == get(SyncStatus)) SetTextColor(dc, RGB(121,154,139));
        if (target == get(Feedback)) {
            const std::wstring feedbackText = text(target);
            const bool failed = feedbackText.find(L"失败") != std::wstring::npos || feedbackText.find(L"无法") != std::wstring::npos ||
                feedbackText.find(L"错误") != std::wstring::npos;
            SetTextColor(dc, failed ? RGB(176, 78, 66) : RGB(90, 109, 134));
        }
        const bool fixedLabel = target == get(Title) || target == get(Subtitle) || target == get(Feedback);
        const bool code = target == get(Preview) || target == get(Target) || target == get(TargetTitle);
        SetBkColor(dc, fixedLabel ? Background : code ? HeaderFill : Paper);
        if (message == WM_CTLCOLORSTATIC) SetBkMode(dc, TRANSPARENT);
        return reinterpret_cast<LRESULT>(fixedLabel ? backgroundBrush : code ? codeBrush : paperBrush);
    }

    int messageBox(const std::wstring& value, const wchar_t* caption, UINT flags) {
        ++modalDepth;
        const int result = MessageBoxW(window, value.c_str(), caption, flags);
        --modalDepth;
        return result;
    }
    void feedback(const std::wstring& value, bool dialog = false) {
        setText(get(Feedback), value);
        if (dialog) messageBox(value, L"IPTV Scanner", MB_OK | MB_ICONWARNING);
    }
    template<class Function> void safely(Function&& operation) {
        try { operation(); }
        catch (const std::exception& error) {
            refreshingOutput = false; syncing = false;
            feedback(L"操作失败：" + scanner::fromUtf8(error.what()) + L"\r\n请检查输入、文件路径及系统资源。");
        }
    }
    bool invalid(int id, const std::wstring& message) {
        feedback(message, true); SetFocus(get(id)); reveal(get(id));
        SendMessageW(get(id), EM_SETSEL, 0, -1);
        return false;
    }
    void refreshAdapters() {
        if (statistics.busy || closing) return;
        std::string previous;
        std::uint32_t previousIp = 0;
        const LRESULT old = SendMessageW(get(AdapterBox), CB_GETCURSEL, 0, 0);
        if (old >= 0 && static_cast<size_t>(old) < adapters.size()) {
            previous = adapters[static_cast<size_t>(old)].captureName; previousIp = adapters[static_cast<size_t>(old)].ipv4;
        }
        std::wstring error;
        if (!ready) ready = engine.initialize(error);
        initialized = true;
        adapters.clear(); SendMessageW(get(AdapterBox), CB_RESETCONTENT, 0, 0);
        if (ready) adapters = engine.adapters(error);
        int selection = 0;
        for (size_t i = 0; i < adapters.size(); ++i) {
            const auto& adapter = adapters[i];
            const std::wstring name = (adapter.label.empty() ? scanner::fromUtf8(adapter.captureName) : adapter.label) + L"  ·  " + scanner::ipText(adapter.ipv4);
            SendMessageW(get(AdapterBox), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
            if (adapter.captureName == previous && adapter.ipv4 == previousIp) selection = static_cast<int>(i);
        }
        if (!adapters.empty()) SendMessageW(get(AdapterBox), CB_SETCURSEL, selection, 0);
        if (!ready) {
            feedback(L"抓包引擎不可用：" + error + L"\r\n请安装 / 修复 Npcap（https://npcap.com，建议启用 WinPcap API-compatible Mode），必要时检查管理员权限，然后点“刷新”。界面与输出设置仍可使用。");
        } else if (!error.empty()) feedback(L"网卡枚举提示：" + error);
        else if (adapters.empty()) feedback(L"没有可用的 IPv4 抓包网卡。请检查网卡连接、IPv4 配置和 Npcap 权限，再点“刷新”。");
        else feedback(L"就绪。请选择 IPTV 所在的真实网卡；只有点击“开始扫描”才会加入指定范围的组播。默认输出目录：" + scanner::executableDirectory());
        updateEnabled();
    }
    bool options(scanner::ScanOptions& result) {
        const LRESULT selected = SendMessageW(get(AdapterBox), CB_GETCURSEL, 0, 0);
        if (!ready || selected < 0 || static_cast<size_t>(selected) >= adapters.size())
            return invalid(AdapterBox, L"请先刷新并选择可用的 IPv4 网络接口。若缺少 Npcap，请安装后重试。");
        result.adapter = adapters[static_cast<size_t>(selected)];
        if (!scanner::parseIpv4(trim(text(get(First))), result.first)) return invalid(First, L"开始地址必须是有效的 IPv4 地址。");
        if (!scanner::parseIpv4(trim(text(get(Last))), result.last)) return invalid(Last, L"结束地址必须是有效的 IPv4 地址。");
        if ((result.first & 0xf0000000u) != 0xe0000000u || (result.last & 0xf0000000u) != 0xe0000000u || result.first > result.last)
            return invalid(First, L"请输入递增的 IPv4 组播范围（224.0.0.0–239.255.255.255）。");
        const auto port = trim(text(get(Port)));
        result.port = 0;
        if (!port.empty() && !unsignedNumber(port, 1, 65535, result.port)) return invalid(Port, L"端口请留空自动发现，或填写 1–65535 的整数。");
        if (!unsignedNumber(text(get(Interval)), 150, 60000, result.intervalMs)) return invalid(Interval, L"观察时间必须是 150–60000 毫秒的整数。");
        if (!unsignedNumber(text(get(Threads)), 1, 32, result.threads)) return invalid(Threads, L"扫描线程数必须是 1–32 的整数。");
        result.probeEnabled = Button_GetCheck(get(ProbeEnabled)) == BST_CHECKED;
        // Disabled probe edits are intentionally not parsed; scan-only accepts their stale contents.
        if (result.probeEnabled) {
            if (!unsignedNumber(text(get(Concurrency)), 1, 4, result.probeConcurrency)) return invalid(Concurrency, L"详情探测并发必须是 1–4 的整数。");
            if (!unsignedNumber(text(get(Timeout)), 1, 30, result.probeTimeoutSeconds)) return invalid(Timeout, L"单频道详情超时必须是 1–30 秒的整数。");
        }
        const std::wstring error = scanner::validateScan(result);
        if (!error.empty()) { feedback(error, true); return false; }
        return true;
    }
    void updateEstimate() {
        std::uint32_t first = 0, last = 0; unsigned interval = 0, threads = 0;
        if (!scanner::parseIpv4(trim(text(get(First))), first) || !scanner::parseIpv4(trim(text(get(Last))), last) ||
            first > last || (first & 0xf0000000u) != 0xe0000000u || (last & 0xf0000000u) != 0xe0000000u ||
            !unsignedNumber(text(get(Interval)), 150, 60000, interval) || !unsignedNumber(text(get(Threads)), 1, 32, threads)) {
            setText(get(Estimate), L"请填写有效范围\r\n及观察时间 / 线程数"); return;
        }
        const std::uint64_t count = static_cast<std::uint64_t>(last) - first + 1;
        const std::uint64_t seconds = (((count + threads - 1) / threads) * interval + 999) / 1000;
        const auto duration = seconds >= 86400 ? std::to_wstring(seconds / 86400) + L" 天 " +
            std::to_wstring((seconds / 3600) % 24) + L" 时" : std::to_wstring(seconds / 60) + L" 分 " +
            std::to_wstring(seconds % 60) + L" 秒";
        setText(get(Estimate), L"预计约 " + duration + L"\r\n地址 " + std::to_wstring(count) + L"·不含开销");
    }
    bool hasIncompleteSelection() const {
        for (const auto& row : rows) if (checked.count(row.channel.key()) && row.channel.state != scanner::ProbeState::Complete) return true;
        return false;
    }
    void updateEnabled() {
        const bool idle = !statistics.busy && !captureBusy && !closing;
        const int configuration[] = {AdapterBox, Refresh, First, Last, Port, Interval, Threads, ProbeEnabled};
        for (int id : configuration) EnableWindow(get(id), idle);
        const bool probing = Button_GetCheck(get(ProbeEnabled)) == BST_CHECKED;
        EnableWindow(get(Concurrency), idle && probing); EnableWindow(get(Timeout), idle && probing);
        EnableWindow(get(Start), idle && ready && !adapters.empty());
        EnableWindow(get(Stop), (statistics.busy || captureBusy) && !stopRequested);
        EnableWindow(get(ProbeSelected), idle && ready && probing && hasIncompleteSelection());
        // Output stays editable, selectable, copyable and exportable throughout cancellation.
        EnableWindow(get(Save), !checked.empty()); EnableWindow(get(Copy), !checked.empty());
        EnableWindow(get(SelectAll), !rows.empty());
        EnableWindow(get(Resolution), !rows.empty());
        EnableWindow(get(Rename), highlightedKey() != 0 && !closing);
        EnableWindow(get(Capture), ready && highlightedKey() != 0 && !captureBusy && !closing);
    }
    void start() {
        if (statistics.busy || captureBusy || closing) return;
        scanner::ScanOptions configuration;
        if (!options(configuration)) return;
        if (!rows.empty() && messageBox(L"开始新的扫描将替换当前结果。是否继续？\n如需保留，请先保存 M3U。", L"开始新的扫描", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
        if (closing) return;
        std::wstring error;
        if (!engine.start(configuration, error)) { feedback(L"无法开始扫描：" + error, true); return; }
        autoFilename = scanner::automaticFilename();
        SendMessageW(get(Filename), EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(autoFilename.c_str()));
        stopRequested = false; previousEngineError.clear(); outputDirty = true;
        feedback(L"正在扫描。扫描进度与详情队列独立；扫描到达 100% 后，详情工作可能仍在运行。");
        finishEditing(true);
        closeResolution(false);
        ++captureJob; captureBusy = false; completedCaptureJob = captureJob;
        frames.clear(); captureNotes.clear(); manualNames.clear();
        selectionMode = scanner::SelectionMode::All; resolutionMask = 0;
        syncing = true;
        ListView_DeleteAllItems(get(Results));
        rows.clear(); checked.clear();
        syncing = false; outputDirty = true; checkNewRows = true;
        updateSelectionControls();
        poll();
    }
    void probeSelected() {
        if (statistics.busy || captureBusy || closing) return;
        scanner::ScanOptions configuration;
        if (!options(configuration)) return;
        std::vector<std::uint64_t> keys;
        for (const auto& row : rows) if (checked.count(row.channel.key()) && row.channel.state != scanner::ProbeState::Complete) keys.push_back(row.channel.key());
        if (keys.empty()) { feedback(L"请勾选至少一个详情尚未完成的频道。", true); return; }
        std::wstring error;
        if (!engine.probeSelected(configuration, keys, error)) { feedback(L"无法补全详情：" + error, true); return; }
        stopRequested = false; previousEngineError.clear();
        feedback(L"正在补全勾选频道的详情；不重新扫描，保留已知信息。探测失败或超时仍可导出。");
        poll();
    }
    void requestStop() {
        if ((!statistics.busy && !captureBusy) || stopRequested) return;
        stopRequested = true; stopCapture(); engine.stop();
        feedback(closing ? L"正在取消任务并等待所有工作线程退出；退出后自动关闭窗口。" : L"已请求全部停止。正在等待工作线程退出，已发现频道和已知详情仍可导出。");
        updateEnabled();
    }

    std::array<std::wstring, 7> cells(const scanner::Channel& channel) const {
        const auto& media = channel.media;
        return {scanner::channelName(channel),
            std::wstring(channel.transport == scanner::Transport::Rtp ? L"rtp://" : L"udp://") + scanner::address(channel),
            known(media.video), known(media.resolution), known(media.fps), known(scanner::bitrateText(media.bitrate)), known(media.audio)};
    }
    void updateRows(const std::vector<scanner::Channel>& incoming) {
        HWND list = get(Results);
        auto keyAt = [&](int index) -> std::uint64_t {
            return index >= 0 && static_cast<size_t>(index) < rows.size() ? rows[static_cast<size_t>(index)].channel.key() : 0;
        };
        const auto selectedKey = keyAt(ListView_GetNextItem(list, -1, LVNI_SELECTED));
        const auto focusedKey = keyAt(ListView_GetNextItem(list, -1, LVNI_FOCUSED));
        std::unordered_set<std::uint64_t> present;
        present.reserve(incoming.size());
        for (const auto& channel : incoming) present.insert(channel.key());
        syncing = true;
        // Retain item identities and native selection/scroll state; never rebuild on a timer tick.
        for (size_t i = rows.size(); i > 0; --i) {
            const auto key = rows[i - 1].channel.key();
            if (!present.count(key)) {
                ListView_DeleteItem(list, static_cast<int>(i - 1));
                checked.erase(key); rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(i - 1)); outputDirty = true;
            }
        }
        std::unordered_map<std::uint64_t, size_t> index;
        index.reserve(rows.size() + incoming.size());
        for (size_t i = 0; i < rows.size(); ++i) index.emplace(rows[i].channel.key(), i);
        for (auto channel : incoming) {
            const auto manual = manualNames.find(channel.key());
            if (manual != manualNames.end()) channel.userName = manual->second;
            const auto key = channel.key();
            auto values = cells(channel);
            const auto found = index.find(key);
            if (found == index.end()) {
                const int rowIndex = static_cast<int>(rows.size());
                LVITEMW item{}; item.mask = LVIF_TEXT; item.iItem = rowIndex; item.pszText = values[0].data();
                if (ListView_InsertItem(list, &item) < 0) continue;
                for (int column = 1; column < static_cast<int>(values.size()); ++column) ListView_SetItemText(list, rowIndex, column, values[static_cast<size_t>(column)].data());
                rows.push_back({channel, std::move(values)}); index.emplace(key, rows.size() - 1);
                if (selectionMode == scanner::SelectionMode::All ||
                    (selectionMode == scanner::SelectionMode::Resolution && scanner::resolutionMatches(channel, resolutionMask)) ||
                    (selectionMode == scanner::SelectionMode::Manual && checkNewRows)) checked.insert(key);
                ListView_SetCheckState(list, rowIndex, checked.count(key) != 0);
                outputDirty = true;
            } else {
                Row& row = rows[found->second];
                if (row.channel.media.name != channel.media.name) outputDirty = true;
                for (int column = 0; column < static_cast<int>(values.size()); ++column) {
                    if (row.cells[static_cast<size_t>(column)] != values[static_cast<size_t>(column)])
                        ListView_SetItemText(list, static_cast<int>(found->second), column, values[static_cast<size_t>(column)].data());
                }
                row.channel = channel; row.cells = std::move(values);
                if (selectionMode != scanner::SelectionMode::Manual) {
                    const bool selected = selectionMode == scanner::SelectionMode::All ||
                        (selectionMode == scanner::SelectionMode::Resolution && scanner::resolutionMatches(channel, resolutionMask));
                    if (selected) checked.insert(key); else checked.erase(key);
                    if ((ListView_GetCheckState(list, static_cast<int>(found->second)) != FALSE) != selected) {
                        ListView_SetCheckState(list, static_cast<int>(found->second), selected); outputDirty = true;
                    }
                }
            }
        }
        auto restore = [&](std::uint64_t key, UINT state, UINT search) {
            const auto found = index.find(key);
            if (key && found != index.end()) {
                const int target = static_cast<int>(found->second);
                if (ListView_GetNextItem(list, -1, search) != target) ListView_SetItemState(list, target, state, state);
            }
        };
        restore(selectedKey, LVIS_SELECTED, LVNI_SELECTED); restore(focusedKey, LVIS_FOCUSED, LVNI_FOCUSED);
        if (!rows.empty() && ListView_GetNextItem(list, -1, LVNI_SELECTED) < 0)
            ListView_SetItemState(list, 0, LVIS_SELECTED, LVIS_SELECTED);
        syncing = false;
        updateSelectionText(); updateInspector();
    }
    void updateSelectionText() {
        setText(get(SelectionStatus), L"已发现 " + std::to_wstring(rows.size()) + L" · 已勾选 " + std::to_wstring(checked.size()) + L"（仅导出勾选项）");
        updateSelectionControls();
    }
    void selectAll(bool value) {
        checkNewRows = value;
        selectionMode = value ? scanner::SelectionMode::All : scanner::SelectionMode::None;
        resolutionMask = 0; applySelection();
    }
    void applySelection() {
        syncing = true; checked.clear();
        for (size_t i = 0; i < rows.size(); ++i) {
            const bool value = selectionMode == scanner::SelectionMode::All ||
                (selectionMode == scanner::SelectionMode::Resolution && scanner::resolutionMatches(rows[i].channel, resolutionMask));
            if (value) checked.insert(rows[i].channel.key());
            if ((ListView_GetCheckState(get(Results), static_cast<int>(i)) != FALSE) != value)
                ListView_SetCheckState(get(Results), static_cast<int>(i), value);
        }
        syncing = false; outputDirty = true;
        updateSelectionText(); updateOutput(); updateEnabled();
    }
    void updateInspector() {
        updateCaptureInspector();
        const int selected = ListView_GetNextItem(get(Results), -1, LVNI_SELECTED);
        if (selected < 0 || static_cast<size_t>(selected) >= rows.size()) {
            setText(get(DetailState), L"未选择");
            setText(get(InspectorName), L"尚未选择频道");
            setText(get(InspectorAddress), L"单击一行查看媒体参数、探测状态与备注");
            setText(get(Inspector), L"勾选框只决定输出内容；双击名称、F2 或“编辑名称”可改名。未知字段不影响地址保存。");
            return;
        }
        const auto& channel = rows[static_cast<size_t>(selected)].channel;
        const auto& media = channel.media;
        setText(get(DetailState), scanner::stateText(channel.state));
        setText(get(InspectorName), scanner::channelName(channel));
        setText(get(InspectorAddress), std::wstring(channel.transport == scanner::Transport::Rtp ? L"rtp://" : L"udp://") + scanner::address(channel));
        std::wstring details = L"视频\t" + known(media.video) + L" · " + known(media.resolution) + L" · " + known(media.fps);
        details += L"\r\n音频\t" + known(media.audio);
        details += L"\r\n服务商\t" + known(media.provider) + L" · 节目号 " + known(media.serviceId);
        details += L"\r\n码率（估算）\t" + known(scanner::bitrateText(media.bitrate));
        details += L"\r\n状态\t" + scanner::stateText(channel.state);
        details += L"\r\n备注\t";
        if (!channel.note.empty()) details += channel.note;
        else {
            switch (channel.state) {
            case scanner::ProbeState::Unprobed: details += L"尚未探测；开启详情探测后可补全所选。"; break;
            case scanner::ProbeState::Waiting: details += L"在独立详情队列中等待，可先导出。"; break;
            case scanner::ProbeState::Active: details += L"正在接收和解析，可先导出或全部停止。"; break;
            case scanner::ProbeState::Complete: details += L"已获取详情；这不是播放验证。"; break;
            case scanner::ProbeState::Partial: details += L"仅获取部分字段；流可能未携带其余信息，可重试。"; break;
            case scanner::ProbeState::TimedOut: details += L"达到单频道探测时限；已知信息保留，可重试。"; break;
            case scanner::ProbeState::Cancelled: details += L"探测已取消；已知信息保留，可重试。"; break;
            case scanner::ProbeState::Failed: details += L"探测失败；请检查网络及引擎反馈，可重试。"; break;
            }
        }
        details += L"\r\n提示\t媒体参数不代表解码成功、流畅度或实际可播放。";
        setText(get(Inspector), windowsLines(details));
    }
    void updateProgress() {
        const std::wstring state = stopRequested && statistics.busy ? L"停止中，等待线程退出" :
            statistics.scanning ? L"扫描中" : statistics.busy ? L"扫描已结束，详情 / 工作线程处理中" : statistics.stopped ? L"已停止" : L"就绪";
        const std::uint64_t percent = statistics.total ? std::min<std::uint64_t>(100, statistics.scanned * 100 / statistics.total) : 0;
        setText(get(ScanStatus), state + L" · 地址 " + std::to_wstring(statistics.scanned) + L" / " + std::to_wstring(statistics.total) + L" · " + std::to_wstring(percent) + L"%");
        progressPermille = statistics.total ? static_cast<int>(std::min<std::uint64_t>(1000, statistics.scanned * 1000 / statistics.total)) : 0;
        if (IsWindow(get(Progress))) InvalidateRect(get(Progress), nullptr, FALSE);
        unsigned unprobed = 0;
        for (const auto& row : rows) if (row.channel.state == scanner::ProbeState::Unprobed) ++unprobed;
        setText(get(ScanElapsed), L"已用时  " + scanner::elapsedText(statistics.scanElapsedMs));
        setText(get(QueueStatus), L"等待 " + std::to_wstring(statistics.waiting) + L"   探测中 " + std::to_wstring(statistics.active) +
            L"   完成 " + std::to_wstring(statistics.complete) + L"   部分 " + std::to_wstring(statistics.partial) +
            L"   超时 " + std::to_wstring(statistics.timedOut) + L"   取消 " + std::to_wstring(statistics.cancelled) +
            L"   失败 " + std::to_wstring(statistics.failed) + L"   未探测 " + std::to_wstring(unprobed));
    }
    void poll() {
        if (!initialized) return;
        std::vector<scanner::Channel> channels;
        scanner::CaptureResult captureResult; engine.captureSnapshot(captureResult); acceptCapture(captureResult);
        const bool wasBusy = statistics.busy;
        engine.snapshot(statistics, channels);
        updateRows(channels);
        updateProgress();
        if (ready && !statistics.error.empty() && statistics.error != previousEngineError) {
            previousEngineError = statistics.error; feedback(L"引擎反馈：" + statistics.error + L"\r\n已发现结果保留，可勾选导出。");
        } else if (wasBusy && !statistics.busy && !captureBusy && statistics.error.empty()) {
            feedback(statistics.stopped || stopRequested ? L"所有任务已停止，工作线程已退出。已有频道与详情保留，可补全所选或保存 M3U。" : L"所有工作线程已退出。可查看详情、补全所选或保存勾选频道的 M3U。");
        }
        if (!statistics.busy && !captureBusy) stopRequested = false;
        updateEnabled();
        if (outputDirty) updateOutput();
        if (closing && !statistics.busy && !captureBusy && modalDepth == 0) DestroyWindow(window);
        else if (smoke && ++smokeTicks >= 6) PostMessageW(window, WM_CLOSE, 0, 0);
    }
    scanner::OutputOptions outputOptions() const {
        scanner::OutputOptions result;
        result.directory = text(get(Directory)); result.filename = trim(text(get(Filename)));
        if (result.filename.empty()) result.filename = autoFilename;
        result.prefix = text(get(Prefix)); result.useChannelName = Button_GetCheck(get(NamePreference)) == BST_CHECKED;
        return result;
    }
    std::vector<scanner::Channel> selectedChannels() const {
        std::vector<scanner::Channel> selected;
        selected.reserve(checked.size());
        for (const auto& row : rows) if (checked.count(row.channel.key())) selected.push_back(row.channel);
        return selected;
    }
    void updateOutput() {
        if (refreshingOutput || !get(Preview)) return;
        refreshingOutput = true;
        const auto configuration = outputOptions();
        const auto selected = selectedChannels();
        playlistText = scanner::playlist(selected, configuration);
        setText(get(Preview), windowsLines(playlistText));
        const auto error = scanner::validateOutput(configuration);
        setText(get(Target), error.empty() ? scanner::outputPath(configuration) : L"输出设置需修正：" + error);
        setText(get(OutputStatus), error.empty() ? L"仅含 " + std::to_wstring(selected.size()) + L" 个勾选频道 · UTF-8 M3U\r\n未知 / 失败 / 探测中均可保存。" : L"输出设置有误，详见输出路径框；保存时将提示。");
        outputDirty = false; refreshingOutput = false;
    }
    void browse() {
        IFileOpenDialog* dialog = nullptr;
        HRESULT result = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog, reinterpret_cast<void**>(&dialog));
        if (FAILED(result)) { feedback(L"无法打开系统文件夹选择器。请直接输入输出目录。", true); return; }
        DWORD flags = 0; dialog->GetOptions(&flags);
        dialog->SetOptions(flags | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
        dialog->SetTitle(L"选择 M3U 输出目录");
        ++modalDepth;
        result = dialog->Show(window);
        --modalDepth;
        if (SUCCEEDED(result)) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                    SetWindowTextW(get(Directory), path); CoTaskMemFree(path);
                } else feedback(L"选择的项目没有可用的文件系统路径。", true);
                item->Release();
            } else feedback(L"无法读取选择的文件夹。", true);
        } else if (result != HRESULT_FROM_WIN32(ERROR_CANCELLED)) feedback(L"文件夹选择器返回错误。可直接编辑输出目录。", true);
        dialog->Release();
    }
    void copy() {
        if (checked.empty()) { feedback(L"请先勾选要复制的频道。", true); return; }
        updateOutput();
        const std::wstring value = windowsLines(playlistText);
        const SIZE_T bytes = (value.size() + 1) * sizeof(wchar_t);
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (!memory) { feedback(L"无法分配剪贴板内存。", true); return; }
        void* destination = GlobalLock(memory);
        if (!destination) { GlobalFree(memory); feedback(L"无法访问剪贴板内存。", true); return; }
        CopyMemory(destination, value.c_str(), bytes); GlobalUnlock(memory);
        if (!OpenClipboard(window)) { GlobalFree(memory); feedback(L"剪贴板正被占用，请稍后重试。", true); return; }
        const bool success = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
        CloseClipboard();
        if (!success) { GlobalFree(memory); feedback(L"复制到剪贴板失败。", true); }
        else feedback(L"已复制勾选频道的 M3U 文本。");
    }
    void save() {
        const auto selected = selectedChannels();
        if (selected.empty()) { feedback(L"请至少勾选一个频道后再保存。", true); return; }
        const auto configuration = outputOptions();
        const auto validation = scanner::validateOutput(configuration);
        if (!validation.empty()) { feedback(L"输出设置无效：" + validation, true); return; }
        const auto path = scanner::outputPath(configuration);
        const DWORD attributes = GetFileAttributesW(path.c_str());
        bool overwrite = false;
        if (attributes != INVALID_FILE_ATTRIBUTES) {
            if (attributes & FILE_ATTRIBUTE_DIRECTORY) { feedback(L"目标路径是目录，请修改输出文件名。", true); return; }
            overwrite = messageBox(L"目标文件已存在，是否覆盖？\r\n\r\n" + path, L"确认覆盖 M3U", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES;
            if (!overwrite) { feedback(L"已取消覆盖；原文件未更改。"); return; }
        }
        // Core validates paths, performs UTF-8 conversion and uses safe no-overwrite creation.
        // If another process creates the file after this check, the helper must fail, not overwrite.
        std::wstring error;
        if (!scanner::savePlaylist(path, scanner::playlist(selected, configuration), overwrite, error)) {
            feedback(L"保存失败：" + error + L"\r\n目标：" + path, true); return;
        }
        feedback(L"已保存 " + std::to_wstring(selected.size()) + L" 个勾选频道（UTF-8）：" + path);
    }
    void command(int id, int notification) {
        if (smoke && (id == Start || id == ProbeSelected || id == Save)) return;
        if (notification == EN_CHANGE) {
            if (id == First || id == Last || id == Interval || id == Threads) updateEstimate();
            if (id == Directory || id == Filename || id == Prefix) { outputDirty = true; updateOutput(); }
            return;
        }
        if (notification != BN_CLICKED) return;
        switch (id) {
        case Start: start(); break;
        case Stop: requestStop(); break;
        case ProbeSelected: probeSelected(); break;
        case Refresh: refreshAdapters(); break;
        case ProbeEnabled: updateEnabled(); break;
        case Browse: browse(); break;
        case AutoName: SetWindowTextW(get(Filename), L""); outputDirty = true; updateOutput(); break;
        case NamePreference: outputDirty = true; updateOutput(); break;
        case SelectAll: selectAll(Button_GetCheck(get(SelectAll)) == BST_CHECKED); break;
        case Resolution: toggleResolution(); break;
        case Rename: beginRename(); break;
        case Capture: startCapture(); break;
        case Copy: copy(); break;
        case Save: save(); break;
        default: break;
        }
    }
    LRESULT notify(NMHDR* header) {
        if (header->idFrom == Results) {
            if (header->code == LVN_BEGINLABELEDITW) return beginLabelEdit(reinterpret_cast<NMLVDISPINFOW*>(header));
            if (header->code == LVN_ENDLABELEDITW) return endLabelEdit(reinterpret_cast<NMLVDISPINFOW*>(header));
            if (header->code == LVN_KEYDOWN && reinterpret_cast<NMLVKEYDOWN*>(header)->wVKey == VK_F2) { beginRename(); return 0; }
            if (header->code == NM_DBLCLK) { beginRename(); return 0; }
            if (header->code == NM_CUSTOMDRAW) {
                auto* draw = reinterpret_cast<NMLVCUSTOMDRAW*>(header);
                if (draw->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                if (draw->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) return paintListRow(draw);
            }
            if (header->code == LVN_ITEMCHANGED && !syncing) {
                auto* changed = reinterpret_cast<NMLISTVIEW*>(header);
                if (changed->iItem >= 0 && static_cast<size_t>(changed->iItem) < rows.size() && (changed->uChanged & LVIF_STATE)) {
                    if ((changed->uOldState ^ changed->uNewState) & LVIS_STATEIMAGEMASK) {
                        const auto key = rows[static_cast<size_t>(changed->iItem)].channel.key();
                        if (ListView_GetCheckState(get(Results), changed->iItem)) checked.insert(key); else checked.erase(key);
                        selectionMode = scanner::SelectionMode::Manual; resolutionMask = 0;
                        closeResolution(false);
                        outputDirty = true; updateSelectionText(); updateOutput(); updateEnabled();
                    }
                    if ((changed->uOldState ^ changed->uNewState) & LVIS_SELECTED) { updateInspector(); updateEnabled(); }
                }
            }
        }
        // Buttons are owner-drawn through WM_DRAWITEM; do not let a second theme path repaint them.
        return 0;
    }
    void close() {
        // Read a fresh busy value rather than trusting the last 200 ms tick.
        scanner::Statistics current; std::vector<scanner::Channel> channels;
        engine.snapshot(current, channels); statistics = current;
        scanner::CaptureResult captureResult; engine.captureSnapshot(captureResult); acceptCapture(captureResult);
        closing = true; closeResolution(false);
        if (statistics.busy || captureBusy) {
            requestStop();
            feedback(L"正在取消并等待全部工作线程退出；已有结果仍保留。");
            updateEnabled();
        } else if (modalDepth == 0) DestroyWindow(window);
    }
};

LRESULT CALLBACK controlProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR subclass, DWORD_PTR reference) {
    auto* app = reinterpret_cast<App*>(reference);
    const int id = GetDlgCtrlID(window);
    const bool field = app->inputField(id);
    if (field && message == WM_NCCALCSIZE) {
        DefSubclassProc(window, message, wParam, lParam);
        RECT& r = *reinterpret_cast<RECT*>(lParam);
        HDC dc = GetDC(window); auto old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(window, WM_GETFONT, 0, 0)));
        TEXTMETRICW metric{}; GetTextMetricsW(dc, &metric); SelectObject(dc, old); ReleaseDC(window, dc);
        const int inset = std::max(1L, (r.bottom - r.top - metric.tmHeight) / 2);
        r.top += inset; r.bottom -= inset; r.left += app->px(1); r.right -= app->px(1);
        return 0;
    }
    if (field && message == WM_NCPAINT) {
        RECT r{}; GetWindowRect(window, &r); OffsetRect(&r, -r.left, -r.top);
        HDC dc = GetWindowDC(window); RECT client{}; GetClientRect(window, &client);
        POINT origin{}; ClientToScreen(window, &origin); RECT screen{}; GetWindowRect(window, &screen);
        OffsetRect(&client, origin.x - screen.left, origin.y - screen.top);
        ExcludeClipRect(dc, client.left, client.top, client.right, client.bottom);
        app->paintFieldFrame(window, dc, r); ReleaseDC(window, dc); return 0;
    }
    if (field && message == WM_NCHITTEST) return HTCLIENT;
    if (field && (message == WM_SETFOCUS || message == WM_KILLFOCUS || message == WM_SETFONT)) {
        if (message == WM_SETFOCUS) app->reveal(window);
        const auto result = DefSubclassProc(window, message, wParam, lParam);
        if (message == WM_SETFONT) {
            SendMessageW(window, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(app->px(6), app->px(6)));
            SetWindowPos(window, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
        RedrawWindow(window, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE); return result;
    }
    if (message == WM_SETTEXT || message == WM_SIZE || message == WM_SETFONT) {
        const auto result = DefSubclassProc(window, message, wParam, lParam);
        if (message != WM_SIZE && !app->detailFormatting) {
            if (id == Inspector) app->formatDetail();
            if (id == Preview) app->formatPreview();
        }
        app->updateTextViewport(window); return result;
    }
    if (id == AdapterBox && message == WM_PAINT) {
        PAINTSTRUCT paint{}; HDC dc = BeginPaint(window, &paint); RECT r{}; GetClientRect(window, &r);
        app->rounded(dc, r, Paper, FieldLine, 4);
        DRAWITEMSTRUCT item{}; item.CtlID = AdapterBox; item.hwndItem = window; item.hDC = dc;
        item.itemID = static_cast<UINT>(SendMessageW(window, CB_GETCURSEL, 0, 0));
        item.rcItem = r; InflateRect(&item.rcItem, -app->px(1), -app->px(1)); item.rcItem.right -= app->px(23);
        app->drawItem(&item); app->drawIcon(dc, Resolution, r.right-app->px(20), (r.bottom-app->px(14))/2, app->px(14), Muted, Paper);
        EndPaint(window, &paint); return 0;
    }
    if (message == WM_MOUSEMOVE) { TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,window,0}; TrackMouseEvent(&track); InvalidateRect(window,nullptr,FALSE); }
    if (message == WM_MOUSELEAVE) InvalidateRect(window,nullptr,FALSE);
    if (message == WM_SETFOCUS) app->reveal(window);
    if (app->styledCheck(window) && (message == WM_ERASEBKGND || message == WM_PAINT || message == WM_PRINTCLIENT))
        return app->paintCheck(window, message, message == WM_PRINTCLIENT ? reinterpret_cast<HDC>(wParam) : nullptr);
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, controlProcedure, subclass);
    return DefSubclassProc(window, message, wParam, lParam);
}

LRESULT CALLBACK headerProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR reference) {
    auto* app = reinterpret_cast<App*>(reference);
    if (message == HDM_LAYOUT) {
        const auto result = DefSubclassProc(window, message, wParam, lParam);
        auto* layout = reinterpret_cast<HDLAYOUT*>(lParam);
        layout->prc->top += app->px(32) - layout->pwpos->cy; layout->pwpos->cy = app->px(32);
        return result;
    }
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PRINTCLIENT) { app->paintHeader(reinterpret_cast<HDC>(wParam)); return 0; }
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{}; HDC dc = BeginPaint(window, &paint);
        app->paintHeader(dc);
        EndPaint(window, &paint); return 0;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, headerProcedure, 2);
    return DefSubclassProc(window, message, wParam, lParam);
}
LRESULT CALLBACK viewProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (app) {
        switch (message) {
        case WM_COMMAND: return SendMessageW(app->window, message, wParam, lParam);
        case WM_NOTIFY: return SendMessageW(app->window, message, wParam, lParam);
        case WM_DRAWITEM: return app->drawItem(reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
        case WM_VSCROLL: if (!lParam) app->scrollMessage(wParam); return 0;
        case WM_MOUSEWHEEL: app->wheel(wParam); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORBTN: case WM_CTLCOLORLISTBOX:
            return app->colorControl(message, wParam, lParam);
        case WM_PAINT: { PAINTSTRUCT paint{}; HDC dc = BeginPaint(window, &paint); app->paintView(dc); EndPaint(window, &paint); return 0; }
        default: break;
        }
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
LRESULT CALLBACK mainProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        app->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (app) {
        switch (message) {
        case WM_CREATE: {
            bool created = false;
            app->safely([&] { created = app->create(); });
            return created ? 0 : -1;
        }
        case InitializeMessage: app->safely([&] { app->refreshAdapters(); }); return 0;
        case WM_SIZE: if (wParam != SIZE_MINIMIZED) app->safely([&] { app->layout(); }); return 0;
        case WM_GETMINMAXINFO: {
            auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
            const UINT dpi = app->dpi;
            limits->ptMinTrackSize.x = MulDiv(640, static_cast<int>(dpi), 96);
            limits->ptMinTrackSize.y = MulDiv(400, static_cast<int>(dpi), 96);
            return 0;
        }
        case WM_DPICHANGED: {
            const UINT oldDpi = app->dpi;
            app->closeResolution(false); app->dpi = HIWORD(wParam);
            app->scroll = MulDiv(app->scroll, static_cast<int>(app->dpi), static_cast<int>(oldDpi));
            const int columns = Header_GetItemCount(ListView_GetHeader(app->get(Results)));
            for (int i = 0; i < columns; ++i) ListView_SetColumnWidth(app->get(Results), i,
                MulDiv(ListView_GetColumnWidth(app->get(Results), i), static_cast<int>(app->dpi), static_cast<int>(oldDpi)));
            app->makeFonts();
            ListView_SetColumnWidth(app->get(Results), 1, app->addressColumnWidth());
            const auto* proposed = reinterpret_cast<RECT*>(lParam);
            SetWindowPos(window, nullptr, proposed->left, proposed->top, proposed->right - proposed->left,
                proposed->bottom - proposed->top, SWP_NOZORDER | SWP_NOACTIVATE);
            app->layout(); return 0;
        }
        case WM_APP + 3: app->checkResolutionFocus(); return 0;
        case WM_DRAWITEM: return app->drawItem(reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
        case WM_TIMER: if (wParam == PollTimer) app->safely([&] { app->poll(); }); return 0;
        case WM_COMMAND: app->safely([&] { app->command(LOWORD(wParam), HIWORD(wParam)); }); return 0;
        case WM_NOTIFY: {
            LRESULT result = 0;
            app->safely([&] { result = app->notify(reinterpret_cast<NMHDR*>(lParam)); });
            return result;
        }
        case WM_MOUSEWHEEL: app->wheel(wParam); return 0;
        case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORBTN: case WM_CTLCOLORLISTBOX:
            return app->colorControl(message, wParam, lParam);
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{}; HDC dc = BeginPaint(window, &paint);
            RECT client{}; GetClientRect(window, &client); FillRect(dc, &client, app->backgroundBrush);
            EndPaint(window, &paint); return 0;
        }
        case WM_CLOSE: app->safely([&] { app->close(); }); return 0;
        case WM_DESTROY: KillTimer(window, PollTimer); PostQuitMessage(0); return 0;
        case WM_NCDESTROY: SetWindowLongPtrW(window, GWLP_USERDATA, 0); break;
        default: break;
        }
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    // The manifest is authoritative. Runtime fallback also helps an unmanifested developer build.
    using SetAwareness = BOOL(WINAPI*)(HANDLE);
    const auto setAwareness = reinterpret_cast<SetAwareness>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"));
    if (setAwareness) setAwareness(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4))); // PER_MONITOR_AWARE_V2
    else SetProcessDPIAware();
    INITCOMMONCONTROLSEX common{sizeof(INITCOMMONCONTROLSEX), ICC_WIN95_CLASSES | ICC_PROGRESS_CLASS | ICC_LISTVIEW_CLASSES};
    if (!InitCommonControlsEx(&common)) return 2;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int exitCode = 0;
    {
        App app; app.instance = instance;
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv) {
            for (int i = 1; i < argc; ++i) if (std::wstring(argv[i]) == L"--ui-smoke") app.smoke = true;
            LocalFree(argv);
        }
        WNDCLASSEXW mainClass{}; mainClass.cbSize = sizeof(mainClass);
        mainClass.lpfnWndProc = mainProcedure; mainClass.hInstance = instance;
        mainClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        mainClass.hIcon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_SCANNER), IMAGE_ICON,
            GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED));
        mainClass.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_SCANNER), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
        mainClass.lpszClassName = MainClass;
        WNDCLASSEXW viewClass{}; viewClass.cbSize = sizeof(viewClass);
        viewClass.lpfnWndProc = viewProcedure; viewClass.hInstance = instance;
        viewClass.hCursor = mainClass.hCursor; viewClass.lpszClassName = ViewClass;
        if (!mainClass.hIcon || !mainClass.hIconSm || !RegisterClassExW(&mainClass) || !RegisterClassExW(&viewClass)) exitCode = 2;
        else {
            POINT cursor{}; GetCursorPos(&cursor);
            MONITORINFO monitor{}; monitor.cbSize = sizeof(monitor);
            GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &monitor);
            HDC dc = GetDC(nullptr); const int initialDpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96; if (dc) ReleaseDC(nullptr, dc);
            const int availableWidth = static_cast<int>(monitor.rcWork.right - monitor.rcWork.left);
            const int availableHeight = static_cast<int>(monitor.rcWork.bottom - monitor.rcWork.top);
            const int width = std::min(MulDiv(1280, initialDpi, 96), availableWidth - 20);
            const int height = std::min(MulDiv(860, initialDpi, 96), availableHeight - 20);
            HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, MainClass, L"IPTV Scanner · 组播频道扫描器",
                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, monitor.rcWork.left + (availableWidth - width) / 2,
                monitor.rcWork.top + (availableHeight - height) / 2, width, height, nullptr, nullptr, instance, &app);
            if (!window) {
                MessageBoxW(nullptr, L"无法创建完整的原生界面。请检查 Windows 公共控件与系统资源。", L"IPTV Scanner", MB_OK | MB_ICONERROR);
                exitCode = 2;
            } else {
                ShowWindow(window, show); UpdateWindow(window);
                MSG message{};
                while (true) {
                    const BOOL result = GetMessageW(&message, nullptr, 0, 0);
                    if (result <= 0) { exitCode = result == -1 ? 2 : static_cast<int>(message.wParam); break; }
                    if (app.featureMessage(message)) continue;
                    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE && (app.statistics.busy || app.captureBusy)) { app.safely([&] { app.requestStop(); }); continue; }
                    if (message.message == WM_KEYDOWN && message.wParam == 'S' && (GetKeyState(VK_CONTROL) & 0x8000)) { app.safely([&] { app.save(); }); continue; }
                    if (!IsDialogMessageW(window, &message)) { TranslateMessage(&message); DispatchMessageW(&message); }
                }
            }
        }
    }
    if (SUCCEEDED(com)) CoUninitialize();
    // --ui-smoke only opens, initializes/enumerates and closes. It never scans or creates a file.
    // Exit 0 means the UI opened; Npcap / adapter availability is reported in the visible feedback box.
    return exitCode;
}
