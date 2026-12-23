// App member implementations for the local stdio MCP control plane.
// Included inside App. Every HWND/model access happens here, on the UI thread.
struct McpPendingCapture {
    bool active = false;
    scanner::mcp::Json id;
    std::uint64_t key = 0, job = 0;
    std::shared_ptr<const scanner::VideoFrame> previous;
};

bool mcpMode = false, mcpClientGone = false, suppressDialogs = false;
scanner::mcp::Stdio mcpStdio;
HANDLE mcpThread = nullptr;
std::string mcpSession;
std::uint64_t mcpBatch = 0;
McpPendingCapture mcpPendingCapture;

std::string utf8Safe(const std::wstring& value) const {
    try { return scanner::utf8(value); } catch (...) { return std::string(); }
}
scanner::mcp::Json jsonString(const std::wstring& value) const {
    return scanner::mcp::Json::makeString(utf8Safe(value));
}
scanner::mcp::Json numericOrText(const std::wstring& raw) const {
    unsigned value = 0;
    const std::wstring trimmed = trim(raw);
    if (!trimmed.empty() && unsignedNumber(trimmed, 0, 4294967295u, value))
        return scanner::mcp::Json::makeInt(static_cast<long long>(value));
    return jsonString(trimmed);
}
std::string failureText(const std::string& code, const std::string& message) {
    scanner::mcp::Json payload = scanner::mcp::Json::makeObject();
    payload.set("ok", scanner::mcp::Json::makeBool(false));
    payload.set("error", scanner::mcp::Json::makeString(code));
    payload.set("message", scanner::mcp::Json::makeString(message));
    std::string text;
    scanner::mcp::serialize(payload, text);
    return text;
}
std::string successText(scanner::mcp::Json payload) {
    payload.set("ok", scanner::mcp::Json::makeBool(true));
    std::string text;
    scanner::mcp::serialize(payload, text);
    return text;
}
bool textIsFailure(const std::string& payloadText) {
    return payloadText.compare(0, 11, "{\"ok\":false") == 0;
}

std::string mcpChannelId(std::uint64_t key) const {
    return mcpSession + "-b" + std::to_string(mcpBatch) + "-" + std::to_string(key);
}
bool mcpKeyForId(const std::string& id, std::uint64_t& key) const {
    const std::string prefix = mcpSession + "-b" + std::to_string(mcpBatch) + "-";
    if (id.size() <= prefix.size() || id.compare(0, prefix.size(), prefix) != 0) return false;
    const std::string digits = id.substr(prefix.size());
    if (digits.empty() || digits.size() > 20) return false;
    std::uint64_t value = 0;
    for (const char ch : digits) {
        if (ch < '0' || ch > '9') return false;
        const std::uint64_t digit = static_cast<std::uint64_t>(ch - '0');
        if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10u) return false;
        value = value * 10u + digit;
    }
    for (const auto& row : rows) if (row.channel.key() == value) { key = value; return true; }
    return false;
}
bool mcpFindRow(const std::string& id, std::size_t& index, std::uint64_t& key) const {
    if (!mcpKeyForId(id, key)) return false;
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (rows[i].channel.key() == key) { index = i; return true; }
    return false;
}

