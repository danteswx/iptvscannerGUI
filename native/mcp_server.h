// Local stdio transport. The worker owns all pipe I/O; posted UI messages
// carry no pointers. At most one input frame and a bounded output queue are held.
#pragma once
#include <windows.h>
#include <atomic>
#include <algorithm>
#include <deque>
#include <mutex>
#include <string>
#include "mcp_json.h"

namespace scanner {
namespace mcp {

constexpr UINT RequestMessage = WM_APP + 10;
constexpr UINT EofMessage = WM_APP + 11;
struct Job { std::string line, response; };

struct Stdio {
    HANDLE input = nullptr, output = nullptr;
    std::atomic<bool> stopping{false};
    HWND window = nullptr;

    bool open(HWND target) {
        input = GetStdHandle(STD_INPUT_HANDLE);
        output = GetStdHandle(STD_OUTPUT_HANDLE);
        window = target;
        return GetFileType(input) == FILE_TYPE_PIPE && GetFileType(output) == FILE_TYPE_PIPE;
    }
    bool take(Job& job) {
        std::lock_guard<std::mutex> lock(mutex);
        if (stopping || !requestReady || requestTaken) return false;
        job.line = std::move(request);
        requestTaken = true;
        return true;
    }
    void complete(std::string response) {
        submit(std::move(response));
        std::lock_guard<std::mutex> lock(mutex);
        requestTaken = requestReady = false;
    }
    void submit(std::string response) {
        if (response.empty() || stopping) return;
        response.push_back('\n');
        std::lock_guard<std::mutex> lock(mutex);
        constexpr size_t budget = 8u << 20;
        if (responses.size() >= 32 || response.size() > budget - responseBytes) {
            stopping = true;
            return;
        }
        responses.push_back(std::move(response));
        responseBytes += responses.back().size();
    }
    static DWORD WINAPI run(LPVOID context) noexcept {
        auto* io = static_cast<Stdio*>(context);
        try { io->pump(); } catch (...) { /* disconnect on transport failure */ }
        io->stopping = true;
        // Closing the inherited endpoints signals EOF even if the GUI stays open.
        CloseHandle(io->input);
        if (io->output != io->input) CloseHandle(io->output);
        PostMessageW(io->window, EofMessage, 0, 0);
        return 0;
    }

private:
    std::mutex mutex;
    bool requestReady = false, requestTaken = false;
    std::string request;
    std::deque<std::string> responses;
    size_t responseBytes = 0;

    bool send(const std::string& payload) const {
        size_t offset = 0;
        while (!stopping && offset < payload.size()) {
            DWORD written = 0;
            const auto count = static_cast<DWORD>(payload.size() - offset);
            if (!WriteFile(output, payload.data() + offset, count, &written, nullptr) || !written) return false;
            offset += written;
        }
        return offset == payload.size();
    }
    void pump() {
        std::string buffer;
        while (!stopping) {
            std::string response;
            bool pending = false;
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (!responses.empty()) {
                    response = std::move(responses.front());
                    responses.pop_front();
                    responseBytes -= response.size();
                }
                pending = requestReady;
            }
            if (!response.empty()) { if (!send(response)) return; continue; }
            if (pending) { Sleep(5); continue; }
            const size_t newline = buffer.find('\n');
            constexpr size_t maxLine = 64u << 10;
            if (newline != std::string::npos) {
                if (newline > maxLine) return;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    request.assign(buffer, 0, newline);
                    if (!request.empty() && request.back() == '\r') request.pop_back();
                    requestReady = true;
                }
                buffer.erase(0, newline + 1);
                if (!PostMessageW(window, RequestMessage, 0, 0)) return;
                continue;
            }
            if (buffer.size() > maxLine) return;
            DWORD available = 0;
            if (!PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr)) return;
            if (!available) { Sleep(5); continue; }
            char chunk[4096];
            DWORD read = 0;
            if (!ReadFile(input, chunk, std::min(available, static_cast<DWORD>(sizeof(chunk))), &read, nullptr) || !read) return;
            buffer.append(chunk, read);
        }
    }
};

inline std::string errorResponse(const Json* id, int code, const std::string& message) {
    Json response = Json::makeObject();
    response.set("jsonrpc", Json::makeString("2.0"));
    response.set("id", id ? *id : Json::null());
    Json error = Json::makeObject();
    error.set("code", Json::makeInt(code));
    error.set("message", Json::makeString(message));
    response.set("error", std::move(error));
    std::string out;
    serialize(response, out);
    return out;
}

inline std::string resultResponse(const Json& id, Json result) {
    Json response = Json::makeObject();
    response.set("jsonrpc", Json::makeString("2.0"));
    response.set("id", id);
    response.set("result", std::move(result));
    std::string out;
    serialize(response, out);
    return out;
}

