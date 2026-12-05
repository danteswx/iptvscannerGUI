// Offline harness: compile the actual engine with fake PCAP/membership entry points.
// No dynamic DLL loading, sockets, IGMP or real capture can occur in this binary.
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <pcap.h>
#include "../native/engine.h"
#include "../native/media_probe.h"
#include "../native/capture_packet.h"
#include "../iptvscanner/media_packet.h"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <iostream>
#include <stdexcept>
#include <system_error>
#include <cstdio>
namespace fake {
std::atomic<unsigned> live{0}, maxLive{0}, joined{0}, probes{0}, maxProbes{0};
std::atomic<bool> failOpen{false}, failProbe{false}, failLoad{false};
std::atomic<bool> failCaptureThreadCreation{false};
template<class Task> std::thread createCaptureThread(Task&& task) {
    if (failCaptureThreadCreation.exchange(false))
        throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
    return std::thread(std::forward<Task>(task));
}
struct Capture {unsigned group=0, emitted=0, port=0; unsigned char data[42+188*3]{}; pcap_pkthdr header{};};
pcap_t* __cdecl open(const char*,int,int,int,char*) {if(failOpen) return nullptr; auto* p=new Capture; const unsigned n=++live; unsigned m=maxLive; while(n>m&&!maxLive.compare_exchange_weak(m,n)){} return reinterpret_cast<pcap_t*>(p);}
void __cdecl close(pcap_t* p) {delete reinterpret_cast<Capture*>(p);--live;}
int __cdecl datalink(pcap_t*) {return DLT_EN10MB;}
std::atomic<unsigned> delayMs{0}, streamPort{0};
int __cdecl nonblock(pcap_t*,int,char*) {return 0;}
int __cdecl compile(pcap_t* handle,bpf_program*,const char* filter,int,bpf_u_int32) {auto& p=*reinterpret_cast<Capture*>(handle);const std::string text=filter;if(text=="len = 0"){p.group=0;return 0;}const std::string needle="ether[30:4] = ";const auto at=text.find(needle);if(at==std::string::npos)return -1;p.group=static_cast<unsigned>(std::stoul(text.substr(at+needle.size())));p.emitted=0;return 0;
}
int __cdecl setfilter(pcap_t*,bpf_program*) {return 0;}
void __cdecl freecode(bpf_program*) {}
char* __cdecl error(pcap_t*) {static char text[]="offline failure";return text;}
int __cdecl find(pcap_if_t** devices,char*) {static pcap_if_t dev{};static char name[]="\\Device\\NPF_{00000000-0000-0000-0000-000000000001}";static char desc[]="Offline fixture";dev.name=name;dev.description=desc;*devices=&dev;return 0;}
void __cdecl freeall(pcap_if_t*) {}
int __cdecl next(pcap_t* handle,pcap_pkthdr** header,const unsigned char** data) {
    auto& p=*reinterpret_cast<Capture*>(handle);
    if(!p.group || ++p.emitted>8) return 0;
    if(delayMs) std::this_thread::sleep_for(std::chrono::milliseconds(delayMs.load()));
    auto* b=p.data;std::memset(b,0,sizeof(p.data));b[12]=8;b[13]=0;b[14]=0x45;
    const unsigned iplen=28+188*3;b[16]=static_cast<unsigned char>(iplen>>8);b[17]=static_cast<unsigned char>(iplen);b[23]=17;
    for(unsigned i=0;i<4;++i)b[30+i]=static_cast<unsigned char>(p.group>>(24-i*8));
    const unsigned port=streamPort?streamPort.load():(p.port?p.port:8000);b[36]=static_cast<unsigned char>(port>>8);b[37]=static_cast<unsigned char>(port);
    const unsigned udplen=8+188*3;b[38]=static_cast<unsigned char>(udplen>>8);b[39]=static_cast<unsigned char>(udplen);
    for(unsigned i=0;i<3;++i){b[42+188*i]=0x47;b[45+188*i]=0x10;}
    p.header.caplen=sizeof(p.data);p.header.len=sizeof(p.data);*header=&p.header;*data=p.data;return 1;
}
HMODULE WINAPI load(LPCWSTR,HANDLE,DWORD){return failLoad?nullptr:reinterpret_cast<HMODULE>(1);}
BOOL WINAPI unload(HMODULE){return TRUE;}
FARPROC WINAPI symbol(HMODULE,LPCSTR name) {
#define MAP(n,f) if(std::strcmp(name,n)==0)return reinterpret_cast<FARPROC>(&f)
    MAP("pcap_open_live",open);MAP("pcap_close",close);MAP("pcap_datalink",datalink);MAP("pcap_setnonblock",nonblock);MAP("pcap_compile",compile);MAP("pcap_setfilter",setfilter);MAP("pcap_freecode",freecode);MAP("pcap_geterr",error);MAP("pcap_findalldevs",find);MAP("pcap_freealldevs",freeall);MAP("pcap_next_ex",next);
#undef MAP
    return nullptr;
}
SOCKET WSAAPI sock(int,int,int){return 123;}
int WSAAPI bindSocket(SOCKET,const sockaddr*,int){return 0;}
int WSAAPI option(SOCKET,int,int option,const char*,int){if(option==IP_ADD_MEMBERSHIP)++joined;else if(option==IP_DROP_MEMBERSHIP)--joined;return 0;}
int WSAAPI closeSocket(SOCKET){return 0;}
}
#define LoadLibraryExW fake::load
#define FreeLibrary fake::unload
#define GetProcAddress fake::symbol
#define socket fake::sock
#define bind fake::bindSocket
#define setsockopt fake::option
ULONG WINAPI offlineAdapters(ULONG,ULONG,PVOID,PIP_ADAPTER_ADDRESSES result,PULONG size) {
    if(*size<sizeof(*result)){*size=sizeof(*result);return ERROR_BUFFER_OVERFLOW;}
    static sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(0xc0000201);
    static IP_ADAPTER_UNICAST_ADDRESS unicast{};unicast.Address.lpSockaddr=reinterpret_cast<sockaddr*>(&address);unicast.Address.iSockaddrLength=sizeof(address);
    static char guid[]="{00000000-0000-0000-0000-000000000001}";static wchar_t label[]=L"Offline fixture";
    *result={};result->AdapterName=guid;result->FriendlyName=label;result->FirstUnicastAddress=&unicast;return NO_ERROR;
}
#define closesocket fake::closeSocket
#define GetAdaptersAddresses ::offlineAdapters
#define SCANNER_TEST_CAPTURE_THREAD_FACTORY(task) fake::createCaptureThread(task)
#include "../native/engine.cpp"
#undef SCANNER_TEST_CAPTURE_THREAD_FACTORY
#undef LoadLibraryExW
#undef FreeLibrary
#undef GetProcAddress
#undef socket
#undef bind
#undef setsockopt
#undef closesocket
namespace scanner {
ProbeResult inspectTransportStream(const std::vector<unsigned char>&,double,std::chrono::steady_clock::time_point deadline,const std::atomic<bool>& cancelled) {
    const unsigned n=++fake::probes;unsigned m=fake::maxProbes;while(n>m&&!fake::maxProbes.compare_exchange_weak(m,n)){}
    auto end=std::min(deadline,std::chrono::steady_clock::now()+std::chrono::milliseconds(80));
    while(!cancelled&&std::chrono::steady_clock::now()<end)std::this_thread::sleep_for(std::chrono::milliseconds(2));
    --fake::probes;ProbeResult r;r.state=fake::failProbe?ProbeState::Failed:ProbeState::Partial;if(!fake::failProbe)r.media.name=L"Retained fixture";return r;
}
}
static unsigned checks=0;
static void check(bool ok,const char* what){++checks;if(!ok)throw std::runtime_error(what);}
static scanner::Statistics wait(scanner::Engine& engine,std::vector<scanner::Channel>& channels,unsigned concurrency,bool* independent=nullptr) {
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(12);scanner::Statistics s;
    do {engine.snapshot(s,channels);check(s.active<=concurrency,"probe concurrency");if(independent&&!s.scanning&&s.busy)*independent=true;if(!s.busy)return s;std::this_thread::sleep_for(std::chrono::milliseconds(10));}while(std::chrono::steady_clock::now()<deadline);
    throw std::runtime_error("engine did not settle");
}
#include "native_engine_feature_tests.inl"
int main(){try{
    { fake::failLoad=true; scanner::Engine missing; std::wstring why; check(!missing.initialize(why)&&!why.empty(),"missing Npcap handled without crash"); fake::failLoad=false; }
    using namespace scanner;Engine e;std::wstring error;check(e.initialize(error),"initialize fake backend");const auto adapters=e.adapters(error);check(adapters.size()==1,"adapter enumeration");
    ScanOptions o;o.adapter=adapters[0];o.last=o.first+3;o.intervalMs=150;o.threads=4;o.probeConcurrency=2;o.probeTimeoutSeconds=1;
    check(e.start(o,error),"start");check(!e.start(o,error),"reject overlap");std::vector<Channel> channels;bool independent=false;auto s=wait(e,channels,2,&independent);
    check(independent,"scan finishes before probes");check(s.scanned==4&&channels.size()==4,"four retained channels");check(fake::maxProbes<=2,"analysis concurrency");
    std::vector<std::uint64_t> keys;for(auto& c:channels){keys.push_back(c.key());check(c.media.name==L"Retained fixture","fixture metadata");}
    auto other=o;other.adapter.ipv4++;check(!e.probeSelected(other,keys,error),"adapter mismatch");
    fake::failProbe=true;check(e.probeSelected(o,{keys[0]},error),"selective retry");s=wait(e,channels,2);check(s.failed==1,"only selected retry failed");check(channels[0].media.name==L"Retained fixture","failed retry retains metadata");fake::failProbe=false;
    check(e.probeSelected(o,keys,error),"retry before cancel");e.stop();s=wait(e,channels,2);check(s.cancelled>0&&channels.size()==4,"cancel retains channels");
    o.probeEnabled=false;check(e.start(o,error),"scan only");s=wait(e,channels,2);check(channels.size()==4&&s.partial==0&&s.waiting==0,"scan-only no queue");
    for(auto& c:channels)check(c.state==ProbeState::Unprobed,"scan only state");
    o.last=o.first+30;o.intervalMs=3000;check(e.start(o,error),"long scan");std::this_thread::sleep_for(std::chrono::milliseconds(20));const auto stopped=std::chrono::steady_clock::now();e.stop();s=wait(e,channels,2);check(std::chrono::steady_clock::now()-stopped<std::chrono::seconds(1),"prompt cancellation");
    fake::failOpen=true;check(e.start(o,error),"start with failing capture");s=wait(e,channels,2);check(!s.error.empty(),"capture error surfaced");fake::failOpen=false;
    check(fake::live==0&&fake::joined==0,"capture and memberships released");
    {Engine destruct;check(destruct.start(o,error),"destructor active run");}
    check(fake::live==0&&fake::joined==0,"destructor joins before resources released");
    engineFeatures();
    std::cout<<"Native engine: "<<checks<<" checks passed (zero network I/O)\n";return 0;
}catch(const std::exception& ex){std::cerr<<"FAIL: "<<ex.what()<<'\n';return 1;}}
