// App layout in logical pixels. One shared width/bottom for the header and both columns.
void scanLayout(int x, int y, int width) {
    card(x, y, width, 290);
    const int inner = width - 28, half = (inner - 10) / 2, right = x + 14 + half + 10;
    place(ScanTitle, x + 14, y + 12, inner, 22);
    place(AdapterLabel, x + 14, y + 42, inner, 16);
    place(AdapterBox, x + 14, y + 63, inner - 70, 30);
    place(Refresh, x + width - 76, y + 63, 62, 30);
    place(FirstLabel, x + 14, y + 104, half, 16); place(First, x + 14, y + 125, half, 30);
    place(LastLabel, right, y + 104, half, 16); place(Last, right, y + 125, half, 30);
    place(PortLabel, x + 14, y + 166, half, 16); place(Port, x + 14, y + 187, half, 30);
    place(IntervalLabel, right, y + 166, half, 16); place(Interval, right, y + 187, std::min(84, half), 30);
    place(ThreadsLabel, x + 14, y + 228, 64, 16);
    place(Threads, x + 14, y + 249, 64, 30);
    place(Estimate, x + 88, y + 228, inner - 74, 34);
    // Disjoint columns and measured line heights keep the note clear of the estimate.
    place(ScanHint, x + 88, y + 264, inner - 74, 16);
}
void probeLayout(int x, int y, int width) {
    card(x, y, width, 166);
    const int inner = width - 28, half = (inner - 10) / 2, right = x + 14 + half + 10;
    place(ProbeTitle, x + 14, y + 12, inner, 22);
    place(ProbeEnabled, x + 14, y + 40, inner, 22);
    place(ConcurrencyLabel, x + 14, y + 72, half, 16); place(Concurrency, x + 14, y + 93, 72, 30);
    place(TimeoutLabel, right, y + 72, half, 16); place(Timeout, right, y + 93, 72, 30);
    place(ProbeHint, x + 14, y + 132, inner, 28);
}
void outputLayout(int x, int y, int width, int height = 400) {
    card(x, y, width, height);
    const int inner = width - 28;
    place(OutputTitle, x + 14, y + 12, inner, 22);
    place(DirectoryLabel, x + 14, y + 43, inner, 16);
    place(Directory, x + 14, y + 64, inner - 70, 30); place(Browse, x + width - 76, y + 64, 62, 30);
    place(FilenameLabel, x + 14, y + 105, inner - 80, 16); place(AutoName, x + width - 90, y + 101, 76, 24);
    place(Filename, x + 14, y + 126, inner, 30);
    place(PrefixLabel, x + 14, y + 167, inner, 16); place(Prefix, x + 14, y + 188, inner, 30);
    place(NamePreference, x + 14, y + 231, inner, 22);
    place(OutputHint, x + 14, y + 263, inner, 42);
    const int targetY = y + height - 78;
    place(TargetTitle, x + 23, targetY, inner - 18, 16);
    place(Target, x + 23, targetY + 21, inner - 18, 40);
}
int progressHeight(int width) const { return width < 560 ? 164 : width < 800 ? 122 : 100; }
void progressLayout(int x, int y, int width) {
    card(x, y, width, progressHeight(width));
    const bool narrow = width < 560, compact = width < 800;
    place(ProgressTitle, x + 15, y + 12, 75, 22);
    place(ProgressHint, x + 96, y + 16, narrow ? width - 111 : std::max(64, width - 360), 16);
    place(ScanElapsed, narrow ? x + 15 : x + width - 224, y + (narrow ? 39 : 17), 208, 30);
    place(ScanStatus, x + 15, y + (narrow ? 76 : 38), narrow ? width - 30 : std::max(100, width - 245), 20);
    place(Progress, x + 15, y + (narrow ? 103 : 63), width - 30, 5);
    place(QueueStatus, x + 15, y + (narrow ? 116 : 76), compact ? width - 30 : width - 210, compact ? 28 : 18);
    place(TimerHint, compact ? x + 15 : x + width - 185, y + (narrow ? 146 : compact ? 105 : 76), compact ? width - 30 : 170, 16);
}
void resultsLayout(int x, int y, int width, int height) {
    const bool compact = width < 600;
    card(x, y, width, height);
    place(ResultsTitle, x + 14, y + 10, 78, 22);
    place(SelectionStatus, x + 96, y + 13, width - 110, 18);
    place(SelectAll, x + 14, y + 39, 57, 29);
    place(Resolution, x + 80, y + 39, std::min(174, width - 94), 29);
    const int actionY = compact ? y + 76 : y + 39;
    place(Rename, compact ? x + 14 : x + width - 232, actionY, 92, 29);
    place(Capture, compact ? x + 113 : x + width - 133, actionY, 119, 29);
    const int tableTop = compact ? 114 : 78;
    place(Results, x + 15, y + tableTop, width - 30, height - tableTop - 29);
    place(ResultsHint, x + 14, y + height - 23, width - 28, 18);
}
int inspectorHeight(int width) const {
    if (width < 560) return 320 + MulDiv(std::min(480, width - 28), 9, 16);
    const int shotWidth = std::min(480, std::max(128, (width - 52) / 2));
    return std::max(280, MulDiv(shotWidth, 9, 16) + 42);
}
void inspectorLayout(int x, int y, int width) {
    const int height = inspectorHeight(width), inner = width - 28;
    card(x, y, width, height);
    if (width < 560) {
        place(InspectorTitle, x + 14, y + 12, width - 120, 22);
        place(DetailState, x + width - 96, y + 12, 82, 22);
        place(InspectorName, x + 14, y + 48, inner, 24);
        place(InspectorAddress, x + 14, y + 76, inner, 20);
        place(Inspector, x + 14, y + 104, inner, 170);
        const int shot = std::min(480, inner);
        place(Thumbnail, x + 14, y + 284, shot, MulDiv(shot, 9, 16));
        place(CaptureStatus, x + 14, y + 290 + MulDiv(shot, 9, 16), inner, 18);
        return;
    }
    const int shotWidth = std::min(480, std::max(128, (width - 52) / 2));
    const int textWidth = std::min(500, inner - shotWidth - 24);
    const int shotX = x + 14 + textWidth + 24; // No unused flexible column between text and image.
    place(InspectorTitle, x + 14, y + 12, std::max(115, textWidth - 88), 22);
    place(DetailState, x + 14 + std::max(115, textWidth - 84), y + 12, std::min(80, textWidth - 115), 22);
    place(InspectorName, x + 15, y + 48, textWidth - 2, 24);
    place(InspectorAddress, x + 15, y + 76, textWidth - 2, 20);
    place(Inspector, x + 14, y + 106, textWidth, height - 120);
    place(Thumbnail, shotX, y + 12, shotWidth, MulDiv(shotWidth, 9, 16));
    place(CaptureStatus, shotX, y + 18 + MulDiv(shotWidth, 9, 16), shotWidth, 18);
}
void previewLayout(int x, int y, int width, int height) {
    card(x, y, width, height);
    place(PreviewTitle, x + 14, y + 9, std::max(140, width - 280), 22);
    place(SyncStatus, width < 600 ? x + 160 : x + width - 248, y + 12, std::max(1, width < 600 ? width - 260 : 148), 16);
    place(Copy, x + width - 94, y + 7, 80, 25);
    place(Preview, x + 15, y + 37, width - 30, height - 62);
    place(OutputStatus, x + 15, y + height - 20, width - 30, 16);
}
void layoutContent(int logicalWidth) {
    cards.clear(); contentPositions.clear();
    const int shellWidth = std::min(1560, std::max(300, logicalWidth));
    const int margin = logicalWidth < 460 ? 10 : logicalWidth < 1100 ? 16 : 24;
    const int x = std::max(0, (logicalWidth - shellWidth) / 2) + margin, width = std::max(280, shellWidth - 2 * margin);
    const int gap = logicalWidth >= 1450 ? 20 : logicalWidth >= 1100 ? 16 : 12;
    const int available = MulDiv(viewportHeight, 96, static_cast<int>(dpi)) - 8;
    int bottom = 0;
    auto resultsColumn = [&](int columnX, int startY, int columnWidth, int total) {
        const int detail = inspectorHeight(columnWidth), preview = 132, progress = progressHeight(columnWidth);
        const int results = total - progress - detail - preview - 36;
        progressLayout(columnX, startY, columnWidth);
        resultsLayout(columnX, startY + progress + 12, columnWidth, results);
        inspectorLayout(columnX, startY + progress + 24 + results, columnWidth);
        previewLayout(columnX, startY + progress + 36 + results + detail, columnWidth, preview);
        return startY + total;
    };
    if (logicalWidth >= 760) {
        const int left = logicalWidth >= 1450 ? 288 : logicalWidth <= 1100 ? 242 : 272;
        const int right = width - left - gap;
        const int minimum = std::max(872, progressHeight(right) + inspectorHeight(right) + 132 + 36 + (right < 600 ? 330 : 292));
        const int total = logicalWidth >= 1450 ? std::max(minimum, available) : minimum;
        scanLayout(x, 0, left); probeLayout(x, 302, left);
        outputLayout(x, 480, left, total - 480);
        bottom = resultsColumn(x + left + gap, 0, right, total);
    } else {
        int next = 0;
        if (logicalWidth >= 460) {
            const int half = (width - gap) / 2;
            scanLayout(x, 0, half); probeLayout(x + half + gap, 0, width - half - gap); next = 302;
        } else {
            scanLayout(x, 0, width); probeLayout(x, 302, width); next = 480;
        }
        outputLayout(x, next, width); next += 412;
        bottom = resultsColumn(x, next, width, progressHeight(width) + inspectorHeight(width) + 132 + 36 + (width < 600 ? 350 : 320));
    }
    contentHeight = px(bottom + 8);
}
void layout() {
    if (!view || !get(SyncStatus) || layoutActive) return;
    layoutActive = true;
    RECT client{}; GetClientRect(window, &client);
    const int width = MulDiv(client.right, 96, static_cast<int>(dpi));
    const bool wrapped = width < 900;
    const int viewY = wrapped ? 148 : 110;
    viewportHeight = std::max(px(60), static_cast<int>(client.bottom) - px(viewY + 10));
    constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_NOCOPYBITS;
    SetWindowPos(view, nullptr, 0, px(viewY), client.right, viewportHeight, flags);
    RECT viewport{};
    // Resolve scrollbar width before centering the fixed header and the content.
    for (int pass = 0; pass < 2; ++pass) {
        GetClientRect(view, &viewport);
        layoutContent(MulDiv(viewport.right, 96, static_cast<int>(dpi)));
        const bool needScroll = contentHeight > viewportHeight;
        if (((GetWindowLongPtrW(view, GWL_STYLE) & WS_VSCROLL) != 0) == needScroll) break;
        ShowScrollBar(view, SB_VERT, needScroll);
    }
    GetClientRect(view, &viewport);
    const int logical = MulDiv(viewport.right, 96, static_cast<int>(dpi));
    scroll = std::clamp(scroll, 0, std::max(0, contentHeight - viewportHeight));
    layoutContent(logical);
    const int shell = std::min(1560, logical), margin = logical < 1100 ? 16 : 24;
    const int left = std::max(0, (logical - shell) / 2) + margin, right = left + shell - 2 * margin;
    place(BrandMark, left, 17, 40, 40, true);
    place(Title, left + 52, 13, 300, 29, true);
    place(Subtitle, left + 52, 43, 410, 20, true);
    const int actionsX = wrapped ? left : right - 436, actionsY = wrapped ? 70 : 23;
    place(Start, actionsX, actionsY, 104, 32, true);
    place(Stop, actionsX + 111, actionsY, 92, 32, true);
    place(ProbeSelected, actionsX + 210, actionsY, 116, 32, true);
    place(Save, actionsX + 333, actionsY, 103, 32, true);
    place(Feedback, left, wrapped ? 113 : 80, right - left, 24, true);
    SCROLLINFO info{sizeof(SCROLLINFO), SIF_RANGE | SIF_PAGE | SIF_POS};
    info.nMin = 0; info.nMax = std::max(0, contentHeight - 1);
    info.nPage = static_cast<UINT>(viewportHeight); info.nPos = scroll;
    SetScrollInfo(view, SB_VERT, &info, FALSE);
    moveContent();
    layoutActive = false;
    repaintTree(window);
}