scanner::mcp::Json mcpFilterHeights() const {
    scanner::mcp::Json list = scanner::mcp::Json::makeArray();
    const long long tiers[4] = {576, 720, 1080, 2160};
    for (int i = 0; i < 4; ++i) if (resolutionMask & (1u << i)) list.push(scanner::mcp::Json::makeInt(tiers[i]));
    return list;
}
scanner::mcp::Json mcpConfigPayload() const {
    scanner::mcp::Json payload = scanner::mcp::Json::makeObject();
    payload.set("first", jsonString(trim(text(get(First)))));
    payload.set("last", jsonString(trim(text(get(Last)))));
    const auto port = trim(text(get(Port)));
    payload.set("port", port.empty() ? scanner::mcp::Json::makeInt(0) : numericOrText(port));
    payload.set("intervalMs", numericOrText(text(get(Interval))));
    payload.set("threads", numericOrText(text(get(Threads))));
    payload.set("probeEnabled", scanner::mcp::Json::makeBool(Button_GetCheck(get(ProbeEnabled)) == BST_CHECKED));
    payload.set("probeConcurrency", numericOrText(text(get(Concurrency))));
    payload.set("probeTimeoutSeconds", numericOrText(text(get(Timeout))));
    payload.set("directory", jsonString(text(get(Directory))));
    payload.set("filename", jsonString(trim(text(get(Filename)))));
    payload.set("automaticFilename", jsonString(autoFilename));
    payload.set("prefix", jsonString(text(get(Prefix))));
    payload.set("useChannelName", scanner::mcp::Json::makeBool(Button_GetCheck(get(NamePreference)) == BST_CHECKED));
    payload.set("resolutionFilter", mcpFilterHeights());
    payload.set("selectionMode", scanner::mcp::Json::makeString(
        selectionMode == scanner::SelectionMode::All ? "all" :
        selectionMode == scanner::SelectionMode::None ? "none" :
        selectionMode == scanner::SelectionMode::Resolution ? "resolution" : "manual"));
    payload.set("engineReady", scanner::mcp::Json::makeBool(ready));
    payload.set("engineInitialized", scanner::mcp::Json::makeBool(initialized));
    payload.set("busy", scanner::mcp::Json::makeBool(statistics.busy));
    payload.set("scanning", scanner::mcp::Json::makeBool(statistics.scanning));
    payload.set("capturing", scanner::mcp::Json::makeBool(captureBusy));
    payload.set("stopped", scanner::mcp::Json::makeBool(statistics.stopped));
    payload.set("scanned", scanner::mcp::Json::makeInt(static_cast<long long>(statistics.scanned)));
    payload.set("total", scanner::mcp::Json::makeInt(static_cast<long long>(statistics.total)));
    payload.set("channelCount", scanner::mcp::Json::makeInt(static_cast<long long>(rows.size())));
    payload.set("checkedCount", scanner::mcp::Json::makeInt(static_cast<long long>(checked.size())));
    payload.set("error", jsonString(statistics.error));
    payload.set("session", scanner::mcp::Json::makeString(mcpSession));
    payload.set("batch", scanner::mcp::Json::makeInt(static_cast<long long>(mcpBatch)));
    scanner::mcp::Json list = scanner::mcp::Json::makeArray();
    const LRESULT selectedAdapter = SendMessageW(get(AdapterBox), CB_GETCURSEL, 0, 0);
    for (size_t i = 0; i < adapters.size(); ++i) {
        scanner::mcp::Json entry = scanner::mcp::Json::makeObject();
        entry.set("index", scanner::mcp::Json::makeInt(static_cast<long long>(i)));
        entry.set("name", jsonString(adapters[i].label.empty() ? scanner::fromUtf8(adapters[i].captureName) : adapters[i].label));
        entry.set("ipv4", jsonString(scanner::ipText(adapters[i].ipv4)));
        entry.set("selected", scanner::mcp::Json::makeBool(static_cast<LRESULT>(i) == selectedAdapter));
        list.push(std::move(entry));
    }
    payload.set("adapters", std::move(list));
    return payload;
}

std::string mcpGetScanConfig() {
    return successText(mcpConfigPayload());
}

