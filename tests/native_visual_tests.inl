// Targeted acceptance for the native desktop layout; no engine initialization or network.
namespace gui_tests {
void scanTextAcceptance(App& app) {
    const auto first = text(app.get(First)), last = text(app.get(Last));
    const auto interval = text(app.get(Interval)), threads = text(app.get(Threads));
    for (const unsigned dpi : {96u, 120u, 144u, 192u}) {
        dpiMessage(app, dpi);
        for (const int width : {242, 272, 288}) {
            app.cards.clear(); app.contentPositions.clear(); app.scanLayout(0, 0, width); app.moveContent();
            for (int state = 0; state < 3; ++state) {
                setText(app.get(First), state == 1 ? L"224.0.0.0" : state == 2 ? L"invalid" : L"239.49.0.0");
                setText(app.get(Last), state == 1 ? L"239.255.255.255" : L"239.49.0.255");
                setText(app.get(Interval), state == 1 ? L"60000" : L"3000");
                setText(app.get(Threads), state == 1 ? L"1" : L"4"); app.updateEstimate();
                const int ids[] = {ThreadsLabel, Threads, Estimate, ScanHint};
                for (int i = 0; i < 4; ++i) {
                    const auto a = relativeRect(app.get(ids[i]), app.view);
                    check(a.bottom <= app.cards.front().bottom && a.right <= app.cards.front().right,
                        "thread controls and notes remain inside the scan card");
                    for (int j = i + 1; j < 4; ++j) {
                        const auto b = relativeRect(app.get(ids[j]), app.view); RECT intersection{};
                        check(!IntersectRect(&intersection, &a, &b), "thread label/input/estimate/note never overlap");
                    }
                    if (ids[i] == Threads) continue;
                    HWND control = app.get(ids[i]); RECT client{}; GetClientRect(control, &client);
                    RECT measured{0, 0, client.right, 0}; HDC dc = GetDC(control);
                    auto old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(control, WM_GETFONT, 0, 0)));
                    const auto value = text(control);
                    DrawTextW(dc, value.c_str(), -1, &measured, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
                    SelectObject(dc, old); ReleaseDC(control, dc);
                    if (measured.right > client.right || measured.bottom > client.bottom)
                        std::cerr << "Text overflow dpi=" << dpi << " width=" << width << " state=" << state << " id=" << ids[i]
                            << " need=" << measured.right << 'x' << measured.bottom << " available=" << client.right << 'x' << client.bottom << '\n';
                    check(measured.right <= client.right && measured.bottom <= client.bottom,
                        "thread/estimate/note full text fits its actual font and DPI");
                }
            }
        }
    }
    setText(app.get(First), first); setText(app.get(Last), last);
    setText(app.get(Interval), interval); setText(app.get(Threads), threads); app.updateEstimate();
    dpiMessage(app, 96); app.layout();
}

