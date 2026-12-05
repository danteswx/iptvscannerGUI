// Native control styling and text formatting. Keep native focus, selection and accessibility.
bool inputField(int id) const {
    return id == First || id == Last || id == Port || id == Interval || id == Threads ||
        id == Concurrency || id == Timeout || id == Directory || id == Filename || id == Prefix;
}
bool codeField(int id) const { return id == Preview || id == Target; }
void configureListMetrics() {
    HWND list = get(Results);
    // Report rows are sized by the small image list. No fake row data is inserted.
    HIMAGELIST images = ImageList_Create(1, std::max(1, px(33) - 1), ILC_COLOR32, 1, 1);
    if (!images) throw std::runtime_error("Cannot allocate list row metrics");
    ListView_SetImageList(list, images, LVSIL_SMALL);
    if (rowHeightImages) ImageList_Destroy(rowHeightImages);
    rowHeightImages = images;
    HWND header = ListView_GetHeader(list);
    SendMessageW(header, WM_SETFONT, reinterpret_cast<WPARAM>(tinyFont), FALSE);
    SetWindowPos(list, nullptr, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}
void textFormat(HWND control, int size, COLORREF color, const wchar_t* family) const {
    CHARFORMAT2W format{}; format.cbSize = sizeof(format);
    format.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR | CFM_BOLD | CFM_LINK;
    format.yHeight = MulDiv(size * 15, static_cast<int>(dpi), static_cast<int>(windowDpi(control)));
    format.crTextColor = color;
    lstrcpynW(format.szFaceName, family, LF_FACESIZE);
    SendMessageW(control, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&format));
}
void formatDetail() {
    HWND control = get(Inspector);
    if (!control || detailFormatting) return;
    detailFormatting = true;
    CHARRANGE selection{}; SendMessageW(control, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&selection));
    POINT scrollPoint{}; SendMessageW(control, EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scrollPoint));
    CHARRANGE all{0, -1}; SendMessageW(control, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&all));
    textFormat(control, 11, RGB(92, 109, 133), L"Microsoft YaHei UI");
    PARAFORMAT2 paragraph{}; paragraph.cbSize = sizeof(paragraph);
    paragraph.dwMask = PFM_LINESPACING | PFM_SPACEAFTER | PFM_TABSTOPS | PFM_STARTINDENT | PFM_OFFSET;
    paragraph.bLineSpacingRule = 4; paragraph.dyLineSpacing = 17 * 15;
    paragraph.dySpaceAfter = 4 * 15; paragraph.cTabCount = 1; paragraph.rgxTabs[0] = 76 * 15;
    paragraph.dxStartIndent = 0; paragraph.dxOffset = 76 * 15;
    SendMessageW(control, EM_SETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&paragraph));
    GETTEXTLENGTHEX lengthInfo{GTL_NUMCHARS, 1200};
    const auto length = SendMessageW(control, EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&lengthInfo), 0);
    std::wstring value(static_cast<size_t>(std::max<LRESULT>(0, length)) + 1, L'\0');
    GETTEXTEX info{}; info.cb = static_cast<DWORD>(value.size() * sizeof(wchar_t)); info.codepage = 1200;
    const auto copied = SendMessageW(control, EM_GETTEXTEX, reinterpret_cast<WPARAM>(&info), reinterpret_cast<LPARAM>(value.data()));
    value.resize(static_cast<size_t>(std::max<LRESULT>(0, copied)));
    for (size_t start = 0; start < value.size();) {
        const auto end = value.find(L'\r', start), tab = value.find(L'\t', start);
        if (tab != std::wstring::npos && (end == std::wstring::npos || tab < end)) {
            CHARRANGE label{static_cast<LONG>(start), static_cast<LONG>(tab)};
            SendMessageW(control, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&label));
            textFormat(control, 11, RGB(145, 160, 178), L"Microsoft YaHei UI");
        }
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    SendMessageW(control, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&selection));
    SendMessageW(control, EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scrollPoint));
    SendMessageW(control, EM_SETMODIFY, FALSE, 0);
    detailFormatting = false;
}
void formatPreview() {
    HWND control = get(Preview);
    if (!control || detailFormatting) return;
    detailFormatting = true;
    CHARRANGE selection{}; SendMessageW(control, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&selection));
    POINT scrollPoint{}; SendMessageW(control, EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scrollPoint));
    CHARRANGE all{0, -1}; SendMessageW(control, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&all));
    textFormat(control, 11, RGB(91, 114, 148), L"Consolas");
    PARAFORMAT2 paragraph{}; paragraph.cbSize = sizeof(paragraph);
    paragraph.dwMask = PFM_LINESPACING | PFM_SPACEAFTER;
    paragraph.bLineSpacingRule = 4; paragraph.dyLineSpacing = 19 * 15; paragraph.dySpaceAfter = 0;
    SendMessageW(control, EM_SETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&paragraph));
    SendMessageW(control, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&selection));
    SendMessageW(control, EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scrollPoint));
    SendMessageW(control, EM_SETMODIFY, FALSE, 0);
    detailFormatting = false;
}
void updateTextViewport(HWND control) const {
    const int id = GetDlgCtrlID(control);
    if (id != Inspector && id != Preview && id != Target && id != InspectorName && id != InspectorAddress) return;
    if (GetPropW(control, L"UpdatingTextViewport")) return;
    SetPropW(control, L"UpdatingTextViewport", reinterpret_cast<HANDLE>(1));
    ShowScrollBar(control, SB_VERT, FALSE);
    RECT client{}; GetClientRect(control, &client);
    const int inset = id == Preview ? px(10) : 0;
    RECT rect{inset, inset, std::max(inset + 1, static_cast<int>(client.right) - inset), std::max(inset + 1, static_cast<int>(client.bottom) - inset)};
    SendMessageW(control, EM_SETRECTNP, 0, reinterpret_cast<LPARAM>(&rect));
    bool overflow = false;
    if (id == Inspector || id == Preview) {
        GETTEXTLENGTHEX lengthInfo{GTL_NUMCHARS, 1200};
        const LRESULT length = SendMessageW(control, EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&lengthInfo), 0);
        POINTL last{}; POINT first{};
        SendMessageW(control, EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&first));
        SendMessageW(control, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&last), length);
        overflow = last.y + first.y + px(id == Preview ? 19 : 17) > rect.bottom;
    } else {
        HDC dc = GetDC(control); auto old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(control, WM_GETFONT, 0, 0)));
        TEXTMETRICW metric{}; GetTextMetricsW(dc, &metric); SelectObject(dc, old); ReleaseDC(control, dc);
        overflow = SendMessageW(control, EM_GETLINECOUNT, 0, 0) * metric.tmHeight > rect.bottom - rect.top;
    }
    if (overflow) {
        ShowScrollBar(control, SB_VERT, TRUE); GetClientRect(control, &client);
        rect.right = std::max(inset + 1, static_cast<int>(client.right) - inset);
        SendMessageW(control, EM_SETRECTNP, 0, reinterpret_cast<LPARAM>(&rect));
    }
    RemovePropW(control, L"UpdatingTextViewport");
}
void paintFieldFrame(HWND control, HDC dc, const RECT& bounds) const {
    RECT area = bounds;
    FillRect(dc, &area, paperBrush);
    rounded(dc, area, Paper, GetFocus() == control ? RGB(116, 159, 241) : FieldLine, 4);
}
LRESULT paintListRow(NMLVCUSTOMDRAW* draw) const {
    HWND list = get(Results); const int index = static_cast<int>(draw->nmcd.dwItemSpec);
    if (index < 0 || static_cast<size_t>(index) >= rows.size()) return CDRF_DODEFAULT;
    HDC dc = draw->nmcd.hdc; RECT row{}; ListView_GetItemRect(list, index, &row, LVIR_BOUNDS);
    RECT client{}; GetClientRect(list, &client); row.right = client.right;
    const bool current = (ListView_GetItemState(list, index, LVIS_SELECTED) & LVIS_SELECTED) != 0;
    HBRUSH fill = CreateSolidBrush(current ? CurrentRow : Paper); FillRect(dc, &row, fill); DeleteObject(fill);
    const int saved = SaveDC(dc);
    IntersectClipRect(dc, client.left, row.top, client.right, row.bottom);
    SetBkMode(dc, TRANSPARENT); SelectObject(dc, normalFont);
    HWND header = ListView_GetHeader(list);
    for (int column = 0; column < 7; ++column) {
        RECT cell{}; Header_GetItemRect(header, column, &cell);
        MapWindowPoints(header, list, reinterpret_cast<POINT*>(&cell), 2);
        cell.top = row.top; cell.bottom = row.bottom;
        RECT label = cell; label.left += px(7); label.right -= px(7);
        if (column == 0) {
            RECT hit{}; ListView_GetItemRect(list, index, &hit, LVIR_ICON);
            const int boxX = cell.left + px(7);
            RECT box{boxX, row.top + (row.bottom - row.top - px(14)) / 2, boxX + px(14), row.top + (row.bottom - row.top - px(14)) / 2 + px(14)};
            drawCheckBox(dc, box, ListView_GetCheckState(list, index) != FALSE, IsWindowEnabled(list) != FALSE);
            label.left = box.right + px(7);
            if (current) { RECT bar{cell.left, row.top, cell.left + px(3), row.bottom}; HBRUSH brush = CreateSolidBrush(CurrentBar); FillRect(dc, &bar, brush); DeleteObject(brush); }
        }
        SetTextColor(dc, current ? CurrentText : column == 0 ? NameText : TableText);
        if (!(column == 0 && editingKey == rows[static_cast<size_t>(index)].channel.key()))
            DrawTextW(dc, rows[static_cast<size_t>(index)].cells[column].c_str(), -1, &label, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    HPEN rule = CreatePen(PS_SOLID, 1, RGB(238, 241, 246)); auto previous = SelectObject(dc, rule);
    MoveToEx(dc, row.left, row.bottom - 1, nullptr); LineTo(dc, row.right, row.bottom - 1);
    SelectObject(dc, previous); DeleteObject(rule); RestoreDC(dc, saved);
    return CDRF_SKIPDEFAULT;
}