inline Json stringProperty() { Json j = Json::makeObject(); j.set("type", Json::makeString("string")); return j; }
inline Json integerProperty(long long minimum, long long maximum) {
    Json j = Json::makeObject();
    j.set("type", Json::makeString("integer"));
    j.set("minimum", Json::makeInt(minimum));
    j.set("maximum", Json::makeInt(maximum));
    return j;
}
inline Json boolProperty() { Json j = Json::makeObject(); j.set("type", Json::makeString("boolean")); return j; }

inline Json toolDefinition(const char* name, const char* description, Json properties, Json required) {
    Json tool = Json::makeObject();
    tool.set("name", Json::makeString(name));
    tool.set("description", Json::makeString(description));
    Json schema = Json::makeObject();
    schema.set("type", Json::makeString("object"));
    schema.set("properties", std::move(properties));
    if (!required.items.empty()) schema.set("required", std::move(required));
    schema.set("additionalProperties", Json::makeBool(false));
    tool.set("inputSchema", std::move(schema));
    return tool;
}

inline Json toolDefinitions() {
    Json tools = Json::makeArray();
    {
        Json properties = Json::makeObject();
        tools.push(toolDefinition("get_scan_config",
            "Read the current GUI scan/output configuration, adapter state and scan status. Never starts a scan.",
            std::move(properties), Json::makeArray()));
    }
    {
        Json properties = Json::makeObject();
        properties.set("adapterIndex", integerProperty(0, 65535));
        properties.set("first", stringProperty());
        properties.set("last", stringProperty());
        properties.set("port", integerProperty(0, 65535));
        properties.set("intervalMs", integerProperty(150, 60000));
        properties.set("threads", integerProperty(1, 32));
        properties.set("probeEnabled", boolProperty());
        properties.set("probeConcurrency", integerProperty(1, 4));
        properties.set("probeTimeoutSeconds", integerProperty(1, 30));
        properties.set("directory", stringProperty());
        properties.set("filename", stringProperty());
        properties.set("prefix", stringProperty());
        properties.set("useChannelName", boolProperty());
        tools.push(toolDefinition("set_scan_config",
            "Patch scan/output fields atomically using the GUI validation rules and return the normalized configuration. Does not start a scan.",
            std::move(properties), Json::makeArray()));
    }
    {
        Json properties = Json::makeObject();
        properties.set("replaceExisting", boolProperty());
        Json required = Json::makeArray();
        tools.push(toolDefinition("start_scan",
            "Start the real multicast scan with the current configuration via the existing engine. Requires replaceExisting=true when results already exist.",
            std::move(properties), std::move(required)));
    }
    {
        Json properties = Json::makeObject();
        tools.push(toolDefinition("cancel_scan",
            "Cancel the running scan, detail probes and manual capture; already discovered channels are kept.",
            std::move(properties), Json::makeArray()));
    }
    {
        Json properties = Json::makeObject();
        properties.set("limit", integerProperty(1, 500));
        properties.set("offset", integerProperty(0, 1000000));
        tools.push(toolDefinition("get_channels",
            "Return a page of discovered channels with stable batch ids, full names, addresses, media details, checked and filter state.",
            std::move(properties), Json::makeArray()));
    }
    {
        Json properties = Json::makeObject();
        Json heights = Json::makeObject();
        heights.set("type", Json::makeString("array"));
        Json item = Json::makeObject();
        item.set("type", Json::makeString("integer"));
        item.set("enum", Json::makeArray());
        Json values = Json::makeArray();
        for (const long long height : {576, 720, 1080, 2160}) values.push(Json::makeInt(height));
        item.set("enum", std::move(values));
        heights.set("items", std::move(item));
        properties.set("heights", std::move(heights));
        Json required = Json::makeArray();
        required.push(Json::makeString("heights"));
        tools.push(toolDefinition("set_resolution_filter",
            "Apply the immediate union resolution filter (576/720/1080/2160 height tiers) using the GUI selection rules.",
            std::move(properties), std::move(required)));
    }
    {
        Json properties = Json::makeObject();
        properties.set("id", stringProperty());
        properties.set("timeoutSeconds", integerProperty(1, 30));
        Json required = Json::makeArray();
        required.push(Json::makeString("id"));
        tools.push(toolDefinition("capture_channel",
            "Run the existing single-channel manual capture and return the decoded frame as MCP image content. Never writes an image file.",
            std::move(properties), std::move(required)));
    }
    {
        Json properties = Json::makeObject();
        properties.set("id", stringProperty());
        properties.set("name", stringProperty());
        properties.set("expectedName", stringProperty());
        properties.set("confirmed", boolProperty());
        Json required = Json::makeArray();
        required.push(Json::makeString("id"));
        required.push(Json::makeString("name"));
        required.push(Json::makeString("expectedName"));
        required.push(Json::makeString("confirmed"));
        tools.push(toolDefinition("rename_channel",
            "Rename one channel only after the user confirms the proposed name. Pass confirmed=true and its exact current name as expectedName.",
            std::move(properties), std::move(required)));
    }
    return tools;
}

} // namespace mcp
} // namespace scanner
