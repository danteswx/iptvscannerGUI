#include "../native/media_probe.h"
#include "../native/service_text.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4244)
#endif
extern "C" {
#include <libavutil/log.h>
#include <libavformat/avformat.h>
}
#ifdef _MSC_VER
#pragma warning(pop)
#endif
using namespace scanner;
using Bytes = std::vector<unsigned char>;
static unsigned checks=0;
static void check(bool ok, const char* message) { ++checks; if(!ok) throw std::runtime_error(message); }
static void crc(Bytes& section) {
    std::uint32_t value=0xffffffffu;
    for (auto b:section) { value^=static_cast<std::uint32_t>(b)<<24; for(unsigned bit=0;bit<8;++bit) value=(value<<1)^((value&0x80000000u)?0x04c11db7u:0u); }
    for(int shift=24;shift>=0;shift-=8) section.push_back(static_cast<unsigned char>(value>>shift));
}
static void packet(Bytes& stream,unsigned pid,const Bytes& section,unsigned cc) {
    const auto start=stream.size(); stream.resize(start+188,0xff);
    auto* p=stream.data()+start; p[0]=0x47; p[1]=static_cast<unsigned char>(0x40|(pid>>8)); p[2]=static_cast<unsigned char>(pid); p[3]=static_cast<unsigned char>(0x10|(cc&15)); p[4]=0;
    std::copy(section.begin(),section.end(),p+5);
}
static Bytes fixture(const Bytes& name = {'F','i','x','t','u','r','e','H','D'},
                     const Bytes& provider = {'T','E','S','T'}) {
    Bytes pat{0,0xb0,13,0,1,0xc1,0,0,0,1,0xe1,0}; crc(pat);
    Bytes pmt{2,0xb0,23,0,1,0xc1,0,0,0xe1,1,0xf0,0,0x1b,0xe1,1,0xf0,0,0x0f,0xe1,2,0xf0,0}; crc(pmt);
    // Small, single-packet SDT with real length fields and MPEG-2 CRC.
    if (name.size()+provider.size()>150) throw std::runtime_error("fixture descriptor too long");
    Bytes descriptor{1,static_cast<unsigned char>(provider.size())};
    descriptor.insert(descriptor.end(),provider.begin(),provider.end());
    descriptor.push_back(static_cast<unsigned char>(name.size()));
    descriptor.insert(descriptor.end(),name.begin(),name.end());
    Bytes sdt{0x42,0xf0,0,0,1,0xc1,0,0,0,1,0xff,0,1,0xfc,0x80,
        static_cast<unsigned char>(descriptor.size()+2),0x48,static_cast<unsigned char>(descriptor.size())};
    sdt.insert(sdt.end(),descriptor.begin(),descriptor.end());
    sdt[2]=static_cast<unsigned char>(sdt.size()+4-3); crc(sdt);
    Bytes bytes;
    for(unsigned i=0;i<48;++i) {packet(bytes,0,pat,i);packet(bytes,0x100,pmt,i);packet(bytes,0x11,sdt,i);}
    return bytes;
}
int main() {
    try {
        av_log_set_level(AV_LOG_QUIET);
        const auto deadline=[] {return std::chrono::steady_clock::now()+std::chrono::seconds(2);};
        std::atomic<bool> cancelled{false};
        check(av_find_input_format("mpegts")!=nullptr,"MPEG-TS linked");
        void* opaque=nullptr; check(avio_enum_protocols(&opaque,0)==nullptr,"no network/file protocols linked");
        check(std::string(avformat_license())=="LGPL version 2.1 or later","LGPL-only build");
        auto r=inspectTransportStream({},0,deadline(),cancelled); check(r.state==ProbeState::TimedOut,"empty sample");
        r=inspectTransportStream(Bytes(8u*1024u*1024u+1),0,deadline(),cancelled); check(r.state==ProbeState::Failed,"sample cap");
        cancelled=true; r=inspectTransportStream(fixture(),0,deadline(),cancelled); check(r.state==ProbeState::Cancelled,"pre-cancel"); cancelled=false;
        r=inspectTransportStream(fixture(),0,std::chrono::steady_clock::now(),cancelled); check(r.state==ProbeState::TimedOut,"elapsed deadline");
        r=inspectTransportStream(fixture(),12000000,deadline(),cancelled);
        std::wcout<<L"Fixture: "<<r.media.name<<L" / "<<r.media.video<<L" / "<<r.media.audio<<L"\n";
        check(r.media.name==L"FixtureHD","SDT service name"); check(r.media.provider==L"TEST","SDT provider");
        check(r.media.serviceId==L"1","program id"); check(r.media.video==L"H.264 / AVC","PMT video codec");
        check(r.media.audio==L"AAC","PMT audio codec"); check(r.state==ProbeState::Partial,"partial metadata without frame payload");
        check(r.media.bitrate.find(L"12.00")!=std::wstring::npos,"measured bitrate");
        // FFmpeg without iconv passes these broadcast bytes through unchanged.
        const Bytes chinese{0xd6,0xd0,0xce,0xc4,0xb8,0xdf,0xc7,0xe5}; // 中文高清 (GB2312)
        const Bytes provider{0xb2,0xe2,0xca,0xd4}; // 测试 (GB2312)
        r=inspectTransportStream(fixture(chinese,provider),0,deadline(),cancelled);
        check(r.media.name==L"中文高清","untagged GB2312 service name");
        check(r.media.provider==L"测试","untagged GB2312 provider");
        const auto bytes=[](const std::string& value) {return Bytes(value.begin(),value.end());};
        const auto tagged=[](Bytes value,unsigned char selector) {value.insert(value.begin(),selector);return value;};
        struct TextCase { Bytes raw; std::wstring expected; };
        const std::vector<TextCase> names{
            {chinese,L"中文高清"}, {tagged(chinese,0x13),L"中文高清"},
            {bytes(u8"中文高清"),L"中文高清"}, {bytes(std::string("\x15")+u8"中文高清"),L"中文高清"},
            {{0x81,0x40},L"丂"}, {{0x95,0x32,0x82,0x36},L"𠀀"},
            {{0x13,0x95,0x32,0x82,0x36},L"𠀀"},
            {bytes(u8"Français Ελληνικά 日本語 📺"),L"Français Ελληνικά 日本語 📺"},
            {bytes(std::string("\x15")+u8"Français 📺"),L"Français 📺"},
            {bytes(u8"频道�"),L"频道�"}, // Do not guess/re-interpret valid UTF-8, even U+FFFD.
            {{'C','C','T','V','-','1','H','D'},L"CCTV-1HD"},
            {{0x13,'H','D'},L"HD"}, {{0x15,'H','D'},L"HD"},
            {{0x15,'A','\r','\n','B',0x7f,0xc2,0x86,'C'},L"A  B  C"},
            {{},L""}, {{0xd6},L""}, {{0xff,0xff},L""},
            {{0xd6,0xd0,0xce},L""}, {{0x13,0xd6},L""},
            {{0x15,0xd6,0xd0},L""}, // Explicit invalid UTF-8 must not become GB Chinese.
            {{0x15,0xc0,0xaf},L""}, {{0x15,0xed,0xa0,0x80},L""},
            {{0x13},L""}, {{0x15},L""},
            {{0x01,'A'},L""}, {{0x10,0,1,'A'},L""}, {{0x11,0,'A'},L""}
        };
        for (const auto& test:names) {
            const std::string raw(test.raw.begin(),test.raw.end());
            check(decodeServiceText(raw)==test.expected,"service text strict decoding and selectors");
            r=inspectTransportStream(fixture(test.raw,test.raw),0,deadline(),cancelled);
            check(r.media.name==test.expected,"encoded SDT name through real FFmpeg");
            check(r.media.provider==test.expected,"encoded SDT provider through real FFmpeg");
            check(r.media.serviceId==L"1" && r.media.video==L"H.264 / AVC" && r.media.audio==L"AAC",
                "unknown or malformed text preserves program and codecs");
            Channel channel; channel.group=0xef310156u; channel.port=8000; channel.media=r.media;
            OutputOptions options; options.prefix.clear();
            const auto label=test.expected.empty()?address(channel):test.expected;
            const auto playlist=scanner::playlist({channel},options);
            check(playlist==L"#EXTM3U\r\n#EXTINF:-1,"+label+L"\r\nrtp://239.49.1.86:8000\r\n",
                "decoded SDT exports Unicode name or address fallback without extra lines");
            check(fromUtf8(utf8(playlist))==playlist,"decoded SDT Unicode survives UTF-8 M3U round trip");
        }
        check(decodeServiceText(std::string(1024,'A'))==std::wstring(1024,L'A'),"metadata byte ceiling accepted");
        check(decodeServiceText(std::string(1025,'A')).empty(),"oversize metadata rejected not truncated");
        check(decodeServiceText(std::string(1022,'A')+"\xc3\xa9")==std::wstring(1022,L'A')+L"é",
            "multibyte character at limit preserved");
        check(decodeServiceText(std::string(1023,'A')+"\xc3").empty(),"truncated character at limit rejected");
        for (unsigned first=0;first<256;++first) for (unsigned second=0;second<256;second+=17) {
            const std::string raw{static_cast<char>(first),static_cast<char>(second)};
            const auto decoded=decodeServiceText(raw);
            check(fromUtf8(utf8(decoded))==decoded && decoded.find_first_of(L"\r\n\0",0,3)==std::wstring::npos,
                "bounded arbitrary service bytes yield safe Unicode");
        }
        for(unsigned n=1;n<=200;++n) {
            Bytes bad(n*31); std::uint32_t x=n;
            for(auto& b:bad) {x=x*1664525u+1013904223u;b=static_cast<unsigned char>(x>>24);}
            r=inspectTransportStream(bad,0,deadline(),cancelled); check(r.state!=ProbeState::Complete,"malformed sample cannot be complete");
        }
        std::cout<<"Native media: "<<checks<<" checks passed\n"; return 0;
    } catch(const std::exception& ex) {std::cerr<<"FAIL: "<<ex.what()<<'\n';return 1;}
}
