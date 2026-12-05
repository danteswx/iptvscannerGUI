#define NOMINMAX
#include <windows.h>
#include "../native/core.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace scanner;
static unsigned checks = 0;
static void check(bool ok, const char* message) { ++checks; if (!ok) throw std::runtime_error(message); }
int wmain(int argc, wchar_t** argv) {
    try {
        check(argc == 2, "scratch directory argument required");
        std::uint32_t ip = 0;
        check(parseIpv4(L" 239.49.0.255 ", ip) && ip == 0xef3100ff, "IPv4 parse");
        check(ipText(ip) == L"239.49.0.255", "IPv4 format");
        for (const auto* bad : {L"",L"1.2.3",L"1.2.3.4.5",L"256.2.3.4",L"1.-2.3.4",L"1.2.3.a",L"123456789.2.3.4"})
            check(!parseIpv4(bad, ip), "bad IPv4 accepted");
        ScanOptions scan; scan.adapter = {"offline", L"Offline", 0xc0000201};
        check(validateScan(scan).empty(), "default scan");
        scan.last = scan.first - 1; check(!validateScan(scan).empty(), "reversed range"); scan.last = 0xef3100ff;
        for (unsigned threads : {0u, 33u}) { scan.threads = threads; check(!validateScan(scan).empty(), "threads bounds"); } scan.threads = 4;
        for (unsigned delay : {0u,149u,60001u}) { scan.intervalMs=delay; check(!validateScan(scan).empty(), "interval bounds"); } scan.intervalMs=3000;
        scan.port=65536; check(!validateScan(scan).empty(), "port bounds"); scan.port=0;
        scan.probeConcurrency=5; check(!validateScan(scan).empty(), "probe workers bounds"); scan.probeConcurrency=2;
        scan.probeTimeoutSeconds=31; check(!validateScan(scan).empty(), "probe timeout bounds"); scan.probeTimeoutSeconds=8;
        OutputOptions out; out.filename=L"fixture";
        check(validateOutput(out).empty(), "default output");
        check(std::filesystem::path(outputPath(out)).filename() == L"fixture.m3u", "extension");
        check(std::filesystem::path(outputPath(out)).parent_path() == std::filesystem::path(executableDirectory()), "exe-relative output");
        for (const auto* bad : {L"CON",L"nul.m3u",L"COM1",L"Lpt9.txt",L"a/b",L"a\\b",L"a:b",L"a?b",L"a.",L"a\nb"}) {
            out.filename=bad; check(!validateOutput(out).empty(), "bad filename accepted");
        }
        out.filename=L"频道.m3u";
        for (const auto* bad : {L"ftp://example.com",L"http://",L"http://x/?a=b",L"http://u:p@x",L"http://x/#z",L"http://x/\nevil"}) {
            out.prefix=bad; check(!validateOutput(out).empty(), "bad prefix accepted");
        }
        out.prefix=L"http://192.168.10.1:5140///";
        Channel rtp; rtp.group=0xef310001; rtp.port=8000; rtp.media.name=L"CCTV\r\n一套"; rtp.state=ProbeState::Complete;
        Channel udp; udp.group=0xef310002; udp.port=7999; udp.transport=Transport::Udp; udp.state=ProbeState::TimedOut;
        auto text=playlist({rtp,udp},out);
        check(text.find(L"#EXTM3U\r\n") == 0 && text.find(L"bj-unicom") == std::wstring::npos, "header");
        check(text.find(L"#EXTINF:-1,CCTV  一套\r\n") != std::wstring::npos, "sanitized channel name");
        check(text.find(L"http://192.168.10.1:5140/rtp/239.49.0.1:8000") != std::wstring::npos, "RTP prefix");
        check(text.find(L"http://192.168.10.1:5140/udp/239.49.0.2:7999") != std::wstring::npos, "UDP prefix and timeout export");
        check(text.find(L"#EXTINF:-1,239.49.0.2:7999") != std::wstring::npos, "unknown name fallback");
        out.prefix=L""; out.useChannelName=false; text=playlist({rtp,udp},out);
        check(text.find(L"rtp://239.49.0.1:8000") != std::wstring::npos, "raw RTP");
        check(text.find(L"udp://239.49.0.2:7999") != std::wstring::npos, "raw UDP");
        check(text.find(L"CCTV") == std::wstring::npos, "name opt-out");
        rtp.userName=L"手工\r\n名称"; out.useChannelName=true;
        check(playlist({rtp},out).find(L",手工  名称\r\n")!=std::wstring::npos,"manual name export and sanitation");
        rtp.media.name=L"late service metadata";
        check(playlist({rtp},out).find(L"late service metadata")==std::wstring::npos,"manual name overrides late metadata");
        out.useChannelName=false;
        check(playlist({rtp},out).find(L"手工")==std::wstring::npos,"name opt-out also ignores manual override");
        auto original=rtp.media; Metadata patch; patch.audio=L"AAC"; mergeMetadata(rtp.media,patch);
        check(rtp.media.name==original.name && rtp.media.audio==L"AAC", "non-destructive merge");
        check(fromUtf8(utf8(L"中文 🎬"))==L"中文 🎬", "Unicode roundtrip");
        const auto path=(std::filesystem::path(argv[1])/L"原生测试.m3u").wstring();
        std::filesystem::remove(path);
        std::wstring error;
        check(savePlaylist(path,text,false,error), "initial save");
        check(!savePlaylist(path,L"wrong",false,error), "no silent overwrite");
        { std::ifstream in{std::filesystem::path(path),std::ios::binary}; std::string data((std::istreambuf_iterator<char>(in)),{}); check(data==utf8(text),"UTF-8 contents preserved"); }
        check(savePlaylist(path,L"#EXTM3U\r\n",true,error), "confirmed overwrite");
        check(!savePlaylist((std::filesystem::path(argv[1])/L"nonexistent"/L"bad.m3u").wstring(),text,false,error), "missing directory fails safely");
        for (const auto& entry : std::filesystem::directory_iterator(argv[1])) check(entry.path().filename().wstring().find(L".tmp-")==std::wstring::npos,"temporary file leak");
        std::filesystem::remove(path);
        out.filename=std::wstring(251,L'a')+L".m3u";
        check(validateOutput(out).empty(),"maximum component accepted");
        const auto absoluteLongPath=std::filesystem::absolute(argv[1])/out.filename;
        const auto longPath=L"\\\\?\\"+absoluteLongPath.wstring();
        check(std::filesystem::path(out.filename).filename().wstring().size()==255,"long component length");
        check(savePlaylist(longPath,text,false,error),"255-character filename save");
        check(DeleteFileW(longPath.c_str())!=0,"long filename cleanup");
        std::cout << "Native core: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& ex) { std::cerr << "FAIL: " << ex.what() << '\n'; return 1; }
}