std::string mcpSetScanConfig(const scanner::mcp::Json& arguments) {
    if (!arguments.isObject()) return failureText("invalid_arguments", "arguments must be an object");
    if (statistics.busy || captureBusy) return failureText("scan_busy", "wait for scan, probe or capture to finish before changing configuration");
    int adapterIndex = -1;
    std::wstring first = trim(text(get(First))), last = trim(text(get(Last)));
    std::wstring port = trim(text(get(Port))), interval = trim(text(get(Interval))), threads = trim(text(get(Threads)));
    std::wstring concurrency = trim(text(get(Concurrency))), timeout = trim(text(get(Timeout)));
    std::wstring directory = text(get(Directory)), filename = trim(text(get(Filename))), prefix = text(get(Prefix));
    bool probeEnabled = Button_GetCheck(get(ProbeEnabled)) == BST_CHECKED;
    bool useChannelName = Button_GetCheck(get(NamePreference)) == BST_CHECKED;
    bool touchedDirectory = false, touchedFilename = false, touchedPrefix = false;

    for (size_t index = 0; index < arguments.size(); ++index) {
        const std::string& key = arguments.keyAt(index);
        const auto& value = arguments.valueAt(index);
        if (value.isString() && value.text.find('\0') != std::string::npos)
            return failureText("invalid_arguments", "configuration strings cannot contain NUL");
        if (key == "adapterIndex") {
            if (!value.isNumber() || !value.integral || value.integer < 0 ||
                value.integer > 65535 || static_cast<size_t>(value.integer) >= adapters.size())
                return failureText("invalid_arguments", "adapterIndex must identify a currently listed IPv4 adapter");
            adapterIndex = static_cast<int>(value.integer);
        } else if (key == "first" || key == "last") {
            if (!value.isString()) return failureText("invalid_arguments", key + " must be a string");
            const std::wstring candidate = trim(scanner::fromUtf8(value.text));
            std::uint32_t parsed = 0;
            if (!scanner::parseIpv4(candidate, parsed)) return failureText("invalid_arguments", key + " must be a valid IPv4 address");
            if (key == "first") first = scanner::ipText(parsed); else last = scanner::ipText(parsed);
        } else if (key == "port") {
            if (!value.isNumber() || !value.integral) return failureText("invalid_arguments", "port must be an integer (0 = auto)");
            if (value.integer < 0 || value.integer > 65535) return failureText("out_of_range", "port must be 0-65535");
            port = value.integer == 0 ? std::wstring() : std::to_wstring(value.integer);
        } else if (key == "intervalMs") {
            if (!value.isNumber() || !value.integral) return failureText("invalid_arguments", "intervalMs must be an integer");
            if (value.integer < 150 || value.integer > 60000) return failureText("out_of_range", "intervalMs must be 150-60000");
            interval = std::to_wstring(value.integer);
        } else if (key == "threads") {
            if (!value.isNumber() || !value.integral) return failureText("invalid_arguments", "threads must be an integer");
            if (value.integer < 1 || value.integer > 32) return failureText("out_of_range", "threads must be 1-32");
            threads = std::to_wstring(value.integer);
        } else if (key == "probeEnabled") {
            if (!value.isBool()) return failureText("invalid_arguments", "probeEnabled must be a boolean");
            probeEnabled = value.boolean;
        } else if (key == "probeConcurrency") {
            if (!value.isNumber() || !value.integral) return failureText("invalid_arguments", "probeConcurrency must be an integer");
            if (value.integer < 1 || value.integer > 4) return failureText("out_of_range", "probeConcurrency must be 1-4");
            concurrency = std::to_wstring(value.integer);
        } else if (key == "probeTimeoutSeconds") {
            if (!value.isNumber() || !value.integral) return failureText("invalid_arguments", "probeTimeoutSeconds must be an integer");
            if (value.integer < 1 || value.integer > 30) return failureText("out_of_range", "probeTimeoutSeconds must be 1-30");
            timeout = std::to_wstring(value.integer);
        } else if (key == "directory") {
            if (!value.isString()) return failureText("invalid_arguments", "directory must be a string");
            directory = scanner::fromUtf8(value.text); touchedDirectory = true;
        } else if (key == "filename") {
            if (!value.isString()) return failureText("invalid_arguments", "filename must be a string");
            filename = trim(scanner::fromUtf8(value.text)); touchedFilename = true;
        } else if (key == "prefix") {
            if (!value.isString()) return failureText("invalid_arguments", "prefix must be a string");
            prefix = scanner::fromUtf8(value.text); touchedPrefix = true;
        } else if (key == "useChannelName") {
            if (!value.isBool()) return failureText("invalid_arguments", "useChannelName must be a boolean");
            useChannelName = value.boolean;
        } else {
            return failureText("unknown_field", "unknown configuration field: " + key);
        }
    }

    // The same rules as App::options(), validated completely before anything is written.
    std::uint32_t firstIp = 0, lastIp = 0;
    if (!scanner::parseIpv4(first, firstIp)) return failureText("invalid_arguments", "first must be a valid IPv4 address");
    if (!scanner::parseIpv4(last, lastIp)) return failureText("invalid_arguments", "last must be a valid IPv4 address");
    if ((firstIp & 0xf0000000u) != 0xe0000000u || (lastIp & 0xf0000000u) != 0xe0000000u || firstIp > lastIp)
        return failureText("invalid_arguments", "addresses must be an increasing IPv4 multicast range (224.0.0.0-239.255.255.255)");
    unsigned parsedNumber = 0;
    if (!port.empty() && !unsignedNumber(port, 1, 65535, parsedNumber))
        return failureText("invalid_arguments", "port must be 1-65535 or empty");
    if (!unsignedNumber(interval, 150, 60000, parsedNumber)) return failureText("invalid_arguments", "intervalMs must be 150-60000");
    if (!unsignedNumber(threads, 1, 32, parsedNumber)) return failureText("invalid_arguments", "threads must be 1-32");
    if (!unsignedNumber(concurrency, 1, 4, parsedNumber)) return failureText("invalid_arguments", "probeConcurrency must be 1-4");
    if (!unsignedNumber(timeout, 1, 30, parsedNumber)) return failureText("invalid_arguments", "probeTimeoutSeconds must be 1-30");
    if (touchedDirectory || touchedFilename || touchedPrefix) {
        scanner::OutputOptions candidate = outputOptions();
        if (touchedDirectory) candidate.directory = directory;
        if (touchedFilename) { candidate.filename = filename; if (candidate.filename.empty()) candidate.filename = autoFilename; }
        if (touchedPrefix) candidate.prefix = prefix;
        const std::wstring validation = scanner::validateOutput(candidate);
        if (!validation.empty()) return failureText("invalid_arguments", utf8Safe(validation));
    }

    suppressDialogs = true;
    if (adapterIndex >= 0) SendMessageW(get(AdapterBox), CB_SETCURSEL, adapterIndex, 0);
    if (text(get(First)) != first) SetWindowTextW(get(First), first.c_str());
    if (text(get(Last)) != last) SetWindowTextW(get(Last), last.c_str());
    if (text(get(Port)) != port) SetWindowTextW(get(Port), port.c_str());
    if (text(get(Interval)) != interval) SetWindowTextW(get(Interval), interval.c_str());
    if (text(get(Threads)) != threads) SetWindowTextW(get(Threads), threads.c_str());
    if (text(get(Concurrency)) != concurrency) SetWindowTextW(get(Concurrency), concurrency.c_str());
    if (text(get(Timeout)) != timeout) SetWindowTextW(get(Timeout), timeout.c_str());
    if (text(get(Directory)) != directory) SetWindowTextW(get(Directory), directory.c_str());
    if (text(get(Filename)) != filename) SetWindowTextW(get(Filename), filename.c_str());
    if (text(get(Prefix)) != prefix) SetWindowTextW(get(Prefix), prefix.c_str());
    Button_SetCheck(get(ProbeEnabled), probeEnabled ? BST_CHECKED : BST_UNCHECKED);
    Button_SetCheck(get(NamePreference), useChannelName ? BST_CHECKED : BST_UNCHECKED);
    outputDirty = true;
    updateEstimate(); updateOutput(); updateEnabled();
    suppressDialogs = false;
    return successText(mcpConfigPayload());
}

