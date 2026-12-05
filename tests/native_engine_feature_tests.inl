// Included after the fake backend and production engine. Never accesses a live network.
namespace fake {
std::atomic<unsigned> captures{0};
std::atomic<bool> holdDecode{false}, throwDecode{false}, decodeEntered{false};
std::atomic<bool> sampleValid{false}, releasedBeforeDecode{false};
}
namespace scanner {
CaptureResult decodeTransportFrame(const std::vector<unsigned char>& sample,
    std::chrono::steady_clock::time_point deadline, const std::atomic<bool>& cancelled) {
    ++fake::captures; fake::decodeEntered = true;
    fake::sampleValid = !sample.empty() && sample.size() <= 8u*1024u*1024u && sample.size()%188u == 0 && sample[0] == 0x47;
    fake::releasedBeforeDecode = fake::live == 0 && fake::joined == 0;
    if (fake::throwDecode) throw std::runtime_error("injected decoder failure");
    while (fake::holdDecode && !cancelled && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    CaptureResult r;
    if (!cancelled && std::chrono::steady_clock::now() < deadline) {
        auto frame = std::make_shared<VideoFrame>(); frame->width = 2; frame->height = 2;
        frame->bgra.assign(16, static_cast<unsigned char>(fake::captures.load())); r.frame = frame;
    }
    return r;
}
}
static scanner::CaptureResult waitCapture(scanner::Engine& e) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    scanner::CaptureResult r;
    do { e.captureSnapshot(r); if (!r.busy) return r;
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    } while (std::chrono::steady_clock::now() < deadline);
    throw std::runtime_error("capture did not settle");
}
static void engineFeatures() {
    using namespace scanner;
    Engine e; std::wstring error; check(e.initialize(error), "feature fake init");
    ScanOptions o; o.adapter=e.adapters(error).at(0); o.last=o.first;
    o.intervalMs=150; o.threads=1; o.probeTimeoutSeconds=1; o.probeConcurrency=1;
    fake::delayMs = 8;
    check(e.start(o,error), "timed scan starts");
    Statistics s; std::vector<Channel> channels;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(4);
    do { e.snapshot(s,channels); if(!s.scanning)break; std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
    while(std::chrono::steady_clock::now()<deadline);
    check(!s.scanning && s.busy && channels.size()==1, "discovery ends while details linger");
    const auto elapsed=s.scanElapsedMs; check(elapsed>=16 && elapsed<1000,"clock measures discovery only");
    s=wait(e,channels,1); check(s.scanElapsedMs==elapsed,"details never extend elapsed time");
    fake::delayMs=0;
    const auto key=channels.at(0).key(); const auto oldName=channels.at(0).media.name;
    auto other=o; ++other.adapter.ipv4;
    check(!e.captureFrame(other,key,1,error),"capture rejects changed adapter");
    other=o; other.adapter.captureName+="-other";
    check(!e.captureFrame(other,key,1,error),"capture rejects changed device");
    check(!e.captureFrame(o,key+1,1,error),"capture rejects unknown channel");
    check(!e.captureFrame(o,key,0,error),"capture rejects zero job");
    other=o; other.probeTimeoutSeconds=31;
    check(!e.captureFrame(other,key,1,error),"capture timeout bound");
    check(e.captureFrame(o,key,1,error),"capture starts from retained result");
    check(!e.captureFrame(o,key,2,error),"duplicate capture locked");
    check(!e.start(o,error)&&!e.probeSelected(o,{key},error),"scan and retry reject pending capture");
    auto first=waitCapture(e);
    check(first.key==key&&first.job==1&&!first.busy&&first.frame,"capture publishes stable identity");
    check(fake::sampleValid&&fake::releasedBeforeDecode,"bounded exact TS and released receive resources");
    e.snapshot(s,channels);
    check(!s.busy && s.scanElapsedMs==elapsed && channels.at(0).media.name==oldName,"capture leaves scan stats and metadata intact");
    check(!e.captureFrame(o,key,1,error),"reused job rejected");
    check(e.captureFrame(o,key,2,error),"fresh capture retry"); auto second=waitCapture(e);
    check(second.frame&&first.frame!=second.frame&&first.frame->bgra!=second.frame->bgra,"fresh receive/decode per success");
    fake::streamPort=9000; const auto calls=fake::captures.load();
    check(e.captureFrame(o,key,3,error),"wrong-port receive attempt starts");
    check(!waitCapture(e).frame && fake::captures==calls,"unrelated port never reaches decoder"); fake::streamPort=0;
    fake::failOpen=true; check(e.captureFrame(o,key,4,error),"open failure contained in worker");
    check(!waitCapture(e).frame,"failed receive has no new frame"); fake::failOpen=false;
    fake::throwDecode=true; check(e.captureFrame(o,key,5,error),"decoder exception task starts");
    check(!waitCapture(e).frame,"decoder exception contained"); fake::throwDecode=false;
    fake::holdDecode=true; fake::decodeEntered=false;
    check(e.captureFrame(o,key,6,error),"cancellable decoder starts");
    const auto enterDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(!fake::decodeEntered&&std::chrono::steady_clock::now()<enterDeadline)std::this_thread::sleep_for(std::chrono::milliseconds(2));
    check(fake::decodeEntered,"decoder pending observed"); e.stop();
    check(!waitCapture(e).frame,"stop cancels decoder result"); fake::holdDecode=false;
    check(e.captureFrame(o,key,7,error),"retry after cancel permitted");
    check(waitCapture(e).frame!=nullptr,"retry after cancel succeeds");
    e.snapshot(s,channels); check(s.scanElapsedMs==elapsed,"capture cancellation never changes scan time");
    fake::failCaptureThreadCreation = true;
    check(!e.captureFrame(o,key,8,error) && error.find(L"线程") != std::wstring::npos,
        "capture thread creation failure is reported");
    CaptureResult startupFailure; e.captureSnapshot(startupFailure);
    check(!startupFailure.busy && startupFailure.job==8 && !startupFailure.frame && fake::live==0,
        "failed worker startup clears busy without acquiring receive resources");
    check(e.captureFrame(o,key,9,error),"new job retries after capture thread creation failure");
    const auto recovered=waitCapture(e);
    check(recovered.key==key && recovered.job==9 && !recovered.busy && recovered.frame,
        "post-startup-failure retry publishes fresh result");
    check(e.probeSelected(o,{key},error),"metadata retry starts"); s=wait(e,channels,1);
    check(s.scanElapsedMs==elapsed,"metadata retry never resets time");
    fake::delayMs=8; o.last=o.first+31;
    check(e.start(o,error),"new scan resets timer"); std::this_thread::sleep_for(std::chrono::milliseconds(35)); e.stop();
    e.snapshot(s,channels); const auto stopped=s.scanElapsedMs;
    s=wait(e,channels,1); check(s.scanElapsedMs==stopped&&s.stopped,"stop freezes time before workers finish");
    fake::delayMs=0;
    fake::failOpen=true; check(e.start(o,error),"failure timer run starts"); s=wait(e,channels,1); const auto failed=s.scanElapsedMs;
    std::this_thread::sleep_for(std::chrono::milliseconds(25)); e.snapshot(s,channels);
    check(s.scanElapsedMs==failed&&!s.error.empty(),"failure freezes clock"); fake::failOpen=false;
    {
        Engine closing; check(closing.initialize(error),"closing capture init");
        o.last=o.first; o.probeEnabled=false; check(closing.start(o,error),"closing fixture scan"); wait(closing,channels,1);
        check(closing.captureFrame(o,channels.at(0).key(),1,error),"capture exists during destructor");
    }
    check(fake::live==0&&fake::joined==0&&fake::probes==0,"destructor joins capture before backend teardown");
}
