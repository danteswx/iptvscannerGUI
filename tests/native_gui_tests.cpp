// Offline tests of the production Win32 App, not a second implementation of the UI.
// Integrated into build-native.cmd; the build links core/engine/media_probe objects
// and the same static FFmpeg libraries as the production executable.
// Build and run all offline suites: cmd /c build-native.cmd
// Do NOT also compile native/main.cpp: it is deliberately included below.
// Run: native_gui_tests.exe <existing-absolute-task-scratch-directory>
// No Npcap initialization, adapter enumeration, sockets, scans or probe jobs occur.
// Startup's posted initialization is discarded and its real poll timer is killed.
// Engine shutdown/timer integration is a separate production-exe --ui-smoke run.
// Layout assertions concern actual child rectangles, not screenshots/text shaping,
// physical monitor transitions, accessibility clients or interactive modal dialogs.
#define wWinMain NativeAppEntry
#include "../native/main.cpp"
#undef wWinMain
#include "../native/service_text.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <system_error>

namespace gui_tests {
namespace fs = std::filesystem;
unsigned assertions = 0;
unsigned blockedDialogs = 0;

void check(bool condition, const std::string& description) {
    ++assertions;
    if (!condition) { std::cerr << "GUI assertion " << assertions << ": " << description << std::endl; throw std::runtime_error(description); }
}

// A regression must fail instead of leaving CI in a modal message loop. This
// thread-local CBT hook only vetoes dialogs; ordinary production controls/window
// procedures and notifications remain untouched. No expected test opens a dialog.
LRESULT CALLBACK rejectDialog(int code, WPARAM parameter, LPARAM details) {
    if (code == HCBT_CREATEWND) {
        wchar_t name[64]{};
        GetClassNameW(reinterpret_cast<HWND>(parameter), name, 64);
        if (std::wstring(name) == L"#32770") {
            ++blockedDialogs;
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, parameter, details);
}

struct Runtime {
    HRESULT com = E_FAIL;
    HHOOK hook = nullptr;
    HINSTANCE instance = GetModuleHandleW(nullptr);
    bool mainRegistered = false, viewRegistered = false;

    void initialize() {
        // This executable has no GUI entry-point call. Set awareness before HWNDs.
        SetProcessDPIAware();
        INITCOMMONCONTROLSEX common{sizeof(INITCOMMONCONTROLSEX),
            ICC_WIN95_CLASSES | ICC_PROGRESS_CLASS | ICC_LISTVIEW_CLASSES};
        check(InitCommonControlsEx(&common) != FALSE, "initialize common controls");
        com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        check(SUCCEEDED(com), "initialize UI-thread COM");
        hook = SetWindowsHookExW(WH_CBT, rejectDialog, nullptr, GetCurrentThreadId());
        check(hook != nullptr, "install fail-fast modal guard");
        for (int size : {16, 24, 32, 48, 64, 128, 256}) {
            HICON icon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_SCANNER), IMAGE_ICON, size, size, 0));
            check(icon != nullptr, "load embedded scanning icon at " + std::to_string(size));
            ICONINFO info{};
            check(GetIconInfo(icon, &info) != FALSE, "read icon bitmap");
            BITMAP bitmap{};
            check(GetObjectW(info.hbmColor, sizeof(bitmap), &bitmap) == sizeof(bitmap) &&
                bitmap.bmWidth == size && bitmap.bmHeight == size, "embedded icon dimensions");
            DeleteObject(info.hbmColor); DeleteObject(info.hbmMask); DestroyIcon(icon);
        }
        WNDCLASSEXW definition{};
        definition.cbSize = sizeof(definition);
        definition.hInstance = instance;
        definition.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        definition.lpszClassName = MainClass;
        definition.lpfnWndProc = mainProcedure;
        mainRegistered = RegisterClassExW(&definition) != 0;
        check(mainRegistered, "register actual main window procedure");
        definition.lpszClassName = ViewClass;
        definition.lpfnWndProc = viewProcedure;
        viewRegistered = RegisterClassExW(&definition) != 0;
        check(viewRegistered, "register actual scroll-view procedure");
    }
    ~Runtime() {
        if (viewRegistered) UnregisterClassW(ViewClass, instance);
        if (mainRegistered) UnregisterClassW(MainClass, instance);
        if (hook) UnhookWindowsHookEx(hook);
        if (SUCCEEDED(com)) CoUninitialize();
    }
};

struct Fixture {
    App app;
    void create(HINSTANCE instance) {
        app.instance = instance;
        // Additional protection against accidental Start/ProbeSelected commands.
        // Export calls App::save directly, only after proving the target is fresh.
        app.smoke = true;
        HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, MainClass, L"Offline native GUI tests",
            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, 0, 0, 1280, 900,
            nullptr, nullptr, instance, &app);
        check(window != nullptr, "create production App and all its controls");
        check(KillTimer(window, PollTimer) != FALSE, "production poll timer was installed");
        MSG message{};
        unsigned initializationMessages = 0;
        while (PeekMessageW(&message, window, InitializeMessage, InitializeMessage, PM_REMOVE))
            ++initializationMessages;
        check(initializationMessages == 1, "discard deferred engine initialization without dispatch");
        while (PeekMessageW(&message, window, WM_TIMER, WM_TIMER, PM_REMOVE)) {}
        check(!app.initialized && !app.ready, "engine remains uninitialized/offline");
        // Do not pump the thread queue: all test input uses synchronous Win32 messages.
    }
    ~Fixture() {
        if (IsWindow(app.window)) DestroyWindow(app.window);
        MSG message{};
        while (PeekMessageW(&message, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE)) {}
    }
};

