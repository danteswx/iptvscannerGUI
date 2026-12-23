// Real HWND and MCP adapters; injected channel/frames only, no socket or Npcap work.
namespace gui_tests {
void mcpUiAcceptance(App& app) {
    using scanner::mcp::Json;
    const auto parse = [](const std::string& source) {
        Json value; std::string error;
        check(scanner::mcp::parseJson(source, value, error) && value.isObject(), "parse MCP result object");
        return value;
    };
    const auto call = [&](const char* tool, Json arguments, bool error = false) {
        Json params = Json::makeObject(), request = Json::makeObject();
        params.set("name", Json::makeString(tool)); params.set("arguments", std::move(arguments));
        request.set("jsonrpc", Json::makeString("2.0")); request.set("id", Json::makeInt(42));
        request.set("method", Json::makeString("tools/call")); request.set("params", std::move(params));
        scanner::mcp::Job job;
        scanner::mcp::serialize(request, job.line); app.mcpHandleJob(&job);
        const auto envelope = parse(job.response);
        const auto* result = envelope.find("result");
        check(result && envelope.find("id") && envelope.find("id")->integer == 42, "MCP preserves request id");
        const auto* content = result->find("content");
        const auto* isError = result->find("isError");
        check(isError && isError->isBool() && isError->boolean == error && content && content->items.size() == 1,
            std::string("MCP tool response: ") + tool);
        return parse(content->items[0].find("text")->text);
    };
    app.mcpSession = "offline-fixture"; app.mcpBatch = 7;
    app.statistics = {}; app.closing = false; app.manualNames.clear();
    const std::vector<scanner::Channel> fixture{
        {0xef310001u, 1234, scanner::Transport::Rtp, {L"原频道", L"电视台", L"H.264", L"1920x1080"}, scanner::ProbeState::Complete, {}, {}},
        {0xef310002u, 1234, scanner::Transport::Udp, {L"标清", L"电视台", L"MPEG-2", L"720x576"}, scanner::ProbeState::Complete, {}, {}}
    };
    refreshInjected(app, {});
    refreshInjected(app, fixture);
    const auto filter = call("set_resolution_filter", parse(R"({"heights":[720,1080]})"));
    check(filter.find("checkedCount")->integer == 1 && ListView_GetItemCount(app.get(Results)) == 2 &&
        app.checked.count(fixture[0].key()) == 1, "MCP resolution union changes GUI checks but not rows");
    const auto page = call("get_channels", parse(R"({"limit":1})"));
    check(page.find("hasMore")->boolean && page.find("total")->integer == 2, "MCP channel paging");
    const auto& row = page.find("channels")->items[0];
    check(row.find("address")->text == "rtp://239.49.0.1:1234" && row.find("resolutionFilterMatched")->boolean,
        "full RTP address and resolution match returned");
    const auto id = row.find("id")->text;
    Json rename = Json::makeObject(); rename.set("id", Json::makeString(id));
    rename.set("name", Json::makeString(u8" 新频道 ")); rename.set("expectedName", Json::makeString(u8"原频道"));
    call("rename_channel", rename, true);
    rename.set("confirmed", Json::makeBool(true));
    app.mcpBatch++;
    call("rename_channel", rename, true);
    app.mcpBatch--;
    call("rename_channel", rename);
    check(cell(app.get(Results), 0, 0) == L"新频道" && contains(app.playlistText, L"新频道"),
        "confirmed rename updates GUI and M3U preview");
    call("rename_channel", rename, true); // stale expected name
    refreshInjected(app, fixture);
    check(cell(app.get(Results), 0, 0) == L"新频道", "late metadata does not overwrite MCP rename");
    check(call("start_scan", Json::makeObject(), true).find("error")->text == "confirmation_required",
        "existing rows protect against unconfirmed replacement before engine call");
    app.statistics.busy = true;
    check(call("cancel_scan", Json::makeObject()).find("ok")->boolean && app.stopRequested && app.rows.size() == 2,
        "cancel uses GUI stop state and retains rows (real engine was never started)");
    app.stopRequested = false; app.statistics = {};

    const auto frame = std::make_shared<scanner::VideoFrame>();
    frame->width = 2; frame->height = 2;
    frame->bgra = {0, 0, 255, 0, 0, 255, 0, 0, 255, 0, 0, 0, 255, 255, 255, 0};
    std::string png, error;
    check(scanner::mcp::encodePng(*frame, png, error), "encode bounded BGRA frame");
    const auto key = fixture[0].key(); app.frames[key] = frame;
    const auto imageReply = parse(app.mcpCaptureResponse(Json::makeInt(42), true, key, L""));
    const auto& image = imageReply.find("result")->find("content")->items[0];
    check(image.find("type")->text == "image" && image.find("mimeType")->text == "image/png" &&
        image.find("data")->text == scanner::mcp::base64Encode(png), "MCP image content carries the complete PNG");
    const auto failedReply = parse(app.mcpCaptureResponse(Json::makeInt(42), false, key, L"offline failure"));
    check(failedReply.find("result")->find("isError")->boolean &&
        failedReply.find("result")->find("content")->items[0].find("type")->text == "text" &&
        app.frames.at(key) == frame, "failed capture never returns a cached picture and leaves preview intact");

    const auto release = [](IUnknown* object) { if (object) object->Release(); };
    using Factory = std::unique_ptr<IWICImagingFactory, decltype(release)>;
    using Stream = std::unique_ptr<IWICStream, decltype(release)>;
    using Decoder = std::unique_ptr<IWICBitmapDecoder, decltype(release)>;
    using Bitmap = std::unique_ptr<IWICBitmapFrameDecode, decltype(release)>;
    IWICImagingFactory* factoryRaw = nullptr;
    check(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&factoryRaw))), "create independent system PNG decoder");
    Factory factory(factoryRaw, release);
    IWICStream* streamRaw = nullptr;
    check(SUCCEEDED(factory->CreateStream(&streamRaw)), "create in-memory WIC stream");
    Stream stream(streamRaw, release);
    check(SUCCEEDED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(png.data()), static_cast<DWORD>(png.size()))),
        "open PNG bytes without a file");
    IWICBitmapDecoder* decoderRaw = nullptr;
    check(SUCCEEDED(factory->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoderRaw)),
        "system WIC decoder accepts MCP PNG");
    Decoder decoder(decoderRaw, release);
    IWICBitmapFrameDecode* bitmapRaw = nullptr;
    check(SUCCEEDED(decoder->GetFrame(0, &bitmapRaw)), "decode PNG frame");
    Bitmap bitmap(bitmapRaw, release);
    UINT width = 0, height = 0; WICPixelFormatGUID format{};
    BYTE pixels[12]{};
    check(SUCCEEDED(bitmap->GetSize(&width, &height)) && width == 2 && height == 2 &&
        SUCCEEDED(bitmap->GetPixelFormat(&format)) && format == GUID_WICPixelFormat24bppBGR &&
        SUCCEEDED(bitmap->CopyPixels(nullptr, 6, sizeof(pixels), pixels)), "PNG dimensions and decoded BGR bytes");
    const BYTE expected[]{0,0,255, 0,255,0, 255,0,0, 255,255,255};
    check(std::equal(std::begin(pixels), std::end(pixels), std::begin(expected)), "PNG preserves RGB ordering and rows");
}
} // namespace gui_tests
