// GDI visual primitives. RoundRect takes ellipse diameter, not CSS radius.
void rounded(HDC dc, RECT rect, COLORREF face, COLORREF edge, int radius) const {
    HBRUSH brush = CreateSolidBrush(face); HPEN pen = CreatePen(PS_SOLID, 1, edge);
    auto oldBrush = SelectObject(dc, brush), oldPen = SelectObject(dc, pen);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, px(radius * 2), px(radius * 2));
    SelectObject(dc, oldBrush); SelectObject(dc, oldPen); DeleteObject(brush); DeleteObject(pen);
}
void drawIcon(HDC target, int id, int left, int top, int size, COLORREF color, COLORREF face) const {
    // Supersample the same 24-unit outline at every DPI, without a font dependency.
    const int side = size * 4;
    HDC dc = CreateCompatibleDC(target); HBITMAP bitmap = CreateCompatibleBitmap(target, side, side);
    if (!dc || !bitmap) { if (dc) DeleteDC(dc); if (bitmap) DeleteObject(bitmap); return; }
    auto oldBitmap = SelectObject(dc, bitmap); RECT bounds{0, 0, side, side};
    HBRUSH fill = CreateSolidBrush(face); FillRect(dc, &bounds, fill); DeleteObject(fill);
    LOGBRUSH lb{BS_SOLID, color, 0};
    HPEN pen = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND,
        std::max(1, MulDiv(side, 16, 240)), &lb, 0, nullptr);
    auto oldPen = SelectObject(dc, pen), oldBrush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
    auto p = [&](int n) { return MulDiv(n, side, 24); };
    auto line = [&](std::initializer_list<POINT> points) {
        std::vector<POINT> scaled; for (auto point : points) scaled.push_back({p(point.x), p(point.y)});
        Polyline(dc, scaled.data(), static_cast<int>(scaled.size()));
    };
    auto circle = [&](int x, int y, int r) { Ellipse(dc, p(x-r), p(y-r), p(x+r), p(y+r)); };
    switch (id) {
    case BrandMark: circle(12,12,9); circle(12,12,5); line({{12,3},{12,12},{18,6}}); circle(12,12,1); break;
    case Start: line({{8,5},{19,12},{8,19},{8,5}}); break;
    case Stop: RoundRect(dc,p(6),p(6),p(18),p(18),p(2),p(2)); break;
    case Save: line({{12,3},{12,15}}); line({{7,10},{12,15},{17,10}}); line({{4,16},{4,21},{20,21},{20,16}}); break;
    case Rename: line({{15,4},{20,9}}); line({{4,20},{9,19},{21,7},{16,2},{4,14},{4,20}}); break;
    case ScanElapsed: circle(12,12,9); line({{12,6},{12,12},{16,14}}); break;
    case Resolution: line({{7,10},{12,15},{17,10}}); break;
    default: line({{3,7},{8,7},{10,4},{14,4},{16,7},{21,7},{21,20},{3,20},{3,7}}); circle(12,13,4); break;
    }
    SelectObject(dc, oldPen); SelectObject(dc, oldBrush); DeleteObject(pen);
    const int mode = SetStretchBltMode(target, HALFTONE); POINT origin{}; SetBrushOrgEx(target, 0, 0, &origin);
    StretchBlt(target,left,top,size,size,dc,0,0,side,side,SRCCOPY);
    SetBrushOrgEx(target, origin.x, origin.y, nullptr); SetStretchBltMode(target, mode);
    SelectObject(dc, oldBitmap); DeleteObject(bitmap); DeleteDC(dc);
}
void drawCheckBox(HDC dc, RECT box, bool selected, bool enabled) const {
    rounded(dc, box, selected ? (enabled ? Blue : RGB(170,182,199)) : Paper,
        selected ? Blue : FieldLine, 3);
    if (selected) {
        HPEN pen = CreatePen(PS_SOLID, std::max(1, px(2)), Paper); auto old = SelectObject(dc, pen);
        MoveToEx(dc, box.left + px(3), box.top + px(7), nullptr);
        LineTo(dc, box.left + px(6), box.top + px(10)); LineTo(dc, box.left + px(11), box.top + px(4));
        SelectObject(dc, old); DeleteObject(pen);
    }
}
bool styledCheck(HWND control) const {
    const int id = GetDlgCtrlID(control);
    return id == ProbeEnabled || id == NamePreference || id == SelectAll || (id >= 2000 && id < 2004);
}
LRESULT paintCheck(HWND control, UINT message, HDC printDC = nullptr) const {
    if (message == WM_ERASEBKGND) return 1;
    if (message != WM_PAINT && message != WM_PRINTCLIENT) return -1;
    PAINTSTRUCT paint{}; HDC dc = printDC ? printDC : BeginPaint(control, &paint);
    RECT area{}; GetClientRect(control, &area);
    const bool enabled = IsWindowEnabled(control) != FALSE, selected = Button_GetCheck(control) == BST_CHECKED;
    const int id = GetDlgCtrlID(control); const bool tier = id >= 2000 && id < 2004;
    const COLORREF face = tier && selected ? CurrentRow : Paper;
    FillRect(dc, &area, paperBrush);
    if (tier && (selected || GetFocus() == control)) rounded(dc, area, face, face, 4);
    const int left = tier ? px(9) : px(1), top = (area.bottom - px(14)) / 2;
    RECT box{left, top, left + px(14), top + px(14)}; drawCheckBox(dc, box, selected, enabled);
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, !enabled ? Muted : tier && selected ? Blue : LabelText);
    auto old = SelectObject(dc, tier ? normalFont : smallFont);
    RECT label{box.right + px(7), 0, area.right - px(3), area.bottom};
    DrawTextW(dc, text(control).c_str(), -1, &label, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (GetFocus() == control) { RECT focus = area; InflateRect(&focus, -px(2), -px(2)); DrawFocusRect(dc, &focus); }
    SelectObject(dc, old); if (!printDC) EndPaint(control, &paint); return 0;
}
LRESULT drawItem(DRAWITEMSTRUCT* item) const {
    if (!item) return FALSE;
    const int id = static_cast<int>(item->CtlID);
    HDC dc = item->hDC; RECT area = item->rcItem;
    if (id == Thumbnail) return drawThumbnail(item);
    if (id == AdapterBox) {
        const COLORREF face = (item->itemState & ODS_SELECTED) ? CurrentRow : Paper;
        HBRUSH fill = CreateSolidBrush(face); FillRect(dc, &area, fill); DeleteObject(fill);
        std::wstring caption;
        if (item->itemID != static_cast<UINT>(-1)) {
            const LRESULT length = SendMessageW(item->hwndItem, CB_GETLBTEXTLEN, item->itemID, 0);
            if (length >= 0 && length < 32768) { caption.resize(static_cast<size_t>(length) + 1); SendMessageW(item->hwndItem, CB_GETLBTEXT, item->itemID, reinterpret_cast<LPARAM>(caption.data())); caption.resize(static_cast<size_t>(length)); }
        }
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, Ink); auto old = SelectObject(dc, normalFont);
        area.left += px(7); area.right -= px(5);
        DrawTextW(dc, caption.c_str(), -1, &area, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(dc, old); return TRUE;
    }
    if (id == BrandMark) {
        FillRect(dc, &area, backgroundBrush); rounded(dc, area, Blue, Blue, 11);
        drawIcon(dc, BrandMark, area.left + px(6), area.top + px(6), px(28), Paper, Blue); return TRUE;
    }
    if (id == Progress) {
        rounded(dc, area, RGB(237,241,246), RGB(237,241,246), 3);
        RECT value = area; value.right = value.left + MulDiv(value.right - value.left, std::clamp(progressPermille, 0, 1000), 1000);
        if (value.right > value.left) rounded(dc, value, RGB(60,117,230), RGB(60,117,230), 3);
        return TRUE;
    }
    if (id == ScanElapsed) {
        FillRect(dc, &area, paperBrush); SetBkMode(dc, TRANSPARENT);
        const auto value = text(item->hwndItem); const auto split = value.find(L"  ");
        const auto clock = split == std::wstring::npos ? value : value.substr(split + 2);
        drawIcon(dc, ScanElapsed, area.left, area.top + (area.bottom - area.top - px(14)) / 2, px(14), Muted, Paper);
        RECT label = area; label.left += px(20); label.right = label.left + px(48);
        auto old = SelectObject(dc, tinyFont); SetTextColor(dc, Muted);
        DrawTextW(dc, L"扫描用时", -1, &label, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        RECT number = area; number.left = label.right + px(8);
        SelectObject(dc, clockFont); SetTextColor(dc, ClockText);
        DrawTextW(dc, clock.c_str(), -1, &number, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old); return TRUE;
    }
    if (id == DetailState) {
        const auto value = text(item->hwndItem);
        const bool complete = value == L"完成";
        const COLORREF face = complete ? RGB(236,247,242) : RGB(255,247,231);
        FillRect(dc, &area, paperBrush); rounded(dc, area, face, face, 3);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, complete ? Good : RGB(157,116,40));
        auto old = SelectObject(dc, tinyFont); DrawTextW(dc,value.c_str(),-1,&area,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
        SelectObject(dc,old); return TRUE;
    }
    if (id == ScanTitle || id == ProbeTitle || id == OutputTitle) {
        FillRect(dc, &area, paperBrush); SetBkMode(dc, TRANSPARENT);
        const auto value = text(item->hwndItem); const auto split = value.find(L'\x1');
        const auto index = value.substr(0, split), caption = split == std::wstring::npos ? value : value.substr(split + 1);
        auto old = SelectObject(dc, monoFont); SetTextColor(dc, IndexText);
        DrawTextW(dc,index.c_str(),-1,&area,DT_LEFT|DT_SINGLELINE|DT_VCENTER);
        SIZE size{}; GetTextExtentPoint32W(dc,index.c_str(),static_cast<int>(index.size()),&size);
        area.left += size.cx + px(8); SelectObject(dc,headingFont); SetTextColor(dc,Ink);
        DrawTextW(dc,caption.c_str(),-1,&area,DT_LEFT|DT_SINGLELINE|DT_VCENTER);
        SelectObject(dc,old); return TRUE;
    }
    const bool push = id == Start || id == Stop || id == ProbeSelected || id == Save || id == Refresh || id == Browse || id == AutoName || id == Resolution || id == Rename || id == Capture || id == Copy;
    if (!push) return FALSE;
    const bool disabled = (item->itemState & ODS_DISABLED) != 0, pressed = (item->itemState & ODS_SELECTED) != 0;
    const bool primary = id == Start, accent = id == Capture, link = id == AutoName || id == Copy;
    POINT cursor{}; GetCursorPos(&cursor); ScreenToClient(item->hwndItem, &cursor);
    const bool hover = PtInRect(&area,cursor) != FALSE && !disabled;
    const COLORREF face = disabled ? RGB(247,248,250) : primary ? (pressed ? RGB(32,87,199) : Blue) : pressed ? BlueSoft : hover ? RGB(242,246,255) : accent ? RGB(244,247,255) : Paper;
    const COLORREF color = disabled ? RGB(158,169,184) : primary ? Paper : accent || link ? Blue : RGB(52,68,91);
    FillRect(dc,&area,GetParent(item->hwndItem) == window ? backgroundBrush : paperBrush);
    if (!link) rounded(dc,area,face,primary ? Blue : accent ? RGB(189,208,244) : FieldLine,5);
    std::wstring caption = text(item->hwndItem);
    // Hide mnemonic suffixes visually, retaining the real button text for keyboard accelerators.
    const auto mnemonic = caption.find(L"(&"); if (mnemonic != std::wstring::npos) caption.erase(mnemonic);
    auto old = SelectObject(dc, GetParent(item->hwndItem) == window ? normalFont : smallFont);
    SetTextColor(dc,color); SetBkMode(dc,TRANSPARENT);
    if (id == Resolution) {
        const auto arrow = caption.find(L" ▾"); if (arrow != std::wstring::npos) caption.erase(arrow);
        RECT label = area; label.left += px(8); label.right -= px(26);
        DrawTextW(dc,caption.c_str(),-1,&label,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
        drawIcon(dc,Resolution,area.right-px(22),area.top+(area.bottom-area.top-px(14))/2,px(14),Muted,face);
    } else {
        const bool icon = id == Start || id == Stop || id == Save || id == Rename || id == Capture;
        RECT measured{}; DrawTextW(dc,caption.c_str(),-1,&measured,DT_CALCRECT|DT_SINGLELINE|DT_NOPREFIX);
        const int total = measured.right + (icon ? px(22) : 0);
        RECT label = area; label.left = area.left + std::max<LONG>(px(5), (area.right-area.left-total)/2);
        if (icon) { drawIcon(dc,id,label.left,area.top+(area.bottom-area.top-px(16))/2,px(16),color,face); label.left += px(22); }
        DrawTextW(dc,caption.c_str(),-1,&label,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
    }
    if (item->itemState & ODS_FOCUS) { RECT focus=area; InflateRect(&focus,-px(3),-px(3)); DrawFocusRect(dc,&focus); }
    SelectObject(dc,old); return TRUE;
}