struct Scratch {
    fs::path directory;
    void create(const wchar_t* argument) {
        const fs::path requested(argument);
        const std::wstring root = requested.root_name().wstring();
        check(requested.is_absolute() && root.size() == 2 && root[1] == L':',
            "scratch must be an explicit absolute local-drive path (no UNC/network output)");
        check(fs::is_directory(requested), "task scratch directory must already exist");
        const auto candidate = fs::canonical(requested) /
            (L"native-gui-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        check(fs::create_directory(candidate), "create private export directory; never reuse existing data");
        directory = candidate;
    }
    ~Scratch() {
        if (!directory.empty()) {
            std::error_code ignored;
            fs::remove_all(directory, ignored);
        }
    }
};

void edit(App& app, int id, const wchar_t* value) {
    check(SetWindowTextW(app.get(id), value) != FALSE, "set edit control " + std::to_string(id));
}
void click(App& app, int id) {
    check(IsWindowEnabled(app.get(id)) != FALSE, "click enabled button " + std::to_string(id));
    SendMessageW(app.get(id), BM_CLICK, 0, 0);
}
bool enabled(const App& app, int id) { return IsWindowEnabled(app.get(id)) != FALSE; }
bool contains(const std::wstring& value, const std::wstring& fragment) {
    return value.find(fragment) != std::wstring::npos;
}
void refreshInjected(App& app, const std::vector<scanner::Channel>& channels) {
    app.updateRows(channels);
    if (app.outputDirty) app.updateOutput();
    app.updateEnabled();
}
std::wstring cell(HWND list, int row, int column) {
    wchar_t buffer[1024]{};
    ListView_GetItemText(list, row, column, buffer, 1024);
    return buffer;
}
void frozen(const App& app, const std::wstring& filename) {
    check(app.autoFilename == filename && app.outputOptions().filename == filename,
        "automatic filename stays frozen across unrelated UI updates");
    check(fs::path(text(app.get(Target))).filename() == fs::path(filename),
        "resolved output target keeps the frozen filename");
}

void defaults(App& app) {
    check(app.controls.size() == static_cast<size_t>(SyncStatus - Title) && !app.get(SelectNone), "complete control set without redundant clear button");
    for (const auto& control : app.controls)
        check(IsWindow(control.window) != FALSE && GetDlgCtrlID(control.window) == control.id,
            "real HWND/control ID " + std::to_string(control.id));
    const std::pair<int, const wchar_t*> values[] = {
        {First, L"239.49.0.0"}, {Last, L"239.49.0.255"}, {Port, L""},
        {Interval, L"3000"}, {Threads, L"4"}, {Concurrency, L"2"}, {Timeout, L"8"},
        {Directory, L".\\"}, {Filename, L""}, {Prefix, L"http://192.168.10.1:5140"}
    };
    for (const auto& value : values)
        check(text(app.get(value.first)) == value.second, "actual default edit " + std::to_string(value.first));
    check(Button_GetCheck(app.get(ProbeEnabled)) == BST_CHECKED, "probe enabled by default");
    check(Button_GetCheck(app.get(NamePreference)) == BST_CHECKED, "channel names preferred by default");
    check(ListView_GetItemCount(app.get(Results)) == 0 && app.rows.empty() && app.checked.empty(),
        "no demo channels or selections at startup");
    const wchar_t* columns[] = {L"频道名称", L"RTP / UDP 地址", L"视频编码", L"分辨率", L"帧率", L"接收码率（估算）", L"音频"};
    check(Header_GetItemCount(ListView_GetHeader(app.get(Results))) == 7, "only seven requested table columns");
    for (int column = 0; column < 7; ++column) {
        wchar_t name[64]{}; LVCOLUMNW definition{};
        definition.mask = LVCF_TEXT; definition.pszText = name; definition.cchTextMax = 64;
        check(ListView_GetColumn(app.get(Results), column, &definition) && std::wstring(name) == columns[column],
            "visible column name and order " + std::to_string(column));
    }
    check((GetWindowLongPtrW(app.view, GWL_EXSTYLE) & WS_EX_COMPOSITED) == 0,
        "scroll view does not recursively composite the independently buffered list");
    check((ListView_GetExtendedListViewStyle(app.get(Results)) & LVS_EX_DOUBLEBUFFER) != 0,
        "channel list retains its own double buffering");
    check((GetWindowLongPtrW(app.window, GWL_EXSTYLE) & WS_EX_COMPOSITED) == 0, "fixed toolbar is not unnecessarily composited");
    check(SendMessageW(app.get(AdapterBox), CB_GETCOUNT, 0, 0) == 0, "no fabricated default adapter");
    check(text(app.get(Preview)) == L"#EXTM3U\r\n", "empty preview contains only M3U header");
    check(app.progressPermille == 0, "empty progress");
    check(contains(text(app.get(InspectorName)), L"尚未选择频道"), "empty inspector explains no selection");
    check(contains(text(app.get(Estimate)), L"256") && contains(text(app.get(Estimate)), L"3 分 12 秒"),
        "default estimate is 256 addresses / 192 seconds");
    for (int id : {Start, Stop, ProbeSelected, Save, Copy, SelectAll})
        check(!enabled(app, id), "empty/offline action disabled " + std::to_string(id));
    check(enabled(app, Concurrency) && enabled(app, Timeout), "probe edits initially enabled");
    const std::wstring filename = app.autoFilename;
    check(filename.size() == 28 && filename.substr(0, 5) == L"IPTV-" && filename.substr(24) == L".m3u",
        "automatic filename has timestamp M3U shape");
    for (size_t index : {size_t{5}, size_t{6}, size_t{7}, size_t{8}, size_t{10}, size_t{11},
             size_t{13}, size_t{14}, size_t{16}, size_t{17}, size_t{19}, size_t{20}, size_t{22}, size_t{23}})
        check(filename[index] >= L'0' && filename[index] <= L'9', "timestamp filename digit");
    check(filename[9] == L'-' && filename[12] == L'-' && filename[15] == L'_' &&
        filename[18] == L'-' && filename[21] == L'-', "timestamp filename separators");
    wchar_t cue[80]{};
    check(SendMessageW(app.get(Filename), EM_GETCUEBANNER, reinterpret_cast<WPARAM>(cue), 80) != FALSE &&
        std::wstring(cue) == filename, "blank filename displays the frozen timestamp cue");
    check(fs::path(text(app.get(Target))).parent_path() == fs::path(scanner::executableDirectory()),
        "default dot-backslash resolves against executable, not working directory");
    // Cross the one-second filename resolution so recomputing on update cannot pass accidentally.
    Sleep(1100);
    app.updateOutput(); app.updateEstimate(); app.updateEnabled(); app.updateRows({});
    SendMessageW(app.window, WM_TIMER, PollTimer, 0); // poll's uninitialized guard, not a real timer tick
    frozen(app, filename);
}

void optionsAndToggles(App& app) {
    app.adapters.push_back({"offline-test-only", L"Offline fixture (never opened)", 0xc0000201u});
    check(SendMessageW(app.get(AdapterBox), CB_ADDSTRING, 0,
        reinterpret_cast<LPARAM>(L"Offline fixture / 192.0.2.1")) >= 0, "inject adapter display only");
    check(SendMessageW(app.get(AdapterBox), CB_SETCURSEL, 0, 0) == 0, "select synthetic adapter");
    app.ready = true; // Only the UI availability flag; Engine::initialize/start are never called.
    app.updateEnabled();
    check(enabled(app, Start), "ready idle adapter enables Start without clicking it");
    scanner::ScanOptions options;
    check(app.options(options), "parse actual default controls without starting engine");
    check(options.first == 0xef310000u && options.last == 0xef3100ffu && options.port == 0 &&
        options.intervalMs == 3000 && options.threads == 4 && options.probeEnabled &&
        options.probeConcurrency == 2 && options.probeTimeoutSeconds == 8, "default parsed scan settings");
    click(app, ProbeEnabled);
    check(Button_GetCheck(app.get(ProbeEnabled)) == BST_UNCHECKED &&
        !enabled(app, Concurrency) && !enabled(app, Timeout), "probe toggle disables both dependent edits");
    edit(app, Concurrency, L"0"); edit(app, Timeout, L"0");
    scanner::ScanOptions scanOnly;
    check(app.options(scanOnly) && !scanOnly.probeEnabled, "disabled stale probe values are not validated");
    edit(app, Concurrency, L"2"); edit(app, Timeout, L"8");
    click(app, ProbeEnabled);
    check(enabled(app, Concurrency) && enabled(app, Timeout), "probe toggle restores dependent edits");
    edit(app, Port, L"65535");
    check(app.options(options) && options.port == 65535, "explicit maximum port through actual edit");
    edit(app, Port, L"");
    check(app.options(options) && options.port == 0, "clearing port restores automatic discovery");
    // Bad scan options use modal feedback; exercise the shared parser nonmodally instead.
    unsigned number = 99;
    for (const auto* bad : {L"", L"-1", L"1.5", L"0", L"33", L"42949672960"})
        check(!unsignedNumber(bad, 1, 32, number), "strict numeric parser rejects malformed/out-of-range input");
    check(unsignedNumber(L" 32 ", 1, 32, number) && number == 32, "trimmed numeric upper bound");
    edit(app, First, L"not-an-ip");
    check(contains(text(app.get(Estimate)), L"请填写有效范围"), "EN_CHANGE updates invalid estimate nonmodally");
    edit(app, First, L"239.49.0.0");
}

void outputValidation(App& app) {
    const auto filename = app.autoFilename;
    const auto originalTarget = text(app.get(Target));
    edit(app, Directory, L"");
    check(text(app.get(Target)) == originalTarget, "empty directory uses executable directory");
    edit(app, Filename, L"   ");
    frozen(app, filename);
    edit(app, Filename, L"manual-export");
    check(fs::path(text(app.get(Target))).filename() == L"manual-export.m3u", "manual filename gains M3U extension");
    click(app, AutoName);
    check(text(app.get(Filename)).empty(), "AutoName clears manual filename");
    frozen(app, filename);
    auto rejected = [&](int id, const wchar_t* value) {
        edit(app, id, value);
        check(!scanner::validateOutput(app.outputOptions()).empty(), "invalid output setting rejected");
        check(contains(text(app.get(Target)), L"输出设置需修正：") &&
            contains(text(app.get(OutputStatus)), L"输出设置有误"), "EN_CHANGE shows inline validation error");
    };
    for (const auto* bad : {L"CON", L"nul.m3u", L"a/b", L"..\\escape", L"a:b", L"a?b", L"a."})
        rejected(Filename, bad);
    edit(app, Filename, L"");
    for (const auto* bad : {L"C:relative", L"bad?directory", L"bad|directory", L"a:b:c"})
        rejected(Directory, bad);
    edit(app, Directory, L".\\");
    for (const auto* bad : {L"ftp://example.invalid", L"http://", L"http://user:pass@example.invalid",
            L"http://example.invalid/?x=y", L"http://example.invalid/#fragment", L"http://bad host"})
        rejected(Prefix, bad);
    for (const auto* good : {L"", L"https://example.invalid:5140/base///", L"http://192.168.10.1:5140"}) {
        edit(app, Prefix, good);
        check(scanner::validateOutput(app.outputOptions()).empty(), "valid empty/HTTP/HTTPS prefix accepted offline");
        frozen(app, filename);
    }
    check(text(app.get(Target)) == originalTarget, "fixing output settings clears validation error");
}

std::vector<scanner::Channel> channels() {
    const scanner::ProbeState states[] = {scanner::ProbeState::Unprobed, scanner::ProbeState::Failed,
        scanner::ProbeState::TimedOut, scanner::ProbeState::Cancelled, scanner::ProbeState::Waiting,
        scanner::ProbeState::Active, scanner::ProbeState::Partial, scanner::ProbeState::Complete};
    std::vector<scanner::Channel> result;
    for (unsigned index = 0; index < 40; ++index) {
        scanner::Channel channel;
        channel.group = 0xef310001u + index;
        channel.port = 8000;
        channel.transport = index % 2 == 0 ? scanner::Transport::Rtp : scanner::Transport::Udp;
        channel.state = states[index % 8];
        result.push_back(channel);
    }
    return result;
}

void tableAndBusyStates(App& app) {
    auto incoming = channels();
    refreshInjected(app, incoming);
    HWND list = app.get(Results);
    check(ListView_GetItemCount(list) == 40 && app.checked.size() == 40, "injected rows auto-check without engine");
    check(app.selectedChannels().size() == 40 && enabled(app, Save) && enabled(app, Copy), "all probe states remain exportable");
    for (int index = 0; index < 8; ++index) {
        ListView_SetItemState(list, index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        check(contains(text(app.get(Inspector)), scanner::stateText(incoming[static_cast<size_t>(index)].state)),
            "probe state retained in selected inspector, not a table column");
        check(cell(list, index, 2) == L"未知", "unknown media column stays unknown");
        check(contains(app.playlistText, scanner::address(incoming[static_cast<size_t>(index)])), "unknown/failed/pending row in preview");
    }
    const int selectedIndex = 20;
    ListView_SetItemState(list, selectedIndex, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetCheckState(list, selectedIndex, FALSE);
    check(app.checked.count(incoming[20].key()) == 0 && app.checked.size() == 39, "native checkbox notification updates selection model");
    check(!contains(app.playlistText, scanner::address(incoming[20])), "unchecked row removed from preview immediately");
    ListView_EnsureVisible(list, selectedIndex, FALSE);
    ListView_Scroll(list, 140, 0);
    const int top = ListView_GetTopIndex(list), horizontal = GetScrollPos(list, SB_HORZ);
    check(top > 0 && horizontal > 0, "establish nonzero native table scroll positions");
    const auto identity = incoming[20].key();
    incoming[20].media.name = scanner::decodeServiceText("\xb8\xfc\xd0\xc2\xc6\xb5\xb5\xc0"); // 更新频道, GB2312
    incoming[20].media.video = L"HEVC";
    incoming[20].media.resolution = L"1920x1080";
    incoming[20].media.provider = L"离线测试服务商";
    incoming[20].media.serviceId = L"42";
    incoming[20].state = scanner::ProbeState::Failed;
    incoming[20].note = L"offline metadata update";
    std::reverse(incoming.begin(), incoming.end());
    refreshInjected(app, incoming);
    check(ListView_GetNextItem(list, -1, LVNI_SELECTED) == selectedIndex &&
        ListView_GetNextItem(list, -1, LVNI_FOCUSED) == selectedIndex && app.rows[20].channel.key() == identity,
        "metadata/reordered snapshot preserves selected and focused row identity");
    check(ListView_GetCheckState(list, selectedIndex) == FALSE && app.checked.count(identity) == 0,
        "metadata update does not re-check user-unchecked row");
    check(ListView_GetTopIndex(list) == top && GetScrollPos(list, SB_HORZ) == horizontal,
        "metadata-only refresh retains vertical and horizontal table scroll");
    check(cell(list, selectedIndex, 0) == L"更新频道" && cell(list, selectedIndex, 2) == L"HEVC" &&
        cell(list, selectedIndex, 3) == L"1920x1080", "native table cells receive new metadata");
    check(contains(text(app.get(InspectorName)), L"更新频道") && contains(text(app.get(Inspector)), L"offline metadata update"),
        "selected inspector refreshes metadata without reselection");
    for (const auto* detail : {L"服务商\t离线测试服务商", L"节目号 42", L"状态\t", L"备注\toffline metadata update"})
        check(contains(text(app.get(Inspector)), detail), "hidden table fields remain in inspector");
    // Deleting a preceding row must restore selection by key, not stale row index.
    const auto removed = app.rows.front().channel.key();
    incoming.erase(std::remove_if(incoming.begin(), incoming.end(), [&](const scanner::Channel& channel) {
        return channel.key() == removed;
    }), incoming.end());
    refreshInjected(app, incoming);
    check(ListView_GetNextItem(list, -1, LVNI_SELECTED) == selectedIndex - 1 &&
        app.rows[19].channel.key() == identity && app.checked.count(removed) == 0, "removed row pruned without losing selected identity");
    if (Button_GetCheck(app.get(SelectAll)) != BST_CHECKED) click(app, SelectAll);
    click(app, SelectAll);
    check(app.checked.empty() && app.selectedChannels().empty() && !enabled(app, Save) && !enabled(app, Copy), "select-none disables export");
    check(text(app.get(Preview)) == L"#EXTM3U\r\n", "select-none clears entries, retains header");
    scanner::Channel extra; extra.group = 0xef3100feu; extra.port = 9000;
    incoming.push_back(extra);
    refreshInjected(app, incoming);
    check(app.checked.empty() && ListView_GetCheckState(list, ListView_GetItemCount(list) - 1) == FALSE,
        "new rows respect select-none policy");
    click(app, SelectAll);
    check(app.checked.size() == incoming.size() && enabled(app, ProbeSelected), "select-all restores export and incomplete probing");
    app.statistics.busy = true;
    app.statistics.scanning = true;
    app.updateEnabled();
    for (int id : {Start, ProbeSelected, AdapterBox, Refresh, First, Last, Port, Interval, Threads, ProbeEnabled, Concurrency, Timeout})
        check(!enabled(app, id), "busy state disables configuration/action " + std::to_string(id));
    check(enabled(app, Stop), "busy state enables Stop");
    for (int id : {Directory, Filename, Prefix, NamePreference, Browse, AutoName, Save, Copy, SelectAll})
        check(enabled(app, id), "busy state preserves output action " + std::to_string(id));
    app.stopRequested = true; app.closing = true; app.updateEnabled();
    check(!enabled(app, Stop) && !enabled(app, Start) && enabled(app, Save) && enabled(app, Copy),
        "cancelling/closing disables duplicate stop but preserves export");
    app.statistics = {}; app.stopRequested = false; app.closing = false; app.updateEnabled();
    check(enabled(app, Start) && enabled(app, ProbeSelected) && !enabled(app, Stop), "idle state restores actions");
    for (auto& channel : incoming) channel.state = scanner::ProbeState::Complete;
    refreshInjected(app, incoming);
    check(!enabled(app, ProbeSelected) && enabled(app, Save), "completed-only selection disables reprobe, not export");
}

RECT relativeRect(HWND child, HWND parent) {
    RECT rectangle{};
    check(GetWindowRect(child, &rectangle) != FALSE, "read actual child rectangle");
    MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&rectangle), 2);
    return rectangle;
}
void childBounds(App& app) {
    RECT client{}, viewport{};
    check(GetClientRect(app.window, &client) != FALSE && GetClientRect(app.view, &viewport) != FALSE, "read layout client rectangles");
    const auto view = relativeRect(app.view, app.window);
    check(view.left >= 0 && view.right <= client.right && view.top >= 0 && view.bottom <= client.bottom,
        "scroll viewport fits main client");
    check(app.cards.size() == 7 && app.contentHeight > app.viewportHeight, "all cards laid out with scrollable overflow");
    for (const auto& control : app.controls) {
        const HWND parent = GetParent(control.window);
        const auto area = relativeRect(control.window, parent);
        const auto suffix = " for control " + std::to_string(control.id) + " at DPI " + std::to_string(app.dpi);
        check(area.right > area.left && area.bottom > area.top, "positive child size" + suffix);
        if (parent == app.view) {
            check(area.left >= 0 && area.right <= viewport.right + 1, "no horizontal clipping" + suffix);
            // Offscreen content is intentional; test bounds in the scroll content coordinate system.
            check(area.top + app.scroll >= 0 && area.bottom + app.scroll <= app.contentHeight + 1,
                "child fits logical scroll content" + suffix);
            const bool inCard = std::any_of(app.cards.begin(), app.cards.end(), [&](const RECT& card) {
                return area.left >= card.left && area.right <= card.right + 1 &&
                    area.top >= card.top && area.bottom <= card.bottom + 1;
            });
            check(inCard, "content child fits its card" + suffix);
        } else {
            check(parent == app.window && area.left >= 0 && area.top >= 0 &&
                area.right <= client.right + 1 && area.bottom <= client.bottom + 1, "fixed child fits client" + suffix);
            check(area.bottom <= view.top || area.top >= view.bottom, "fixed child does not overlap scrolling viewport" + suffix);
        }
    }
}
void resize(App& app, int width, int height) {
    check(SetWindowPos(app.window, nullptr, 0, 0, width, height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE,
        "resize actual top-level window");
    RECT rectangle{}; GetWindowRect(app.window, &rectangle);
    check(rectangle.right - rectangle.left == width && rectangle.bottom - rectangle.top == height,
        "requested outer-window test dimensions applied (requested=" + std::to_string(width) + "x" + std::to_string(height) +
        ", actual=" + std::to_string(rectangle.right - rectangle.left) + "x" + std::to_string(rectangle.bottom - rectangle.top) + ")");
    app.scrollTo(0); app.layout();
}
void dpiMessage(App& app, UINT dpi) {
    RECT proposed{};
    check(GetWindowRect(app.window, &proposed) != FALSE, "obtain DPI suggested rectangle");
    SendMessageW(app.window, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&proposed));
    check(app.dpi == dpi && app.px(96) == static_cast<int>(dpi), "production DPI message updates scaling");
}

struct PaintAudit {
    App& app;
    unsigned earlyPaints = 0, unsafeMoves = 0, fixedMoves = 0, moves = 0, paints = 0;
    int earlyControl = 0; UINT earlyMessage = 0;
    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                      UINT_PTR, DWORD_PTR data) {
        auto& audit = *reinterpret_cast<PaintAudit*>(data);
        if (message == WM_PAINT || message == WM_ERASEBKGND) {
            ++audit.paints;
            // viewProcedure deliberately handles WM_ERASEBKGND as a no-op;
            // themed children can request it during relocation without any draw.
            const bool draws = message == WM_PAINT || window != audit.app.view;
            if (draws && audit.app.layoutActive) {
                ++audit.earlyPaints; audit.earlyControl = GetDlgCtrlID(window); audit.earlyMessage = message;
            }
        }
        if (message == WM_WINDOWPOSCHANGING) {
            const auto& position = *reinterpret_cast<WINDOWPOS*>(lParam);
            if (!(position.flags & SWP_NOMOVE)) {
                ++audit.moves;
                if (GetParent(window) != audit.app.view) ++audit.fixedMoves;
                if (!(position.flags & SWP_NOREDRAW) || !(position.flags & SWP_NOCOPYBITS)) ++audit.unsafeMoves;
            }
        }
        return DefSubclassProc(window, message, wParam, lParam);
    }
    explicit PaintAudit(App& value) : app(value) {
        for (const auto& control : app.controls)
            check(SetWindowSubclass(control.window, procedure, 76, reinterpret_cast<DWORD_PTR>(this)) != FALSE, "install paint observer");
        check(SetWindowSubclass(app.view, procedure, 76, reinterpret_cast<DWORD_PTR>(this)) != FALSE, "observe viewport painting");
    }
    ~PaintAudit() {
        for (const auto& control : app.controls) RemoveWindowSubclass(control.window, procedure, 76);
        RemoveWindowSubclass(app.view, procedure, 76);
    }
};
BOOL exposedUpdate(HWND window, RECT& bounds) {
    // WS_CLIPCHILDREN may retain invalid pixels underneath child HWNDs even
    // after the paint queue is empty. Only exposed parent pixels can be stale.
    HRGN update = CreateRectRgn(0, 0, 0, 0);
    check(update != nullptr && GetUpdateRgn(window, update, FALSE) != ERROR, "read viewport update region");
    RECT client{}; GetClientRect(window, &client);
    HRGN clip = CreateRectRgnIndirect(&client);
    CombineRgn(update, update, clip, RGN_AND);
    for (HWND child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        if (!IsWindowVisible(child)) continue;
        RECT rectangle = relativeRect(child, window);
        SetRectRgn(clip, rectangle.left, rectangle.top, rectangle.right, rectangle.bottom);
        CombineRgn(update, update, clip, RGN_DIFF);
    }
    const int result = GetRgnBox(update, &bounds);
    DeleteObject(clip); DeleteObject(update);
    return result != NULLREGION;
}
void drainPaintMessages(App& app) {
    // Common controls can invalidate their parent while painting. Model the
    // production message loop, but dispatch ONLY paints (never engine/timer jobs).
    MSG message{}; unsigned processed = 0;
    while (processed < 256 && PeekMessageW(&message, app.window, WM_PAINT, WM_PAINT, PM_REMOVE)) {
        DispatchMessageW(&message); ++processed;
    }
    check(processed < 256, "paint queue settles without a redraw loop");
}
void scrollPainting(App& app) {
    ShowWindow(app.window, SW_SHOWNOACTIVATE);
    App::repaintTree(app.window);
    check(IsWindowVisible(app.window) != FALSE, "paint audit uses a visible offline test window");
    for (UINT dpi : {96u, 144u, 192u}) {
        dpiMessage(app, dpi);
        resize(app, app.px(dpi == 192 ? 640 : dpi == 144 ? 780 : 1280), app.px(dpi == 192 ? 480 : 640));
        app.scrollTo(0);
        drainPaintMessages(app);
        const auto original = app.contentPositions;
        const auto originalCards = app.cards;
        PaintAudit audit(app);
        const int bottom = app.contentHeight - app.viewportHeight;
        for (int turn = 0; turn < 24; ++turn) {
            const int target = turn % 2 ? bottom - turn * app.px(7) : (turn + 1) * app.px(11);
            app.scrollTo(target);
            drainPaintMessages(app);
            check(GetScrollPos(app.view, SB_VERT) == app.scroll, "native scrollbar tracks content position");
            RECT dirty{};
            const BOOL pending = exposedUpdate(app.view, dirty);
            check(pending == FALSE, "exposed viewport pixels repainted after scroll (turn=" +
                std::to_string(turn) + ", scroll=" + std::to_string(app.scroll) + ", paints=" +
                std::to_string(audit.paints) + ", dirty=" + std::to_string(dirty.top) + ".." + std::to_string(dirty.bottom) + ")");
            for (size_t i = 0; i < app.contentPositions.size(); ++i) {
                const auto& item = app.contentPositions[i];
                check(item.y + app.scroll == original[i].y && item.x == original[i].x,
                    "scroll translates cached layout without drift");
                const auto bounds = relativeRect(item.control, app.view);
                check(bounds.top == item.y, "actual control and cached scroll position agree");
            }
            for (size_t i = 0; i < app.cards.size(); ++i)
                check(app.cards[i].top + app.scroll == originalCards[i].top, "card background stays aligned");
        }
        app.scrollTo(0);
        drainPaintMessages(app);
        childBounds(app);
        check(audit.moves > 0 && audit.paints > 0, "exercise real window moves and painting (moves=" +
            std::to_string(audit.moves) + ", paints=" + std::to_string(audit.paints) + ")");
        check(audit.earlyPaints == 0, "no partial-layout paint/erase (count=" + std::to_string(audit.earlyPaints) +
            ", id=" + std::to_string(audit.earlyControl) + ", msg=" + std::to_string(audit.earlyMessage) + ")");
        check(audit.unsafeMoves == 0, "all scrolled controls suppress redraw and old-pixel copying");
        check(audit.fixedMoves == 0, "scroll does not relayout fixed toolbar or viewport");
    }
    dpiMessage(app, 96);
    resize(app, 900, 700);
    ShowWindow(app.window, SW_HIDE);
}
void layoutAndScroll(App& app) {
    dpiMessage(app, 96);
    for (const auto& size : {std::pair<int, int>{780, 600}, std::pair<int, int>{1280, 900}}) {
        resize(app, size.first, size.second);
        childBounds(app);
        SendMessageW(app.view, WM_VSCROLL, SB_BOTTOM, 0);
        check(app.scroll == app.contentHeight - app.viewportHeight, "bottom scroll clamps exactly");
        childBounds(app);
        const auto preview = relativeRect(app.get(Preview), app.view);
        check(preview.top >= 0 && preview.bottom <= app.viewportHeight, "bottom scroll reveals full preview");
        SendMessageW(app.view, WM_VSCROLL, SB_TOP, 0);
        check(app.scroll == 0, "top scroll restores origin");
        SendMessageW(app.view, WM_VSCROLL, SB_LINEDOWN, 0);
        check(app.scroll == app.px(36), "line scroll uses DPI-scaled increment");
        SendMessageW(app.view, WM_VSCROLL, SB_LINEUP, 0);
        check(app.scroll == 0, "line-up reverses line-down");
        SendMessageW(app.view, WM_VSCROLL, SB_PAGEDOWN, 0);
        check(app.scroll == std::min(app.contentHeight - app.viewportHeight,
            std::max(app.px(36), app.viewportHeight - app.px(36))), "page scroll preserves overlap");
        app.scrollTo(-100);
        check(app.scroll == 0, "negative scroll clamps to zero");
        app.scrollTo((std::numeric_limits<int>::max)());
        check(app.scroll == app.contentHeight - app.viewportHeight, "oversized scroll clamps to content end");
        app.reveal(app.get(First));
        const auto first = relativeRect(app.get(First), app.view);
        check(first.top >= app.px(6) && first.bottom <= app.viewportHeight, "focus reveal scrolls upward to input");
        app.reveal(app.get(Preview));
        const auto revealed = relativeRect(app.get(Preview), app.view);
        check(revealed.top >= 0 && revealed.bottom <= app.viewportHeight - app.px(6), "focus reveal scrolls downward to preview");
        SCROLLINFO info{}; info.cbSize = sizeof(info); info.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        check(GetScrollInfo(app.view, SB_VERT, &info) != FALSE && info.nPos == app.scroll &&
            info.nMax == app.contentHeight - 1 && info.nPage == static_cast<UINT>(app.viewportHeight), "native scrollbar reflects layout model");
    }
    app.scrollTo(0); app.wheelRemainder = 0;
    const auto halfDown = MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA / 2));
    SendMessageW(app.view, WM_MOUSEWHEEL, halfDown, 0);
    check(app.scroll == 0 && app.wheelRemainder == -WHEEL_DELTA / 2, "high-resolution wheel accumulates partial notch");
    UINT lines = 3;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    const int amount = lines == WHEEL_PAGESCROLL ? std::max(app.px(36), app.viewportHeight - app.px(36)) :
        app.px(18) * static_cast<int>(std::min(lines, 20u));
    SendMessageW(app.view, WM_MOUSEWHEEL, halfDown, 0);
    check(app.wheelRemainder == 0 && app.scroll == std::min(amount, app.contentHeight - app.viewportHeight),
        "wheel respects current system setting (including zero/page scrolling)");
    app.scrollTo(100);
    const int width = ListView_GetColumnWidth(app.get(Results), 0);
    dpiMessage(app, 192);
    check(app.scroll == 200 && ListView_GetColumnWidth(app.get(Results), 0) == width * 2, "DPI change scales scroll and native columns");
    LOGFONTW fontDescription{};
    check(GetObjectW(app.normalFont, static_cast<int>(sizeof(fontDescription)), &fontDescription) == static_cast<int>(sizeof(fontDescription)) &&
        fontDescription.lfHeight == -app.px(12), "DPI change rebuilds body font at 12 logical pixels");
    check(reinterpret_cast<HFONT>(SendMessageW(app.get(First), WM_GETFONT, 0, 0)) == app.monoFont, "replacement font applied to child");
    MINMAXINFO limits{};
    SendMessageW(app.window, WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&limits));
    check(limits.ptMinTrackSize.x == 1280 && limits.ptMinTrackSize.y == 800, "DPI-aware minimum window size");
    childBounds(app); // 1280x900 physical pixels at 200% exercises the narrow stacked layout.
    dpiMessage(app, 96);
    check(app.scroll == 100 && ListView_GetColumnWidth(app.get(Results), 0) == width, "DPI round-trip preserves dimensions");
    resize(app, 1600, 900); app.scrollTo(0);
    const auto brand = relativeRect(app.get(BrandMark), app.window);
    const auto feedback = relativeRect(app.get(Feedback), app.window);
    const auto table = relativeRect(app.get(Results), app.view);
    const auto shot = relativeRect(app.get(Thumbnail), app.view);
    const auto firstCard = app.cards.front();
    check(brand.left == firstCard.left && brand.top == 17 && feedback.left == firstCard.left && feedback.top == 80,
        "fixed header and scrolled cards share the same centering baseline");
    const auto resolution = relativeRect(app.get(Resolution), app.view);
    check(table.top == 190 && resolution.top == 151, "compact toolbar and 32px table header layout");
    check(relativeRect(app.get(Rename), app.view).top == resolution.top && relativeRect(app.get(Capture), app.view).top == resolution.top,
        "rename and screenshot actions align with resolution control");
    const auto detail = relativeRect(app.get(Inspector), app.view), heading = relativeRect(app.get(InspectorTitle), app.view);
    check(shot.right - shot.left == 480 && shot.bottom - shot.top == 270 && shot.top == heading.top && shot.left - detail.right == 24,
        "large screenshot aligns to detail heading with a controlled 24px gap");
    HWND field = app.get(Threads); RECT fieldBounds{}, inner{}; POINT inset{};
    GetWindowRect(field, &fieldBounds); GetClientRect(field, &inner); ClientToScreen(field, &inset);
    check(inset.y - fieldBounds.top >= 3 && std::abs((inset.y - fieldBounds.top) - (fieldBounds.bottom - inset.y - inner.bottom)) <= 1 &&
        LOWORD(SendMessageW(field, EM_GETMARGINS, 0, 0)) >= 5, "numeric input: centered client and padded text");
    {
        HWND header = ListView_GetHeader(app.get(Results));
        RECT headerRect{}; GetClientRect(header, &headerRect);
        HDC screenDC = GetDC(app.window), memory = CreateCompatibleDC(screenDC);
        HBITMAP canvas = CreateCompatibleBitmap(screenDC, headerRect.right, headerRect.bottom);
        HGDIOBJ previous = SelectObject(memory, canvas);
        SendMessageW(header, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(memory), PRF_CLIENT);
        const COLORREF headerPixel = GetPixel(memory, app.px(3), headerRect.bottom / 2);
        SelectObject(memory, previous); DeleteObject(canvas); DeleteDC(memory); ReleaseDC(app.window, screenDC);
        check(headerPixel == RGB(246, 248, 251), "flat table header paints the design fill instead of the themed grey band");
        check(reinterpret_cast<HFONT>(SendMessageW(app.get(ScanTitle), WM_GETFONT, 0, 0)) == app.headingFont &&
            reinterpret_cast<HFONT>(SendMessageW(app.get(FirstLabel), WM_GETFONT, 0, 0)) == app.smallFont &&
            reinterpret_cast<HFONT>(SendMessageW(app.get(InspectorName), WM_GETFONT, 0, 0)) == app.detailFont,
            "heading, field label and detail name use distinct type sizes");
    }
    {
        HWND inspector = app.get(Inspector);
        wchar_t className[32]{};
        GetClassNameW(inspector, className, 32);
        SetWindowTextW(inspector, L"单行详情");
        const LONG_PTR style = GetWindowLongPtrW(inspector, GWL_STYLE);
        check(_wcsicmp(className, MSFTEDIT_CLASS) == 0, "inspector uses native RichEdit with text selection and formatted columns");
        check((style & WS_TABSTOP) != 0 && (style & ES_READONLY) != 0 && (style & ES_MULTILINE) != 0 && (style & WS_VSCROLL) == 0 && (style & WS_BORDER) == 0,
            "inspector retains tab-stop, read-only, multiline scrolling without sunken border");
        SetFocus(inspector);
        check(GetFocus() == inspector, "inspector accepts keyboard focus");
        std::wstring longDetail = L"长频道详情回归校验\r\n";
        for (int line = 0; line < 14; ++line) longDetail += L"扩展详情行 " + std::to_wstring(line) + L"：完整保留不截断，支持键盘全选复制\r\n";
        SetWindowTextW(inspector, longDetail.c_str());
        check((GetWindowLongPtrW(inspector, GWL_STYLE) & WS_VSCROLL) != 0, "long detail enables scrollbar");
        SendMessageW(inspector, EM_LINESCROLL, 0, 12);
        check(SendMessageW(inspector, EM_GETFIRSTVISIBLELINE, 0, 0) > 0, "long detail scrolls to later lines");
        SendMessageW(inspector, EM_SETSEL, 0, -1);
        DWORD selStart = 0, selEnd = 0;
        SendMessageW(inspector, EM_GETSEL, reinterpret_cast<WPARAM>(&selStart), reinterpret_cast<LPARAM>(&selEnd));
        std::wstring selectedText(longDetail.size() + 2, L'\0');
        const auto selectedLength = SendMessageW(inspector, EM_GETSELTEXT, 0, reinterpret_cast<LPARAM>(selectedText.data()));
        selectedText.resize(static_cast<size_t>(selectedLength));
        std::wstring expected = longDetail; expected.erase(std::remove(expected.begin(), expected.end(), L'\n'), expected.end());
        check(selStart == 0 && selectedText == expected, "inspector selects full untruncated detail text");
    }
    resize(app, 1280, 900); app.scrollTo(0);
}