std::string mcpStartScan(const scanner::mcp::Json& arguments) {
    bool replaceExisting = false;
    if (arguments.isObject()) {
        for (size_t index = 0; index < arguments.size(); ++index) {
            const std::string& key = arguments.keyAt(index);
            const auto& value = arguments.valueAt(index);
            if (key != "replaceExisting") return failureText("unknown_field", "unknown argument: " + key);
            if (!value.isBool()) return failureText("invalid_arguments", "replaceExisting must be a boolean");
            replaceExisting = value.boolean;
        }
    } else if (!arguments.isNull()) return failureText("invalid_arguments", "arguments must be an object");
    if (statistics.busy || captureBusy || closing) return failureText("scan_busy", "a scan, probe or capture is already running");
    if (!rows.empty() && !replaceExisting)
        return failureText("confirmation_required", "existing results would be replaced; pass replaceExisting=true to confirm");
    std::wstring error;
    suppressDialogs = true;
    const bool started = start(true, error);
    suppressDialogs = false;
    if (!started) return failureText("start_failed", error.empty() ? std::string("scan could not start") : utf8Safe(error));
    scanner::mcp::Json payload = scanner::mcp::Json::makeObject();
    payload.set("started", scanner::mcp::Json::makeBool(true));
    payload.set("batch", scanner::mcp::Json::makeInt(static_cast<long long>(mcpBatch)));
    payload.set("total", scanner::mcp::Json::makeInt(static_cast<long long>(statistics.total)));
    return successText(std::move(payload));
}

std::string mcpCancelScan() {
    if (!statistics.busy && !captureBusy) return failureText("not_running", "no scan, probe or capture is running");
    requestStop();
    scanner::mcp::Json payload = scanner::mcp::Json::makeObject();
    payload.set("cancelled", scanner::mcp::Json::makeBool(true));
    payload.set("channelCount", scanner::mcp::Json::makeInt(static_cast<long long>(rows.size())));
    return successText(std::move(payload));
}

std::string mcpGetChannels(const scanner::mcp::Json& arguments) {
    long long limit = 50, offset = 0;
    if (arguments.isObject()) {
        for (size_t index = 0; index < arguments.size(); ++index) {
            const std::string& key = arguments.keyAt(index);
            const auto& value = arguments.valueAt(index);
            if (key == "limit") {
                if (!value.isNumber() || !value.integral) return failureText("invalid_arguments", "limit must be an integer");
                if (value.integer < 1 || value.integer > 500) return failureText("out_of_range", "limit must be 1-500");
                limit = value.integer;
            } else if (key == "offset") {
                if (!value.isNumber() || !value.integral) return failureText("invalid_arguments", "offset must be an integer");
                if (value.integer < 0 || value.integer > 1000000) return failureText("out_of_range", "offset must be 0-1000000");
                offset = value.integer;
            } else {
                return failureText("unknown_field", "unknown argument: " + key);
            }
        }
    } else if (!arguments.isNull()) return failureText("invalid_arguments", "arguments must be an object");

    scanner::mcp::Json payload = scanner::mcp::Json::makeObject();
    payload.set("total", scanner::mcp::Json::makeInt(static_cast<long long>(rows.size())));
    payload.set("offset", scanner::mcp::Json::makeInt(offset));
    payload.set("limit", scanner::mcp::Json::makeInt(limit));
    payload.set("session", scanner::mcp::Json::makeString(mcpSession));
    payload.set("batch", scanner::mcp::Json::makeInt(static_cast<long long>(mcpBatch)));
    payload.set("resolutionFilter", mcpFilterHeights());
    payload.set("busy", scanner::mcp::Json::makeBool(statistics.busy));
    scanner::mcp::Json channels = scanner::mcp::Json::makeArray();
    const long long total = static_cast<long long>(rows.size());
    const size_t begin = static_cast<size_t>(std::min<long long>(offset, total));
    const size_t end = static_cast<size_t>(std::min<long long>(total, offset + limit));
    for (size_t i = begin; i < end; ++i) {
        const auto& row = rows[i];
        const auto& channel = row.channel;
        scanner::mcp::Json entry = scanner::mcp::Json::makeObject();
        entry.set("id", scanner::mcp::Json::makeString(mcpChannelId(channel.key())));
        entry.set("index", scanner::mcp::Json::makeInt(static_cast<long long>(i)));
        entry.set("name", jsonString(scanner::channelName(channel)));
        entry.set("mediaName", jsonString(channel.media.name));
        entry.set("manualName", jsonString(channel.userName));
        entry.set("address", jsonString(std::wstring(channel.transport == scanner::Transport::Rtp ? L"rtp://" : L"udp://") + scanner::address(channel)));
        entry.set("multicast", jsonString(scanner::address(channel)));
        entry.set("transport", scanner::mcp::Json::makeString(channel.transport == scanner::Transport::Rtp ? "rtp" : "udp"));
        entry.set("checked", scanner::mcp::Json::makeBool(checked.count(channel.key()) != 0));
        entry.set("state", scanner::mcp::Json::makeString(
            channel.state == scanner::ProbeState::Complete ? "complete" :
            channel.state == scanner::ProbeState::Partial ? "partial" :
            channel.state == scanner::ProbeState::TimedOut ? "timed_out" :
            channel.state == scanner::ProbeState::Cancelled ? "cancelled" :
            channel.state == scanner::ProbeState::Failed ? "failed" :
            channel.state == scanner::ProbeState::Active ? "active" :
            channel.state == scanner::ProbeState::Waiting ? "waiting" : "unprobed"));
        entry.set("probeState", jsonString(scanner::stateText(channel.state)));
        scanner::mcp::Json media = scanner::mcp::Json::makeObject();
        media.set("name", jsonString(channel.media.name));
        media.set("provider", jsonString(channel.media.provider));
        media.set("video", jsonString(channel.media.video));
        media.set("resolution", jsonString(channel.media.resolution));
        media.set("fps", jsonString(channel.media.fps));
        media.set("audio", jsonString(channel.media.audio));
        media.set("bitrate", jsonString(channel.media.bitrate));
        media.set("serviceId", jsonString(channel.media.serviceId));
        media.set("note", jsonString(channel.note));
        entry.set("media", std::move(media));
        entry.set("resolutionFilterMatched", scanner::mcp::Json::makeBool(
            resolutionMask != 0 && scanner::resolutionMatches(channel, resolutionMask)));
        channels.push(std::move(entry));
    }
    payload.set("channels", std::move(channels));
    payload.set("hasMore", scanner::mcp::Json::makeBool(end < rows.size()));
    return successText(std::move(payload));
}

