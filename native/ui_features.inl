// App member implementations; included inside App, not a separate translation unit.
int addressColumnWidth() const {
    HDC dc = GetDC(get(Results));
    if (!dc) return px(225);
    const auto old = SelectObject(dc, normalFont);
    SIZE size{};
    GetTextExtentPoint32W(dc, L"0000000000000000000000000", 25, &size);
    SelectObject(dc, old); ReleaseDC(get(Results), dc);
    return size.cx + px(14); // Digits bound this IPv4 address alphabet; reserve native cell padding.
}
std::uint64_t highlightedKey() const {
    const int index = ListView_GetNextItem(get(Results), -1, LVNI_SELECTED);
    return index >= 0 && static_cast<size_t>(index) < rows.size() ? rows[static_cast<size_t>(index)].channel.key() : 0;
}
void updateSelectionControls() {
    Button_SetCheck(get(SelectAll), selectionMode == scanner::SelectionMode::All ? BST_CHECKED : BST_UNCHECKED);
    std::wstring label;
    const wchar_t* tiers[] = {L"576", L"720", L"1080", L"2160(4K)"};
    for (size_t i = 0; i < resolutionChecks.size(); ++i) {
        const bool selected = (resolutionMask & (1u << i)) != 0;
        Button_SetCheck(resolutionChecks[i], selected ? BST_CHECKED : BST_UNCHECKED);
        if (selected) { if (!label.empty()) label += L" + "; label += tiers[i]; }
    }
    setText(get(Resolution), label.empty() ? L"按分辨率选择…" : label + L" ▾");
}
void setResolution(unsigned mask) {
    resolutionMask = mask & 15;
    selectionMode = resolutionMask ? scanner::SelectionMode::Resolution : scanner::SelectionMode::None;
    checkNewRows = false;
    applySelection();
}
static LRESULT CALLBACK resolutionProcedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam,
    UINT_PTR subclass, DWORD_PTR data) {
    auto* app = reinterpret_cast<App*>(data);
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{}; HDC dc = BeginPaint(hwnd, &paint);
        RECT area{}; GetClientRect(hwnd, &area);
        FillRect(dc, &area, app->paperBrush);
        HPEN edge = CreatePen(PS_SOLID, app->px(1), RGB(213, 223, 237));
        HGDIOBJ oldPen = SelectObject(dc, edge), oldBrush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
        RoundRect(dc, area.left, area.top, area.right - 1, area.bottom - 1, app->px(12), app->px(12));
        SelectObject(dc, oldPen); SelectObject(dc, oldBrush); DeleteObject(edge);
        SetBkMode(dc, TRANSPARENT);
        HGDIOBJ old = SelectObject(dc, app->smallFont);
        RECT title{app->px(12), app->px(6), area.right - app->px(58), app->px(28)};
        SetTextColor(dc, RGB(82, 103, 130));
        DrawTextW(dc, L"常见分辨率", -1, &title, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        RECT tail{area.right - app->px(62), app->px(6), area.right - app->px(10), app->px(28)};
        SetTextColor(dc, RGB(137, 154, 178));
        DrawTextW(dc, L"可多选", -1, &tail, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        HPEN rule = CreatePen(PS_SOLID, app->px(1), RGB(233, 238, 245));
        oldPen = SelectObject(dc, rule);
        MoveToEx(dc, app->px(8), area.bottom - app->px(28), nullptr);
        LineTo(dc, area.right - app->px(8), area.bottom - app->px(28));
        SelectObject(dc, oldPen); DeleteObject(rule);
        RECT note{app->px(12), area.bottom - app->px(26), area.right - app->px(10), area.bottom - app->px(6)};
        SetTextColor(dc, RGB(127, 145, 170));
        DrawTextW(dc, L"勾选即生效，无需确认", -1, &note, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old); EndPaint(hwnd, &paint); return 0;
    }
    if (message == WM_COMMAND && HIWORD(wParam) == BN_CLICKED) {
        unsigned mask = 0;
        for (size_t i = 0; i < app->resolutionChecks.size(); ++i)
            if (Button_GetCheck(app->resolutionChecks[i]) == BST_CHECKED) mask |= 1u << i;
        app->safely([&] { app->setResolution(mask); });
        return 0;
    }
    if (message == WM_ACTIVATE && LOWORD(wParam) == WA_INACTIVE)
        PostMessageW(app->window, WM_APP + 3, 0, 0);
    if (message == WM_CTLCOLORBTN || message == WM_CTLCOLORSTATIC) {
        SetTextColor(reinterpret_cast<HDC>(wParam), Ink);
        SetBkColor(reinterpret_cast<HDC>(wParam), Paper);
        return reinterpret_cast<LRESULT>(app->paperBrush);
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(hwnd, resolutionProcedure, subclass);
    return DefSubclassProc(hwnd, message, wParam, lParam);
}
void createResolutionPanel() {
    resolutionPanel = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, L"STATIC", L"",
        WS_POPUP | WS_CLIPCHILDREN, 0, 0, px(206), px(184), window, nullptr, instance, nullptr);
    if (!resolutionPanel) throw std::runtime_error("Cannot create resolution popup");
    SetWindowSubclass(resolutionPanel, resolutionProcedure, 72, reinterpret_cast<DWORD_PTR>(this));
    const wchar_t* labels[] = {L"标清 · 576", L"高清 · 720", L"全高清 · 1080", L"4K · 2160"};
    for (size_t i = 0; i < resolutionChecks.size(); ++i) {
        auto& check = resolutionChecks[i];
        check = CreateWindowExW(0, L"BUTTON", labels[i], WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
            0, 0, 1, 1, resolutionPanel, reinterpret_cast<HMENU>(static_cast<INT_PTR>(2000 + i)), instance, nullptr);
        if (!check) throw std::runtime_error("Cannot create resolution checkbox");
        SetWindowSubclass(check, featureControlProcedure, 71, reinterpret_cast<DWORD_PTR>(this));
    }
    updateSelectionControls();
}
void closeResolution(bool focus) {
    if (!resolutionPanel || !IsWindowVisible(resolutionPanel)) return;
    ShowWindow(resolutionPanel, SW_HIDE);
    if (focus && IsWindow(get(Resolution))) SetFocus(get(Resolution));
}
void toggleResolution() {
    if (IsWindowVisible(resolutionPanel)) { closeResolution(true); return; }
    reveal(get(Resolution));
    RECT anchor{}; GetWindowRect(get(Resolution), &anchor);
    MONITORINFO monitor{sizeof(MONITORINFO)};
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor);
    const int width = px(206), height = px(210);
    int x = std::clamp(static_cast<int>(anchor.left), static_cast<int>(monitor.rcWork.left),
        std::max(static_cast<int>(monitor.rcWork.left), static_cast<int>(monitor.rcWork.right) - width));
    int y = anchor.bottom + px(5);
    if (y + height > monitor.rcWork.bottom) y = std::max(static_cast<int>(monitor.rcWork.top), static_cast<int>(anchor.top) - height - px(5));
    for (size_t i = 0; i < resolutionChecks.size(); ++i) {
        SendMessageW(resolutionChecks[i], WM_SETFONT, reinterpret_cast<WPARAM>(normalFont), TRUE);
        SetWindowPos(resolutionChecks[i], nullptr, px(6), px(32 + static_cast<int>(i) * 34), width - px(12), px(34), SWP_NOZORDER);
    }
    updateSelectionControls();
    SetWindowPos(resolutionPanel, HWND_TOP, x, y, width, height, SWP_SHOWWINDOW);
    InvalidateRect(resolutionPanel, nullptr, FALSE);
    SetFocus(resolutionChecks[0]);
}
void checkResolutionFocus() {
    if (!resolutionPanel || !IsWindowVisible(resolutionPanel)) return;
    const HWND focus = GetFocus();
    if (focus != get(Resolution) && focus != resolutionPanel && !IsChild(resolutionPanel, focus)) closeResolution(false);
}
void beginRename() {
    if (closing || !highlightedKey()) return;
    closeResolution(false);
    const int index = ListView_GetNextItem(get(Results), -1, LVNI_SELECTED);
    reveal(get(Results)); SetFocus(get(Results));
    ListView_EditLabel(get(Results), index);
}
LRESULT beginLabelEdit(NMLVDISPINFOW* info) {
    if (closing || info->item.iItem < 0 || static_cast<size_t>(info->item.iItem) >= rows.size()) return TRUE;
    editingKey = rows[static_cast<size_t>(info->item.iItem)].channel.key(); editComposing = false;
    HWND editor = ListView_GetEditControl(get(Results));
    SendMessageW(editor, EM_SETLIMITTEXT, 512, 0);
    SetWindowSubclass(editor, featureControlProcedure, 71, reinterpret_cast<DWORD_PTR>(this));
    return FALSE;
}
LRESULT endLabelEdit(NMLVDISPINFOW* info) {
    const auto key = editingKey; editingKey = 0; editComposing = false;
    if (!key || !info->item.pszText) return FALSE;
    auto name = scanner::manualName(info->item.pszText);
    if (name.empty()) return FALSE;
    const auto found = std::find_if(rows.begin(), rows.end(), [&](const Row& row) { return row.channel.key() == key; });
    if (found == rows.end() || info->item.iItem != static_cast<int>(found - rows.begin())) return FALSE;
    manualNames[key] = name; found->channel.userName = name; found->cells[0] = name;
    info->item.pszText = found->cells[0].data();
    outputDirty = true; updateInspector(); updateOutput();
    return TRUE; // Native list commits the cleaned name after this notification returns.
}
void finishEditing(bool cancel) {
    const HWND editor = ListView_GetEditControl(get(Results));
    if (editingKey && editor && (cancel || !editComposing))
        SendMessageW(editor, WM_KEYDOWN, cancel ? VK_ESCAPE : VK_RETURN, 0);
}
static LRESULT CALLBACK featureControlProcedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam,
    UINT_PTR subclass, DWORD_PTR data) {
    auto* app = reinterpret_cast<App*>(data);
    if (app->styledCheck(hwnd) && (message == WM_ERASEBKGND || message == WM_PAINT || message == WM_PRINTCLIENT))
        return app->paintCheck(hwnd, message, message == WM_PRINTCLIENT ? reinterpret_cast<HDC>(wParam) : nullptr);
    if (hwnd == app->get(Results) && message == WM_LBUTTONDOWN) {
        LVHITTESTINFO hit{}; hit.pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const int index = ListView_SubItemHitTest(hwnd, &hit);
        RECT cell{}; Header_GetItemRect(ListView_GetHeader(hwnd), 0, &cell);
        MapWindowPoints(ListView_GetHeader(hwnd), hwnd, reinterpret_cast<POINT*>(&cell), 2);
        if (index >= 0 && hit.pt.x >= cell.left + app->px(4) && hit.pt.x < cell.left + app->px(25)) {
            SetFocus(hwnd); ListView_SetCheckState(hwnd, index, !ListView_GetCheckState(hwnd, index)); return 0;
        }
    }
    if (app->editingKey && hwnd != app->get(Results) && hwnd == ListView_GetEditControl(app->get(Results))) {
        if (message == WM_IME_STARTCOMPOSITION) app->editComposing = true;
        if (message == WM_IME_ENDCOMPOSITION) app->editComposing = false;
        if (message == WM_GETDLGCODE) return DefSubclassProc(hwnd, message, wParam, lParam) | DLGC_WANTALLKEYS;
        if (message == WM_KEYDOWN && wParam == VK_RETURN && app->editComposing) return 0;
    }
    if (message == WM_KEYDOWN && hwnd == app->get(Resolution) && wParam == VK_DOWN) {
        if (!IsWindowVisible(app->resolutionPanel)) app->toggleResolution();
        else SetFocus(app->resolutionChecks[0]);
        return 0;
    }
    if (message == WM_KEYDOWN && wParam == VK_ESCAPE && IsWindowVisible(app->resolutionPanel)) {
        app->closeResolution(true); return 0;
    }
    if (message == WM_KILLFOCUS) PostMessageW(app->window, WM_APP + 3, 0, 0);
    if (message == WM_DESTROY && hwnd == app->get(Results)) {
        const auto stateImages = ListView_GetImageList(hwnd, LVSIL_STATE);
        ListView_SetImageList(hwnd, nullptr, LVSIL_STATE);
        if (stateImages) ImageList_Destroy(stateImages);
        ListView_SetImageList(hwnd, nullptr, LVSIL_SMALL); // App owns rowHeightImages.
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(hwnd, featureControlProcedure, subclass);
    return DefSubclassProc(hwnd, message, wParam, lParam);
}
bool featureMessage(MSG& message) {
    const HWND editor = ListView_GetEditControl(get(Results));
    if (editor && message.hwnd == editor && message.message == WM_KEYDOWN) {
        if (message.wParam == VK_RETURN) { if (!editComposing) finishEditing(false); return true; }
        if (message.wParam == VK_ESCAPE) { finishEditing(true); SetFocus(get(Results)); return true; }
        if (message.wParam == VK_TAB) { finishEditing(false); return false; }
    }
    if (!IsWindowVisible(resolutionPanel)) return false;
    const bool inside = message.hwnd == resolutionPanel || IsChild(resolutionPanel, message.hwnd);
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE) { closeResolution(true); return true; }
    if (inside && message.message == WM_KEYDOWN && message.wParam == VK_TAB) {
        const bool back = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        const HWND edge = back ? resolutionChecks.front() : resolutionChecks.back();
        if (GetFocus() == edge) {
            closeResolution(false);
            SetFocus(back ? get(Resolution) : GetNextDlgTabItem(window, get(Resolution), FALSE));
            return true;
        }
    }
    if ((message.message == WM_LBUTTONDOWN || message.message == WM_RBUTTONDOWN || message.message == WM_NCLBUTTONDOWN)
        && !inside && message.hwnd != get(Resolution)) closeResolution(false);
    if (inside && IsDialogMessageW(resolutionPanel, &message)) return true;
    return false;
}
std::uint64_t consumeCaptureJob() noexcept {
    if (captureJob == std::numeric_limits<std::uint64_t>::max()) return 0;
    return ++captureJob;
}
bool startCaptureFor(std::wstring& error, unsigned timeoutSeconds = 0) {
    error.clear();
    if (smoke || closing || captureBusy || !ready) { error = L"当前不可获取截图。"; return false; }
    if (!highlightedKey()) { error = L"请先高亮选中一个已发现频道。"; return false; }
    finishEditing(false);
    scanner::ScanOptions configuration;
    if (!options(configuration)) { error = text(get(Feedback)); return false; }
    if (timeoutSeconds) configuration.probeTimeoutSeconds = timeoutSeconds;
    const auto key = highlightedKey(), job = consumeCaptureJob();
    if (!job) { error = L"截图任务编号已用尽，请重新扫描。"; feedback(error, true); return false; }
    if (!engine.captureFrame(configuration, key, job, error)) {
        error = L"无法获取截图：" + error;
        feedback(error, true);
        return false;
    }
    captureKey = key; captureBusy = true; captureCancelled = false; stopRequested = false;
    captureNotes[key] = L"正在接收并解码新画面…";
    updateCaptureInspector(); updateEnabled();
    return true;
}
void startCapture() {
    std::wstring error;
    startCaptureFor(error);
}
void stopCapture() {
    if (!captureBusy) return;
    captureCancelled = true;
    captureNotes[captureKey] = L"正在取消截图；保留上一次成功画面。";
    updateCaptureInspector();
}
void acceptCapture(const scanner::CaptureResult& result) {
    if (!captureBusy || result.key != captureKey || result.job != captureJob || result.busy || completedCaptureJob == result.job) return;
    captureBusy = false; completedCaptureJob = result.job;
    if (!captureCancelled && result.frame && result.frame->width > 0 && result.frame->height > 0 &&
        result.frame->width <= scanner::CaptureMaxWidth && result.frame->height <= scanner::CaptureMaxHeight &&
        result.frame->bgra.size() == static_cast<size_t>(result.frame->width) * result.frame->height * 4) {
        frames[result.key] = result.frame;
        captureNotes[result.key] = L"已获取新画面 · 仅本次内存预览，不保存图片。";
    } else captureNotes[result.key] = captureCancelled ? L"截图已取消；保留上一次成功画面，可重试。" :
        (result.note.empty() ? L"未获取有效画面；保留上一次成功画面，可重试。" : result.note);
    updateCaptureInspector(); updateEnabled();
}
void updateCaptureInspector() {
    const auto key = highlightedKey();
    const auto note = captureNotes.find(key);
    setText(get(CaptureStatus), !key ? L"高亮选中一个频道后手动获取截图。" :
        note == captureNotes.end() ? L"手动接收并解码当前频道；不会自动截图。" : note->second);
    const auto found = frames.find(key);
    const auto frame = found == frames.end() ? std::shared_ptr<const scanner::VideoFrame>{} : found->second;
    if (shownCaptureKey != key || shownFrame != frame) {
        shownCaptureKey = key; shownFrame = frame;
        InvalidateRect(get(Thumbnail), nullptr, FALSE);
    }
    setText(get(Capture), captureBusy ? L"截图处理中…" : frame ? L"重新获取截图" : L"获取截图");
}
LRESULT drawThumbnail(DRAWITEMSTRUCT* item) const {
    if (!item || item->CtlID != Thumbnail) return FALSE;
    const RECT area = item->rcItem;
    HBRUSH face = CreateSolidBrush(HeaderFill); HPEN edge = CreatePen(PS_SOLID, px(1), Border);
    HGDIOBJ oldPen = SelectObject(item->hDC, edge), oldBrush = SelectObject(item->hDC, face);
    RoundRect(item->hDC, area.left, area.top, area.right, area.bottom, px(8), px(8));
    SelectObject(item->hDC, oldPen); SelectObject(item->hDC, oldBrush); DeleteObject(edge); DeleteObject(face);
    const auto& frame = shownFrame;
    if (frame && !frame->bgra.empty()) {
        FillRect(item->hDC, &area, reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        const int width = area.right - area.left, height = area.bottom - area.top;
        const double scale = std::min(static_cast<double>(width) / frame->width, static_cast<double>(height) / frame->height);
        const int w = std::max(1, static_cast<int>(frame->width * scale)), h = std::max(1, static_cast<int>(frame->height * scale));
        BITMAPINFO bitmap{}; bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bitmap.bmiHeader.biWidth = frame->width; bitmap.bmiHeader.biHeight = -frame->height;
        bitmap.bmiHeader.biPlanes = 1; bitmap.bmiHeader.biBitCount = 32; bitmap.bmiHeader.biCompression = BI_RGB;
        SetStretchBltMode(item->hDC, HALFTONE); SetBrushOrgEx(item->hDC, 0, 0, nullptr);
        StretchDIBits(item->hDC, area.left + (width - w) / 2, area.top + (height - h) / 2, w, h,
            0, 0, frame->width, frame->height, frame->bgra.data(), &bitmap, DIB_RGB_COLORS, SRCCOPY);
    } else {
        const int cx = (area.left + area.right) / 2, cy = (area.top + area.bottom) / 2 - px(9);
        drawIcon(item->hDC, Capture, cx - px(12), cy - px(18), px(24), RGB(129,147,173), HeaderFill);
        SetBkMode(item->hDC, TRANSPARENT); SetTextColor(item->hDC, Muted);
        const auto oldFont = SelectObject(item->hDC, smallFont);
        RECT textArea{area.left + px(8), cy + px(18), area.right - px(8), cy + px(37)};
        DrawTextW(item->hDC, L"此频道尚未截图", -1, &textArea, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(item->hDC, tinyFont); SetTextColor(item->hDC, RGB(154,167,185));
        textArea.top += px(24); textArea.bottom += px(24);
        DrawTextW(item->hDC, L"选中后点击上方「获取截图」", -1, &textArea, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(item->hDC, oldFont);
    }
    return TRUE;
}