std::string readBytes(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    check(input.is_open(), "open exported playlist");
    std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>{});
    check(!input.bad(), "read exported playlist bytes");
    return bytes;
}
void exportPlaylist(App& app, const fs::path& directory) {
    auto fixtures = channels(); fixtures.resize(2);
    // Exercise decoded GB service text through real controls and UTF-8 file saving.
    fixtures[0].media.name = scanner::decodeServiceText("\x13\xc6\xb5\xb5\xc0\xd2\xbb"); // 频道一
    check(fixtures[0].media.name == L"频道一", "GB descriptor decoded before native display/export");
    refreshInjected(app, {}); // Reset identities/order from the preceding row-removal scenario.
    refreshInjected(app, fixtures);
    check(app.checked.size() == fixtures.size() && Button_GetCheck(app.get(SelectAll)) == BST_CHECKED,
        "persistent all mode selects replacement fixture rows");
    click(app, SelectAll); // Uncheck the active all mode.
    click(app, SelectAll);
    edit(app, Directory, directory.c_str());
    edit(app, Filename, L"频道导出.m3u");
    edit(app, Prefix, L"");
    const std::wstring expected = L"#EXTM3U\r\n#EXTINF:-1,频道一\r\nrtp://239.49.0.1:8000\r\n"
        L"#EXTINF:-1,239.49.0.2:8000\r\nudp://239.49.0.2:8000\r\n";
    check(app.playlistText == expected && text(app.get(Preview)) == expected, "raw RTP/UDP preview uses selected metadata and unknown-name fallback");
    click(app, NamePreference);
    check(!app.outputOptions().useChannelName && !contains(app.playlistText, L"频道一") &&
        contains(app.playlistText, L"#EXTINF:-1,239.49.0.1:8000"), "name preference notification switches to address labels");
    click(app, NamePreference);
    edit(app, Prefix, L"https://example.invalid/base///");
    check(contains(app.playlistText, L"https://example.invalid/base/rtp/239.49.0.1:8000") &&
        contains(app.playlistText, L"https://example.invalid/base/udp/239.49.0.2:8000"), "prefix normalization reflected in actual preview");
    edit(app, Prefix, L"");
    const fs::path target(scanner::outputPath(app.outputOptions()));
    check(target.parent_path() == directory && !fs::exists(target), "App save confined to fresh task-scratch target");
    check(scanner::validateOutput(app.outputOptions()).empty() && enabled(app, Save), "valid export controls despite unknown/failed channels");
    app.save(); // Production success path is nonmodal; unexpected dialogs are vetoed and fail below.
    check(blockedDialogs == 0 && app.modalDepth == 0, "App save did not attempt any modal dialog");
    check(fs::is_regular_file(target), "App helper wrote playlist");
    check(readBytes(target) == scanner::utf8(expected), "App export has exact UTF-8 contents without BOM or extra rows");
    check(contains(text(app.get(Feedback)), L"已保存 2") && contains(text(app.get(Feedback)), target.wstring()), "successful save reports count and full path");
    std::wstring error;
    check(!scanner::savePlaylist(target.wstring(), L"must not overwrite", false, error) && !error.empty(),
        "underlying save helper refuses overwrite without modal UI");
    check(readBytes(target) == scanner::utf8(expected), "refused overwrite leaves original export intact");
    size_t files = 0;
    for (const auto& entry : fs::directory_iterator(directory)) {
        ++files;
        check(entry.path() == target, "export leaves no temporary file or unrelated output");
    }
    check(files == 1, "only requested playlist exists in private scratch directory");
    check(fs::remove(target), "remove test-owned exported file");
}