std::string mcpSetResolutionFilter(const scanner::mcp::Json& arguments) {
    if (!arguments.isObject()) return failureText("invalid_arguments", "arguments must be an object");
    for (size_t index = 0; index < arguments.size(); ++index)
        if (arguments.keyAt(index) != "heights") return failureText("unknown_field", "unknown argument: " + arguments.keyAt(index));
    const auto* heights = arguments.find("heights");
    if (!heights) return failureText("invalid_arguments", "heights is required");
    if (!heights->isArray()) return failureText("invalid_arguments", "heights must be an array");
    unsigned mask = 0;
    for (const auto& item : heights->items) {
        if (!item.isNumber() || !item.integral) return failureText("invalid_arguments", "heights entries must be integers");
        if (item.integer == 576) mask |= 1u;
        else if (item.integer == 720) mask |= 2u;
        else if (item.integer == 1080) mask |= 4u;
        else if (item.integer == 2160) mask |= 8u;
        else return failureText("out_of_range", "heights may only contain 576, 720, 1080 or 2160");
    }
    setResolution(mask);
    scanner::mcp::Json payload = scanner::mcp::Json::makeObject();
    payload.set("resolutionFilter", mcpFilterHeights());
    payload.set("mask", scanner::mcp::Json::makeInt(static_cast<long long>(resolutionMask)));
    payload.set("checkedCount", scanner::mcp::Json::makeInt(static_cast<long long>(checked.size())));
    payload.set("channelCount", scanner::mcp::Json::makeInt(static_cast<long long>(rows.size())));
    return successText(std::move(payload));
}

std::string mcpRenameChannel(const scanner::mcp::Json& arguments) {
    if (!arguments.isObject()) return failureText("invalid_arguments", "arguments must be an object");
    for (size_t index = 0; index < arguments.size(); ++index) {
        const std::string& key = arguments.keyAt(index);
        if (key != "id" && key != "name" && key != "expectedName" && key != "confirmed")
            return failureText("unknown_field", "unknown argument: " + key);
    }
    const auto* id = arguments.find("id");
    const auto* name = arguments.find("name");
    const auto* expected = arguments.find("expectedName");
    if (!id || !id->isString() || id->text.empty()) return failureText("invalid_arguments", "id must be a non-empty string");
    if (!name || !name->isString()) return failureText("invalid_arguments", "name must be a string");
    if (!expected || !expected->isString()) return failureText("invalid_arguments", "expectedName must be a string");
    const auto* confirmed = arguments.find("confirmed");
    if (!confirmed || !confirmed->isBool() || !confirmed->boolean)
        return failureText("confirmation_required", "the user must confirm the new name before setting confirmed=true");
    std::size_t index = 0; std::uint64_t key = 0;
    if (!mcpFindRow(id->text, index, key)) return failureText("unknown_channel", "no discovered channel matches that id");
    if (editingKey == key) return failureText("edit_in_progress", "finish editing this channel in the GUI first");
    auto& row = rows[index];
    const std::wstring current = scanner::channelName(row.channel);
    if (expected->text != utf8Safe(current))
        return failureText("name_mismatch", "expectedName does not match the current channel name");
    const std::wstring cleaned = scanner::manualName(scanner::fromUtf8(name->text));
    if (cleaned.empty()) return failureText("invalid_arguments", "name is empty after trimming");
    if (cleaned.size() > 512) return failureText("out_of_range", "name must be at most 512 characters");
    manualNames[key] = cleaned;
    row.channel.userName = cleaned;
    row.cells[0] = cleaned;
    ListView_SetItemText(get(Results), static_cast<int>(index), 0, row.cells[0].data());
    outputDirty = true;
    updateInspector(); updateOutput();
    scanner::mcp::Json payload = scanner::mcp::Json::makeObject();
    payload.set("id", scanner::mcp::Json::makeString(id->text));
    payload.set("name", jsonString(cleaned));
    payload.set("previousName", jsonString(current));
    return successText(std::move(payload));
}

