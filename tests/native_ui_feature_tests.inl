// Runs against production App HWNDs. No engine initialization/network/real capture.
namespace gui_tests {
void nativeFeatures(App& app) {
    app.syncing = true; ListView_DeleteAllItems(app.get(Results)); app.syncing = false;
    app.rows.clear(); app.checked.clear();
    app.manualNames.clear(); app.frames.clear(); app.captureNotes.clear();
    app.selectionMode = scanner::SelectionMode::All; app.resolutionMask = 0; app.checkNewRows = true;
    app.statistics = {}; app.captureBusy = false; app.stopRequested = false;
    std::vector<scanner::Channel> channels;
    const wchar_t* sizes[] = {L"720x576i", L"1280x720p", L"1920x1080", L"3840x2160", L"", L"1920x1080i"};
    for (unsigned i = 0; i < 6; ++i) {
        scanner::Channel c; c.group = 0xeffffffau + i; c.port = 65535;
        c.media.name = L"频道 " + std::to_wstring(i); c.media.resolution = sizes[i];
        c.media.provider = L"提供者"; c.media.serviceId = L"42";
        c.media.bitrate = L"8.2 Mb/s（TS接收）"; c.media.audio = L"AAC · 48 kHz · 双声道";
        channels.push_back(c);
    }
    refreshInjected(app, channels);
    HWND list = app.get(Results);
    check(cell(list, 0, 5) == L"8.2Mb/s" && channels[0].media.bitrate == L"8.2 Mb/s（TS接收）", "rate-only cell never mutates measurement");
    check(cell(list, 0, 6) == channels[0].media.audio, "complete known audio retained");
    check(scanner::resolutionBit(L"junkx1080") == 0 && scanner::resolutionBit(L"0x1080") == 0 &&
        scanner::resolutionBit(L"1920x1080oops") == 0 && scanner::resolutionBit(L"1920 × 1080i") == 4,
        "resolution parsing validates width/height/suffix");
    for (unsigned mask = 0; mask < 16; ++mask) {
        app.setResolution(mask);
        size_t count = 0;
        for (size_t i = 0; i < channels.size(); ++i) {
            const bool match = scanner::resolutionMatches(channels[i], mask); if (match) ++count;
            check((ListView_GetCheckState(list, static_cast<int>(i)) != FALSE) == match, "all sixteen resolution unions drive native checks");
        }
        check(app.checked.size() == count && app.selectedChannels().size() == count, "tier counts/export agree");
        check(Button_GetCheck(app.get(SelectAll)) == BST_UNCHECKED, "tier mode never checks or indeterminates all");
    }
    app.setResolution(4);
    channels[4].media.resolution = L"1920x1080"; refreshInjected(app, channels);
    check(app.checked.count(channels[4].key()) == 1, "late metadata enters active tier");
    auto discovered = channels[1]; discovered.group = 0xef310067; channels.push_back(discovered);
    refreshInjected(app, channels); check(!app.checked.count(discovered.key()), "new unmatched discovery stays unchecked");
    ListView_SetCheckState(list, 1, TRUE);
    check(app.selectionMode == scanner::SelectionMode::Manual && app.resolutionMask == 0 && app.checked.count(channels[1].key()), "manual native checkbox leaves grouping");
    app.selectAll(true);
    app.setResolution(1); app.setResolution(0); check(app.checked.empty(), "removing final tier clears rows");
    check(cell(list, 0, 1) == L"rtp://" + scanner::address(channels[0]), "full long address stays in native cell/model");

    ShowWindow(app.window, SW_SHOWNOACTIVATE);
    app.toggleResolution();
    check(IsWindowVisible(app.resolutionPanel) && GetFocus() == app.resolutionChecks[0], "popup opens and focuses first tier");
    RECT popup{}, trigger{}, firstTier{}; GetWindowRect(app.resolutionPanel, &popup); GetWindowRect(app.get(Resolution), &trigger);
    GetWindowRect(app.resolutionChecks[0], &firstTier);
    check(popup.left == trigger.left && popup.right - popup.left == app.px(206) && firstTier.top > popup.top && firstTier.right < popup.right && GetWindowTextLengthW(app.resolutionPanel) == 0, "206px tier popup left-aligns without overpainted caption");
    SendMessageW(app.resolutionChecks[2], BM_CLICK, 0, 0);
    check(app.resolutionMask == 4 && IsWindowVisible(app.resolutionPanel), "checkbox applies without closing popup");
    SendMessageW(app.resolutionChecks[1], BM_CLICK, 0, 0);
    refreshInjected(app, channels);
    check(app.resolutionMask == 6 && IsWindowVisible(app.resolutionPanel), "consecutive choices and row update retain popup");
    MSG key{}; key.hwnd = app.resolutionChecks[1]; key.message = WM_KEYDOWN; key.wParam = VK_ESCAPE;
    check(app.featureMessage(key) && !IsWindowVisible(app.resolutionPanel) && GetFocus() == app.get(Resolution), "escape closes and returns focus");
    SendMessageW(app.get(Resolution), WM_KEYDOWN, VK_DOWN, 0);
    check(IsWindowVisible(app.resolutionPanel) && GetFocus() == app.resolutionChecks[0], "ArrowDown opens popup");
    SetFocus(app.get(Results)); app.checkResolutionFocus();
    check(!IsWindowVisible(app.resolutionPanel), "outside focus closes popup");
    app.selectAll(true);

    ListView_SetItemState(list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    const auto identity = channels[0].key(); const auto checkedBefore = app.checked;
    app.beginRename(); HWND editor = ListView_GetEditControl(list);
    check(editor != nullptr && app.editingKey == identity, "actual native name editor uses stable key");
    SetWindowTextW(editor, L"手工频道");
    SendMessageW(editor, WM_IME_STARTCOMPOSITION, 0, 0);
    key.hwnd = editor; key.wParam = VK_RETURN;
    check(app.featureMessage(key) && ListView_GetEditControl(list) == editor && app.manualNames.empty(), "IME Enter never commits");
    SendMessageW(editor, WM_IME_ENDCOMPOSITION, 0, 0); app.featureMessage(key);
    check(!ListView_GetEditControl(list) && app.manualNames[identity] == L"手工频道" && cell(list, 0, 0) == L"手工频道", "Enter commits native name");
    check(app.checked == checkedBefore && app.rows[0].channel.key() == identity && app.rows[0].channel.media.provider == L"提供者", "rename retains identity checks provider");
    check(contains(app.playlistText, L",手工频道\r\n") && contains(text(app.get(InspectorName)), L"手工频道"), "rename syncs inspector/current M3U");
    channels[0].media.name = L"晚到名称"; refreshInjected(app, channels);
    check(cell(list, 0, 0) == L"手工频道", "late service name never overwrites manual name");
    app.beginRename(); editor = ListView_GetEditControl(list); SetWindowTextW(editor, L"取消内容");
    app.finishEditing(true); check(cell(list, 0, 0) == L"手工频道", "Esc cancels name");
    app.beginRename(); editor = ListView_GetEditControl(list); SetWindowTextW(editor, L"  ");
    app.finishEditing(false); check(cell(list, 0, 0) == L"手工频道", "empty name retains old value");
    app.beginRename(); editor = ListView_GetEditControl(list); SetWindowTextW(editor, L"失焦提交");
    SetFocus(app.get(Resolution));
    check(cell(list, 0, 0) == L"失焦提交", "blur commits native name");
    Button_SetCheck(app.get(NamePreference), BST_UNCHECKED); app.outputDirty = true; app.updateOutput();
    check(!contains(app.playlistText, L"失焦提交") && contains(app.playlistText, scanner::address(channels[0])), "name preference off exports addresses");
    Button_SetCheck(app.get(NamePreference), BST_CHECKED); app.outputDirty = true; app.updateOutput();

    app.captureJob = 200;
    const auto failedStartJob = app.consumeCaptureJob();
    const auto retryStartJob = app.consumeCaptureJob();
    check(failedStartJob == 201 && retryStartJob == 202,
        "failed capture startup consumes its job before a retry");
    auto frame = std::make_shared<scanner::VideoFrame>(); frame->width = 720; frame->height = 540; frame->bgra.assign(720 * 540 * 4, 120);
    scanner::CaptureResult result; result.key = identity; result.job = 101; result.frame = frame;
    app.captureBusy = true; app.captureCancelled = false; app.captureKey = identity; app.captureJob = 101;
    auto stale = result; stale.job = 100; app.acceptCapture(stale);
    check(app.captureBusy && !app.frames.count(identity), "stale capture job rejected");
    stale = result; stale.key = channels[1].key(); app.acceptCapture(stale);
    check(app.captureBusy && !app.frames.count(identity), "wrong channel result rejected");
    app.acceptCapture(result);
    check(!app.captureBusy && app.frames[identity] == frame && app.shownFrame == frame, "successful matching capture displayed");
    {
        HDC source = GetDC(app.get(Thumbnail)); HDC target = CreateCompatibleDC(source);
        BITMAPINFO info{}; info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = 480; info.bmiHeader.biHeight = -270;
        info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
        void* bits = nullptr; HBITMAP bitmap = CreateDIBSection(source, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!target || !bitmap || !bits) {
            if (bitmap) DeleteObject(bitmap);
            if (target) DeleteDC(target);
            ReleaseDC(app.get(Thumbnail), source);
            check(false, "allocate real GDI thumbnail regression surface");
        }
        const auto oldBitmap = SelectObject(target, bitmap);
        DRAWITEMSTRUCT item{}; item.CtlID = Thumbnail; item.hDC = target; item.rcItem = {0, 0, 480, 270};
        const bool drawn = app.drawThumbnail(&item) == TRUE;
        const auto leftPixel = GetPixel(target, 12, 135), rightPixel = GetPixel(target, 468, 135);
        const auto centerPixel = GetPixel(target, 240, 135);
        app.shownFrame.reset(); app.drawThumbnail(&item);
        const auto emptyPixel = GetPixel(target, 20, 10); app.shownFrame = frame;
        SelectObject(target, oldBitmap); DeleteObject(bitmap); DeleteDC(target); ReleaseDC(app.get(Thumbnail), source);
        check(drawn && leftPixel == RGB(0, 0, 0) && rightPixel == RGB(0, 0, 0), "4:3 real GDI drawing retains black letterbox bars");
        check(centerPixel == RGB(120, 120, 120), "real GDI thumbnail center uses current frame pixels");
        check(emptyPixel == HeaderFill, "empty capture uses light placeholder rather than stale frame");
    }
    app.captureBusy = true; app.captureJob = 102; result.job = 102; result.frame.reset(); result.note = L"超时";
    app.acceptCapture(result); check(app.frames[identity] == frame, "failed capture retains old image");
    app.captureBusy = true; app.captureJob = 103; result.job = 103; result.frame = std::make_shared<scanner::VideoFrame>(*frame);
    app.stopCapture(); app.acceptCapture(result); check(!app.captureBusy && app.frames[identity] == frame, "cancelled completion cannot replace old image");
    for (const int invalid : {0, 1, 2}) {
        auto bad = std::make_shared<scanner::VideoFrame>();
        bad->width = invalid == 0 ? 961 : 960; bad->height = invalid == 1 ? 541 : 540;
        bad->bgra.resize(static_cast<size_t>(bad->width) * bad->height * 4 - (invalid == 2 ? 1 : 0));
        app.captureBusy = true; app.captureCancelled = false; result.job = ++app.captureJob; result.frame = bad;
        app.acceptCapture(result);
        check(!app.captureBusy && app.frames[identity] == frame, "oversize or short high-resolution buffer retains old image");
    }
    auto wide = std::make_shared<scanner::VideoFrame>(); wide->width = 960; wide->height = 540; wide->bgra.assign(960 * 540 * 4, 180);
    app.captureBusy = true; result.job = ++app.captureJob; result.frame = wide; app.acceptCapture(result);
    check(app.frames[identity] == wide && app.shownFrame == wide, "maximum 960x540 capture is accepted and displayed");
    frame = wide;
    ListView_SetItemState(list, 1, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    check(!app.shownFrame, "highlighting another channel never displays previous channel image");
    ListView_SetItemState(list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    check(app.shownFrame == frame, "per-channel successful preview retained");
    check(scanner::elapsedText(0) == L"00:00:00" && scanner::elapsedText(3661999) == L"01:01:01" && scanner::elapsedText(360000000) == L"100:00:00", "elapsed formatting and hour rollover");
    app.statistics.scanElapsedMs = 123456; app.updateProgress();
    check(text(app.get(ScanElapsed)) == L"已用时  00:02:03", "elapsed reaches real native label");
    for (const unsigned dpi : {96u, 144u, 192u}) {
        RECT target{0, 0, MulDiv(1000, dpi, 96), MulDiv(740, dpi, 96)};
        SendMessageW(app.window, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&target));
        HDC dc = GetDC(list); auto old = SelectObject(dc, app.normalFont); SIZE size{};
        GetTextExtentPoint32W(dc, L"0000000000000000000000000", 25, &size); SelectObject(dc, old); ReleaseDC(list, dc);
        check(ListView_GetColumnWidth(list, 1) == app.addressColumnWidth() && app.addressColumnWidth() == size.cx + app.px(14), "actual column measures 25 native-font characters at DPI");
        const auto shot = relativeRect(app.get(Thumbnail), app.view), inspector = relativeRect(app.get(Inspector), app.view);
        check(shot.left >= inspector.right && shot.right - shot.left <= app.px(480) && shot.bottom - shot.top <= app.px(270), "responsive enlarged thumbnail stays separate from detail");
        check(cell(list, 0, 1) == L"rtp://" + scanner::address(channels[0]), "full long address survives visual width");
    }
    app.captureBusy = false; app.captureCancelled = false; app.statistics = {};
    app.updateEnabled();
}
} // namespace gui_tests