struct ListScrollAudit {
    App& app;
    unsigned listPaints = 0, parentPaints = 0, siblingPaints = 0, cellWrites = 0, inserts = 0, moves = 0;
    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                      UINT_PTR, DWORD_PTR data) {
        auto& audit = *reinterpret_cast<ListScrollAudit*>(data);
        if (message == WM_PAINT || message == WM_PRINTCLIENT) {
            if (window == audit.app.get(Results)) ++audit.listPaints;
            else if (window == audit.app.view) ++audit.parentPaints;
            else ++audit.siblingPaints;
        }
        if (message == LVM_SETITEMTEXTW) ++audit.cellWrites;
        if (message == LVM_INSERTITEMW) ++audit.inserts;
        if (message == WM_WINDOWPOSCHANGING) {
            const auto& position = *reinterpret_cast<WINDOWPOS*>(lParam);
            if (!(position.flags & SWP_NOMOVE)) ++audit.moves;
        }
        return DefSubclassProc(window, message, wParam, lParam);
    }
    explicit ListScrollAudit(App& value) : app(value) {
        check(SetWindowSubclass(app.view, procedure, 77, reinterpret_cast<DWORD_PTR>(this)) != FALSE,
            "observe list parent repaint cost");
        for (const auto& control : app.controls)
            check(SetWindowSubclass(control.window, procedure, 77, reinterpret_cast<DWORD_PTR>(this)) != FALSE,
                "observe large-list repaint and mutation cost");
    }
    ~ListScrollAudit() {
        for (const auto& control : app.controls) RemoveWindowSubclass(control.window, procedure, 77);
        RemoveWindowSubclass(app.view, procedure, 77);
    }
};