// Returns an empty string when the capture was started and the reply is deferred.
std::string mcpCaptureChannel(const scanner::mcp::Json& arguments) {
    if (!arguments.isObject()) return failureText("invalid_arguments", "arguments must be an object");
    unsigned timeoutSeconds = 0; // Use the existing probe timeout unless overridden.
    for (size_t entry = 0; entry < arguments.size(); ++entry) {
        const std::string& name = arguments.keyAt(entry);
        const auto& value = arguments.valueAt(entry);
        if (name == "timeoutSeconds") {
            if (!value.isNumber() || !value.integral)
                return failureText("invalid_arguments", "timeoutSeconds must be an integer");
            if (value.integer < 1 || value.integer > 30)
                return failureText("out_of_range", "timeoutSeconds must be 1-30");
            timeoutSeconds = static_cast<unsigned>(value.integer);
        } else if (name != "id") {
            return failureText("unknown_field", "unknown argument: " + name);
        }
    }
    const auto* id = arguments.find("id");
    if (!id || !id->isString() || id->text.empty()) return failureText("invalid_arguments", "id is required");
    std::size_t index = 0; std::uint64_t key = 0;
    if (!mcpFindRow(id->text, index, key)) return failureText("unknown_channel", "no discovered channel matches that id");
    if (mcpPendingCapture.active || captureBusy) return failureText("capture_busy", "a capture is already running");
    if (statistics.busy) return failureText("scan_busy", "a scan or probe is running; wait for it to finish");
    if (!ready) return failureText("engine_unavailable", "capture engine is not ready (missing Npcap or no adapter)");
    ListView_SetItemState(get(Results), -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemState(get(Results), static_cast<int>(index), LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    const auto previous = frames.count(key) ? frames[key] : std::shared_ptr<const scanner::VideoFrame>();
    std::wstring error;
    suppressDialogs = true;
    const bool started = startCaptureFor(error, timeoutSeconds);
    suppressDialogs = false;
    if (!started) return failureText("capture_failed", error.empty() ? std::string("capture could not start") : utf8Safe(error));
    mcpPendingCapture.active = true;
    mcpPendingCapture.key = key;
    mcpPendingCapture.job = captureJob;
    mcpPendingCapture.previous = previous;
    return std::string();
}

std::string mcpCaptureResponse(const scanner::mcp::Json& id, bool ok, std::uint64_t key, const std::wstring& note) {
    if (!ok) {
        scanner::mcp::Json content = scanner::mcp::Json::makeObject();
        content.set("type", scanner::mcp::Json::makeString("text"));
        content.set("text", scanner::mcp::Json::makeString(
            failureText("capture_failed", note.empty() ? std::string("frame capture failed") : utf8Safe(note))));
        scanner::mcp::Json list = scanner::mcp::Json::makeArray();
        list.push(std::move(content));
        scanner::mcp::Json result = scanner::mcp::Json::makeObject();
        result.set("content", std::move(list));
        result.set("isError", scanner::mcp::Json::makeBool(true));
        return scanner::mcp::resultResponse(id, std::move(result));
    }
    const auto found = frames.find(key);
    if (found == frames.end() || !found->second || found->second->bgra.empty()) {
        scanner::mcp::Json content = scanner::mcp::Json::makeObject();
        content.set("type", scanner::mcp::Json::makeString("text"));
        content.set("text", scanner::mcp::Json::makeString(failureText("capture_failed", "no frame was produced")));
        scanner::mcp::Json list = scanner::mcp::Json::makeArray();
        list.push(std::move(content));
        scanner::mcp::Json result = scanner::mcp::Json::makeObject();
        result.set("content", std::move(list));
        result.set("isError", scanner::mcp::Json::makeBool(true));
        return scanner::mcp::resultResponse(id, std::move(result));
    }
    const auto& frame = *found->second;
    std::string png, error;
    if (!scanner::mcp::encodePng(frame, png, error)) {
        scanner::mcp::Json content = scanner::mcp::Json::makeObject();
        content.set("type", scanner::mcp::Json::makeString("text"));
        content.set("text", scanner::mcp::Json::makeString(failureText("encode_failed", error)));
        scanner::mcp::Json list = scanner::mcp::Json::makeArray();
        list.push(std::move(content));
        scanner::mcp::Json result = scanner::mcp::Json::makeObject();
        result.set("content", std::move(list));
        result.set("isError", scanner::mcp::Json::makeBool(true));
        return scanner::mcp::resultResponse(id, std::move(result));
    }
    scanner::mcp::Json image = scanner::mcp::Json::makeObject();
    image.set("type", scanner::mcp::Json::makeString("image"));
    image.set("data", scanner::mcp::Json::makeString(scanner::mcp::base64Encode(png)));
    image.set("mimeType", scanner::mcp::Json::makeString("image/png"));
    scanner::mcp::Json payload = scanner::mcp::Json::makeObject();
    payload.set("ok", scanner::mcp::Json::makeBool(true));
    payload.set("width", scanner::mcp::Json::makeInt(frame.width));
    payload.set("height", scanner::mcp::Json::makeInt(frame.height));
    payload.set("mimeType", scanner::mcp::Json::makeString("image/png"));
    payload.set("bytes", scanner::mcp::Json::makeInt(static_cast<long long>(png.size())));
    payload.set("note", jsonString(note));
    std::string summaryText;
    scanner::mcp::serialize(payload, summaryText);
    scanner::mcp::Json summary = scanner::mcp::Json::makeObject();
    summary.set("type", scanner::mcp::Json::makeString("text"));
    summary.set("text", scanner::mcp::Json::makeString(summaryText));
    scanner::mcp::Json list = scanner::mcp::Json::makeArray();
    list.push(std::move(image));
    list.push(std::move(summary));
    scanner::mcp::Json result = scanner::mcp::Json::makeObject();
    result.set("content", std::move(list));
    result.set("isError", scanner::mcp::Json::makeBool(false));
    return scanner::mcp::resultResponse(id, std::move(result));
}

void mcpCheckPendingCapture() {
    if (!mcpPendingCapture.active) return;
    if (captureBusy) return;
    const auto id = mcpPendingCapture.id;
    const auto key = mcpPendingCapture.key;
    const auto previous = mcpPendingCapture.previous;
    const auto note = captureNotes.count(key) ? captureNotes[key] : std::wstring();
    const auto found = frames.find(key);
    const bool fresh = completedCaptureJob == mcpPendingCapture.job && found != frames.end() && found->second && found->second != previous;
    mcpPendingCapture = McpPendingCapture{};
    if (!id.isNull()) mcpStdio.submit(mcpCaptureResponse(id, fresh, key, note));
}

void mcpHandleJob(scanner::mcp::Job* job) {
    job->response.clear();
    scanner::mcp::Json request;
    std::string error;
    if (!scanner::mcp::parseJson(job->line, request, error)) {
        job->response = scanner::mcp::errorResponse(nullptr, -32700, "parse error");
        return;
    }
    if (!request.isObject()) {
        job->response = scanner::mcp::errorResponse(nullptr, -32600, "invalid request");
        return;
    }
    const auto* version = request.find("jsonrpc");
    const auto* id = request.find("id");
    if (id && (!id->isString() && (!id->isNumber() || !id->integral))) {
        job->response = scanner::mcp::errorResponse(nullptr, -32600, "request id must be a string or integer");
        return;
    }
    if (!version || !version->isString() || version->text != "2.0") {
        job->response = scanner::mcp::errorResponse(id, -32600, "invalid request");
        return;
    }
    const auto* method = request.find("method");
    if (!method || !method->isString()) {
        job->response = scanner::mcp::errorResponse(id, -32600, "invalid request");
        return;
    }
    const scanner::mcp::Json* parameters = request.find("params");
    const bool notification = id == nullptr;
    const std::string name = method->text;
    auto respond = [&](scanner::mcp::Json result) { if (!notification) job->response = scanner::mcp::resultResponse(*id, std::move(result)); };
    auto fail = [&](int code, const std::string& message) { if (!notification) job->response = scanner::mcp::errorResponse(id, code, message); };

    if (name == "initialize") {
        std::string negotiated = "2025-06-18";
        if (parameters && parameters->isObject()) {
            if (const auto* requested = parameters->find("protocolVersion"); requested && requested->isString()) {
                for (const char* supported : {"2024-11-05", "2025-03-26", "2025-06-18", "2025-11-25"})
                    if (requested->text == supported) { negotiated = supported; break; }
            }
        }
        scanner::mcp::Json result = scanner::mcp::Json::makeObject();
        result.set("protocolVersion", scanner::mcp::Json::makeString(negotiated));
        scanner::mcp::Json capabilities = scanner::mcp::Json::makeObject();
        scanner::mcp::Json tools = scanner::mcp::Json::makeObject();
        tools.set("listChanged", scanner::mcp::Json::makeBool(false));
        capabilities.set("tools", std::move(tools));
        result.set("capabilities", std::move(capabilities));
        scanner::mcp::Json info = scanner::mcp::Json::makeObject();
        info.set("name", scanner::mcp::Json::makeString("iptvscanner-native-gui"));
        info.set("version", scanner::mcp::Json::makeString(IPTV_VERSION_STRING));
        result.set("serverInfo", std::move(info));
        result.set("instructions", scanner::mcp::Json::makeString(
            "Local stdio control plane for the IPTV Scanner Win32 GUI. Tools act on the visible window; captures return images, renames are explicit writes."));
        respond(std::move(result));
        return;
    }
    if (name.rfind("notifications/", 0) == 0) return;
    if (name == "ping") { respond(scanner::mcp::Json::makeObject()); return; }
    if (name == "tools/list") {
        scanner::mcp::Json result = scanner::mcp::Json::makeObject();
        result.set("tools", scanner::mcp::toolDefinitions());
        respond(std::move(result));
        return;
    }
    if (name == "tools/call") {
        if (!parameters || !parameters->isObject()) { fail(-32602, "params must be an object"); return; }
        const auto* toolName = parameters->find("name");
        if (!toolName || !toolName->isString()) { fail(-32602, "params.name must be a string"); return; }
        const auto* argumentsPtr = parameters->find("arguments");
        const scanner::mcp::Json emptyArguments = scanner::mcp::Json::makeObject();
        const scanner::mcp::Json& arguments = argumentsPtr ? *argumentsPtr : emptyArguments;
        const std::string tool = toolName->text;
        auto textResult = [&](const std::string& payloadText) {
            scanner::mcp::Json content = scanner::mcp::Json::makeObject();
            content.set("type", scanner::mcp::Json::makeString("text"));
            content.set("text", scanner::mcp::Json::makeString(payloadText));
            scanner::mcp::Json list = scanner::mcp::Json::makeArray();
            list.push(std::move(content));
            scanner::mcp::Json result = scanner::mcp::Json::makeObject();
            result.set("content", std::move(list));
            result.set("isError", scanner::mcp::Json::makeBool(textIsFailure(payloadText)));
            respond(std::move(result));
        };
        if (notification) return;
        if (!arguments.isObject()) { fail(-32602, "arguments must be an object"); return; }
        if (closing || modalDepth) { textResult(failureText("window_busy", "close the GUI dialog or wait for the current operation")); return; }
        if ((tool == "get_scan_config" || tool == "cancel_scan") && arguments.size()) {
            fail(-32602, "this tool takes no arguments"); return;
        }
        if (tool == "get_scan_config") { textResult(mcpGetScanConfig()); return; }
        if (tool == "set_scan_config") { textResult(mcpSetScanConfig(arguments)); return; }
        if (tool == "start_scan") { textResult(mcpStartScan(arguments)); return; }
        if (tool == "cancel_scan") { textResult(mcpCancelScan()); return; }
        if (tool == "get_channels") { textResult(mcpGetChannels(arguments)); return; }
        if (tool == "set_resolution_filter") { textResult(mcpSetResolutionFilter(arguments)); return; }
        if (tool == "rename_channel") { textResult(mcpRenameChannel(arguments)); return; }
        if (tool == "capture_channel") {
            const std::string outcome = mcpCaptureChannel(arguments);
            if (!outcome.empty()) { textResult(outcome); return; }
            if (mcpPendingCapture.active && id) mcpPendingCapture.id = *id; // deferred reply carries this request id
            return;
        }
        fail(-32602, "unknown tool: " + tool);
        return;
    }
    fail(-32601, "method not found: " + name);
}

void mcpDispatch() {
    scanner::mcp::Job job;
    if (!mcpStdio.take(job)) return;
    try { mcpHandleJob(&job); }
    catch (...) {
        suppressDialogs = false;
        syncing = false;
        refreshingOutput = false;
        job.response = scanner::mcp::errorResponse(nullptr, -32603, "GUI operation failed");
    }
    mcpStdio.complete(std::move(job.response));
}
bool mcpStartService() {
    if (!mcpStdio.open(window)) return false;
    mcpSession = "s" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64());
    mcpThread = CreateThread(nullptr, 0, scanner::mcp::Stdio::run, &mcpStdio, 0, nullptr);
    return mcpThread != nullptr;
}
void mcpOnClientGone() {
    if (!mcpThread || !mcpStdio.stopping) return;
    mcpClientGone = true;
    mcpPendingCapture = McpPendingCapture{};
    if (rows.empty() && !statistics.busy && !captureBusy && !closing)
        PostMessageW(window, WM_CLOSE, 0, 0);
}
void mcpShutdown() noexcept {
    mcpStdio.stopping = true;
    if (!mcpThread) return;
    // Cancellation can race with the worker entering a blocking WriteFile.
    do { CancelSynchronousIo(mcpThread); }
    while (WaitForSingleObject(mcpThread, 10) == WAIT_TIMEOUT);
    CloseHandle(mcpThread);
    mcpThread = nullptr;
}