void visualAcceptance(App& app) {
    scanTextAcceptance(app);
    dpiMessage(app, 96); resize(app, 1920, 1040); app.scrollTo(0);
    check(app.contentHeight <= app.viewportHeight && (GetWindowLongPtrW(app.view,GWL_STYLE)&WS_VSCROLL)==0,
        "1920x1080 work-area window needs no outer vertical scrollbar");
    check(app.cards.size()==7 && app.cards[2].bottom==app.cards[6].bottom && app.cards[0].top==app.cards[3].top,
        "left settings and right content share their top and bottom");
    const auto image=relativeRect(app.get(Thumbnail),app.view), detail=relativeRect(app.get(Inspector),app.view), title=relativeRect(app.get(InspectorTitle),app.view);
    check(image.right-image.left==480 && image.bottom-image.top==270 && image.top==title.top && image.left-detail.right==24,
        "480x270 screenshot top aligns with detail title and moves inward with 24px gap");
    check(relativeRect(app.get(Preview),app.view).bottom<=app.viewportHeight && relativeRect(app.get(Target),app.view).bottom<=app.viewportHeight,
        "full-screen preview and output target remain visible without clipping");
    check(relativeRect(app.get(BrandMark),app.window).left==app.cards[0].left,
        "header alignment remains stable when outer scrollbar disappears");
    for (int id:{First,Last,Threads,Concurrency,Timeout,Directory,Filename,Prefix}) {
        HWND field=app.get(id); const auto style=GetWindowLongPtrW(field,GWL_STYLE);
        check((style&WS_BORDER)==0 && (GetWindowLongPtrW(field,GWL_EXSTYLE)&WS_EX_CLIENTEDGE)==0,
            "input has no second system border");
        RECT windowRect{},client{};POINT origin{};GetWindowRect(field,&windowRect);GetClientRect(field,&client);ClientToScreen(field,&origin);
        HDC dc=GetDC(field);auto previous=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(field,WM_GETFONT,0,0)));
        TEXTMETRICW metric{};GetTextMetricsW(dc,&metric);SelectObject(dc,previous);ReleaseDC(field,dc);
        check(std::abs(client.bottom-metric.tmHeight)<=1 && std::abs((origin.y-windowRect.top)-(windowRect.bottom-origin.y-client.bottom))<=1,
            "input centers its own actual font rather than the body font");
    }
    auto fixtures=channels(); fixtures.resize(6);refreshInjected(app,fixtures);app.selectAll(true);
    HWND list=app.get(Results);ListView_EnsureVisible(list,0,FALSE);
    ListView_SetItemState(list,1,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
    RECT row{},next{},header{};ListView_GetItemRect(list,0,&row,LVIR_BOUNDS);ListView_GetItemRect(list,1,&next,LVIR_BOUNDS);
    GetClientRect(ListView_GetHeader(list),&header);
    check(next.top-row.top==33 && header.bottom==32,"actual native row/header heights are 33/32 pixels");
    RECT client{};GetClientRect(list,&client);HDC screen=GetDC(list),dc=CreateCompatibleDC(screen);
    HBITMAP bitmap=CreateCompatibleBitmap(screen,client.right,client.bottom);auto oldBitmap=SelectObject(dc,bitmap);
    for(int focusPass=0;focusPass<2;++focusPass) {
        SetFocus(focusPass ? app.get(First) : list);
        for(int i=0;i<3;++i) {
            NMLVCUSTOMDRAW draw{};draw.nmcd.hdr.hwndFrom=list;draw.nmcd.hdr.idFrom=Results;draw.nmcd.hdr.code=NM_CUSTOMDRAW;
            draw.nmcd.dwDrawStage=CDDS_ITEMPREPAINT;draw.nmcd.hdc=dc;draw.nmcd.dwItemSpec=i;
            // Deliberately misleading custom-draw flags must not color checked rows as current.
            draw.nmcd.uItemState=CDIS_SELECTED;
            app.notify(&draw.nmcd.hdr);RECT r{};ListView_GetItemRect(list,i,&r,LVIR_BOUNDS);
            check(GetPixel(dc,app.px(100),r.top+3)==(i==1?CurrentRow:Paper),"only actual selected row is blue, even after focus leaves list");
            if(i==1) check(GetPixel(dc,1,r.top+3)==CurrentBar,"current row has its blue 3px marker");
        }
    }
    SelectObject(dc,oldBitmap);DeleteObject(bitmap);DeleteDC(dc);ReleaseDC(list,screen);
    ListView_SetItemState(list,1,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
    const bool wasChecked=ListView_GetCheckState(list,0)!=FALSE;
    SendMessageW(list,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(12,(row.top+row.bottom)/2));
    SendMessageW(list,WM_LBUTTONUP,0,MAKELPARAM(12,(row.top+row.bottom)/2));
    check((ListView_GetCheckState(list,0)!=FALSE)!=wasChecked && ListView_GetNextItem(list,-1,LVNI_SELECTED)==1,
        "painted checkbox hit toggles export without moving the highlighted detail row");
    app.updateInspector();
    HWND inspector=app.get(Inspector);CHARRANGE range{0,2};SendMessageW(inspector,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&range));
    CHARFORMAT2W format{};format.cbSize=sizeof(format);SendMessageW(inspector,EM_GETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&format));
    check(format.crTextColor==RGB(145,160,178),"detail labels have the separate muted color");
    PARAFORMAT2 paragraph{};paragraph.cbSize=sizeof(paragraph);SendMessageW(inspector,EM_GETPARAFORMAT,0,reinterpret_cast<LPARAM>(&paragraph));
    check(paragraph.cTabCount==1 && paragraph.rgxTabs[0]==76*15 && paragraph.dySpaceAfter==4*15,
        "detail uses a real tab column and paragraph spacing, not spaces");
    HWND preview=app.get(Preview);RECT formatted{};SendMessageW(preview,EM_GETRECT,0,reinterpret_cast<LPARAM>(&formatted));
    check(formatted.left>=10 && formatted.top>=10 && (GetWindowLongPtrW(preview,GWL_STYLE)&WS_HSCROLL)==0,
        "M3U preview has internal padding and wraps rather than a permanent horizontal scrollbar");
    app.toggleResolution();RECT popup{};GetWindowRect(app.resolutionPanel,&popup);
    check(popup.right-popup.left==206 && popup.bottom-popup.top==210,"resolution popup uses the design size independently of its trigger");
    app.closeResolution(false);
    const DWORD before=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
    screen=GetDC(app.window);dc=CreateCompatibleDC(screen);bitmap=CreateCompatibleBitmap(screen,220,50);oldBitmap=SelectObject(dc,bitmap);
    for(int i=0;i<100;++i){DRAWITEMSTRUCT item{};item.CtlID=Progress;item.hDC=dc;item.rcItem={0,0,200,5};app.progressPermille=500;app.drawItem(&item);app.drawIcon(dc,Capture,0,10,16,Blue,Paper);}
    SelectObject(dc,oldBitmap);DeleteObject(bitmap);DeleteDC(dc);ReleaseDC(app.window,screen);
    check(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)<=before+1,"repeated progress/icon paints release all GDI handles");
    app.progressPermille=0;app.selectAll(true);SetFocus(app.get(First));resize(app,1280,900);app.scrollTo(0);
    { Fixture warm; warm.create(app.instance); }
    const DWORD lifecycleBefore=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
    for(int i=0;i<3;++i) { Fixture temporary; temporary.create(app.instance); }
    check(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)<=lifecycleBefore+1,"GUI creation/destruction releases row and checkbox image lists");
}
} // namespace gui_tests