void largeListScrolling(App& app, bool legacyComposition) {
    if (legacyComposition) {
        SetWindowLongPtrW(app.view, GWL_EXSTYLE, GetWindowLongPtrW(app.view, GWL_EXSTYLE) | WS_EX_COMPOSITED);
        SetWindowPos(app.view, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    std::cout << "List scroll mode: " << (legacyComposition ? "legacy parent composition" : "independent list buffer") << "\n";
    app.syncing = true;
    ListView_DeleteAllItems(app.get(Results));
    app.rows.clear(); app.checked.clear(); app.checkNewRows = true;
    app.syncing = false;
    std::vector<scanner::Channel> channels;
    for (unsigned i = 0; i < 220; ++i) {
        scanner::Channel channel;
        channel.group = (239u << 24) | (49u << 16) | i;
        channel.port = 5000; channel.transport = scanner::Transport::Rtp;
        channel.state = scanner::ProbeState::Complete;
        channel.media.name = L"离线频道 " + std::to_wstring(i + 1);
        channel.media.provider = L"离线服务商"; channel.media.serviceId = std::to_wstring(i + 1);
        channel.media.video = L"H.264"; channel.media.resolution = L"1920×1080";
        channel.media.fps = L"25"; channel.media.audio = L"AAC";
        channel.note = L"仅用于列表滚动回归，不访问网络";
        channels.push_back(channel);
    }
    refreshInjected(app, channels);
    app.selectAll(true);
    const HWND list = app.get(Results);
    check(app.rows.size() == 220 && app.checked.size() == 220 && ListView_GetItemCount(list) == 220,
        "large-list fixture has 220 discovered and 220 checked channels");
    ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemState(list, 37, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    const auto selectedKey = app.rows[37].channel.key();
    ShowWindow(app.window, SW_SHOWNOACTIVATE);
    LARGE_INTEGER frequency{}; QueryPerformanceFrequency(&frequency);
    for (UINT dpi : {96u, 144u, 192u}) {
        dpiMessage(app, dpi);
        resize(app, app.px(dpi == 192 ? 640 : dpi == 144 ? 780 : 1280), app.px(480));
        check(SetWindowPos(app.window, HWND_TOP, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE) != FALSE,
            "keep offline scroll fixture on screen without taking focus");
        app.scrollTo(app.scroll + relativeRect(list, app.view).top - app.px(12));
        App::repaintTree(app.window); drainPaintMessages(app);
        SCROLLINFO vertical{sizeof(SCROLLINFO), SIF_ALL}, horizontal{sizeof(SCROLLINFO), SIF_ALL};
        check(GetScrollInfo(list, SB_VERT, &vertical) != FALSE && GetScrollInfo(list, SB_HORZ, &horizontal) != FALSE,
            "220-row list exposes its own vertical and horizontal scrollbars");
        const int bottom = vertical.nMax - static_cast<int>(vertical.nPage) + 1;
        const int right = horizontal.nMax - static_cast<int>(horizontal.nPage) + 1;
        check(bottom > 0 && right > 0, "both list scrollbars have a nonempty range");
        RECT rowBounds{};
        check(ListView_GetItemRect(list, 0, &rowBounds, LVIR_BOUNDS) != FALSE, "read actual list row height");
        const int rowHeight = rowBounds.bottom - rowBounds.top;
        auto scrollListTo = [&](int x, int y) {
            ListView_Scroll(list, x - GetScrollPos(list, SB_HORZ), (y - ListView_GetTopIndex(list)) * rowHeight);
        };
        const int outerScroll = app.scroll;
        const RECT before = relativeRect(list, app.view);
        std::vector<double> milliseconds;
        ListScrollAudit audit(app);
        for (int turn = 0; turn < 48; ++turn) {
            LARGE_INTEGER start{}, finish{}; QueryPerformanceCounter(&start);
            const int y = turn % 2 ? 0 : bottom;
            const int x = turn % 2 ? 0 : right;
            scrollListTo(x, y);
            RedrawWindow(list, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN); drainPaintMessages(app);
            QueryPerformanceCounter(&finish);
            milliseconds.push_back(1000.0 * static_cast<double>(finish.QuadPart - start.QuadPart) /
                static_cast<double>(frequency.QuadPart));
            check((ListView_GetTopIndex(list) > 0) == (y > 0), "vertical scrolling really changes visible rows");
            check((GetScrollPos(list, SB_HORZ) > 0) == (x > 0), "horizontal scrolling really changes visible columns");
            const auto top = ListView_GetTopIndex(list);
            const auto left = GetScrollPos(list, SB_HORZ);
            app.updateRows(channels);
            check(audit.cellWrites == 0 && audit.inserts == 0, "unchanged 220-channel snapshots do not rewrite list items");
            check(ListView_GetTopIndex(list) == top && GetScrollPos(list, SB_HORZ) == left,
                "background snapshots preserve both list scroll positions");
            check(ListView_GetNextItem(list, -1, LVNI_SELECTED) == 37 && app.rows[37].channel.key() == selectedKey &&
                ListView_GetNextItem(list, -1, LVNI_FOCUSED) == 37, "scrolling retains selected channel and focus");
        }
        SendMessageW(list, WM_VSCROLL, MAKEWPARAM(SB_ENDSCROLL, 0), 0);
        SendMessageW(list, WM_HSCROLL, MAKEWPARAM(SB_ENDSCROLL, 0), 0);
        const RECT after = relativeRect(list, app.view);
        check(app.scroll == outerScroll && EqualRect(&before, &after) && audit.moves == 0,
            "list scrolling never relayouts or scrolls the outer page");
        if (!legacyComposition) check(audit.parentPaints == 0 && audit.siblingPaints == 0,
            "list scrolling does not repaint parent cards or unrelated controls");
        check(audit.listPaints > 0, "large-list benchmark exercised real visible paints");
        check(app.checked.size() == 220, "all 220 checkboxes survive list scrolling");
        for (int row = 0; row < 220; ++row)
            check(ListView_GetCheckState(list, row) != FALSE, "actual list checkbox survives scrolling");
        std::sort(milliseconds.begin(), milliseconds.end());
        double total = 0; for (double value : milliseconds) total += value;
        std::cout << "List scroll 220 rows @ " << dpi << " DPI: mean=" << total / milliseconds.size()
            << "ms p95=" << milliseconds[milliseconds.size() * 95 / 100] << "ms max=" << milliseconds.back()
            << "ms paints(list/parent/siblings)=" << audit.listPaints << "/" << audit.parentPaints << "/"
            << audit.siblingPaints << "\n";
        // An incremental metadata update must not reset either scroll axis or selection.
        scrollListTo(right, bottom);
        const int top = ListView_GetTopIndex(list), left = GetScrollPos(list, SB_HORZ);
        const auto writes = audit.cellWrites;
        channels[37].media.video = dpi == 144 ? L"HEVC" : L"H.264 updated";
        refreshInjected(app, channels); drainPaintMessages(app);
        check(audit.cellWrites == writes + 1 && audit.inserts == 0, "metadata refresh updates only one changed cell");
        check(ListView_GetTopIndex(list) == top && GetScrollPos(list, SB_HORZ) == left &&
            ListView_GetNextItem(list, -1, LVNI_SELECTED) == 37, "metadata refresh preserves scroll positions and selection");
        check(contains(text(app.get(Inspector)), L"离线服务商") && contains(text(app.get(Inspector)), L"38"),
            "large-list selection still displays hidden fields in inspector");
    }
    ShowWindow(app.window, SW_HIDE);
}
} // namespace gui_tests
// Included inside gui_tests so fixtures use the existing fail-fast harness.
#include "native_ui_feature_tests.inl"
#include "native_visual_tests.inl"

int wmain(int argc, wchar_t** argv) {
    using namespace gui_tests;
    try {
        check(argc == 2 || (argc == 3 && std::wstring(argv[2]) == L"--legacy-list-composition"),
            "usage: native_gui_tests.exe <existing-absolute-task-scratch-directory> [--legacy-list-composition]");
        // This isolated fixture dispatches only paint messages to exclude network initialization.
        // Do not let Windows replace it with a hung-window Ghost during long synchronous tests.
        DisableProcessWindowsGhosting();
        Scratch scratch; scratch.create(argv[1]);
        std::cerr << "GUI: initialize HWND fixture" << std::endl;
        Runtime runtime; runtime.initialize();
        Fixture fixture; fixture.create(runtime.instance);
        App& app = fixture.app;
        std::cerr << "GUI: defaults/options" << std::endl;
        defaults(app);
        const auto filename = app.autoFilename;
        optionsAndToggles(app);
        outputValidation(app);
        std::cerr << "GUI: table/layout/outer scroll" << std::endl;
        tableAndBusyStates(app);
        layoutAndScroll(app);
        scrollPainting(app);
        frozen(app, filename);
        exportPlaylist(app, scratch.directory);
        std::cerr << "GUI: large-list scroll" << std::endl;
        largeListScrolling(app, argc == 3);
        std::cerr << "GUI: native features" << std::endl;
        nativeFeatures(app);
        visualAcceptance(app);
        check(!app.initialized, "test never initialized capture engine");
        scanner::Statistics actual; std::vector<scanner::Channel> actualChannels;
        app.engine.snapshot(actual, actualChannels);
        check(!actual.busy && !actual.scanning && actual.total == 0 && actualChannels.empty(), "real engine remained idle and has no scan results");
        check(blockedDialogs == 0, "no unexpected modal dialogs during entire run");
        const HWND window = app.window;
        SendMessageW(window, WM_CLOSE, 0, 0);
        check(!IsWindow(window) && app.closing, "actual WM_CLOSE destroys idle App window");
        // WM_QUIT is synthesized at low priority. Showing real controls can
        // leave accessibility/window notifications queued ahead of it.
        MSG quit{}; bool quitSeen = false;
        for (unsigned pending = 0; pending < 256 && PeekMessageW(&quit, nullptr, 0, 0, PM_REMOVE); ++pending) {
            if (quit.message == WM_QUIT) { quitSeen = true; break; }
            // Window is destroyed: discard leftovers, do not dispatch jobs.
        }
        check(quitSeen && quit.wParam == 0, "production WM_DESTROY posts successful quit");
        check(fs::is_empty(scratch.directory), "export cleanup leaves scratch empty");
        std::cout << "Native GUI (offline): " << assertions << " assertions passed\n";
        return 0;
    } catch (const std::exception& failure) {
        std::cerr << "Native GUI FAIL after " << assertions << " assertions: " << failure.what()
            << " (blocked dialogs: " << blockedDialogs << ")\n";
        return 1;
    }
}
