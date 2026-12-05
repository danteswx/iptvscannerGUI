'use strict';

// Offline proposal model. No network, media decoder, filesystem or native engine.
(() => {
  const pad = n => String(n).padStart(2, '0');
  const formatElapsed = ms => {
    const seconds = Math.max(0, Math.floor(ms / 1000));
    return `${pad(Math.floor(seconds / 3600))}:${pad(Math.floor(seconds / 60) % 60)}:${pad(seconds % 60)}`;
  };
  class ScanClock {
    constructor(now = () => performance.now()) { this.now = now; this.startedAt = null; this.frozen = 0; }
    start() { this.frozen = 0; this.startedAt = this.now(); }
    stop() { this.frozen = this.elapsed; this.startedAt = null; }
    reset() { this.startedAt = null; this.frozen = 0; }
    get elapsed() { return this.startedAt === null ? this.frozen : Math.max(0, this.now() - this.startedAt); }
    get running() { return this.startedAt !== null; }
  }
  const cleanName = text => String(text).replace(/[\u0000-\u001f\u007f-\u009f\u2028\u2029]/g, ' ').trim();
  const address = ch => `${ch.ip}:${ch.port}`;
  const channelName = ch => cleanName(ch.userName ?? ch.metadata.name ?? '') || address(ch);
  const resolutionTier = value => {
    const match = /^\s*\d+\s*[x×]\s*(\d+)\s*(?:[pi])?\s*$/i.exec(value ?? '');
    return match && ['576', '720', '1080', '2160'].includes(match[1]) ? match[1] : '';
  };
  const selectResolution = (channels, tiers) => {
    const selected = new Set(typeof tiers === 'string' ? [tiers] : tiers);
    for (const ch of channels) {
      const tier = resolutionTier(ch.metadata.resolution);
      ch.checked = tier !== '' && selected.has(tier);
    }
  };
  const playlist = (channels, prefix = '', useNames = true) => {
    const base = prefix.trim().replace(/\/+$/, '');
    return '#EXTM3U\n' + channels.filter(ch => ch.checked).map(ch => {
      const url = base ? `${base}/${ch.transport}/${address(ch)}` : `${ch.transport}://${address(ch)}`;
      return `#EXTINF:-1,${useNames ? channelName(ch) : address(ch)}\n${url}\n`;
    }).join('');
  };
  const ipv4 = value => {
    const parts = String(value).trim().split('.');
    return parts.length === 4 && parts.every(p => /^\d{1,3}$/.test(p) && Number(p) <= 255)
      ? parts.reduce((n, p) => n * 256 + Number(p), 0) : null;
  };
  const ipText = n => [24, 16, 8, 0].map(shift => (n >>> shift) & 255).join('.');
  const autoName = date => `IPTV-${date.getFullYear()}-${pad(date.getMonth() + 1)}-${pad(date.getDate())}_${pad(date.getHours())}-${pad(date.getMinutes())}-${pad(date.getSeconds())}.m3u`;
  const samples = [
    { name: '综合频道', video: 'H.264', resolution: '1920 × 1080', fps: '25', bitrate: '8.2 Mb/s', audio: 'AAC', audioFull: 'AAC · 48 kHz · 双声道' },
    { name: '新闻频道', video: 'H.264', resolution: '1920 × 1080', fps: '25', bitrate: '7.6 Mb/s', audio: 'AAC', audioFull: 'AAC · 48 kHz · 双声道' },
    { name: '超高清纪实', video: 'H.265', resolution: '3840 × 2160', fps: '50', bitrate: '24.6 Mb/s', audio: 'AC-3', audioFull: 'AC-3 · 48 kHz · 5.1 声道' },
    { name: '体育频道', video: 'H.264', resolution: '1280 × 720', fps: '50', bitrate: '5.8 Mb/s', audio: 'AAC', audioFull: 'AAC · 48 kHz · 双声道' },
    { name: '影视剧场', video: 'MPEG-2', resolution: '720 × 576', fps: '25', bitrate: '3.8 Mb/s', audio: 'MP2', audioFull: 'MP2 · 48 kHz · 双声道' },
    {},
  ];
  const createSamples = (start = ipv4('239.49.0.0'), end = ipv4('239.49.0.255'), port = 8000, ready = true) => {
    const count = Math.min(6, end - start + 1);
    const first = start + (end - start + 1 > count ? 1 : 0);
    return samples.slice(0, count).map((data, index) => {
      const ip = ipText(first + index);
      const transport = index === 5 ? 'udp' : 'rtp';
      const metadata = Object.keys(data).length ? { ...data, provider: '示例服务商', serviceId: String(101 + index) } : {};
      return { id: `${transport}://${ip}:${port}`, ip, port, transport, sampleIndex: index,
        checked: true, userName: null, metadata: ready ? { ...metadata } : {}, fixture: metadata,
        probe: ready ? (index === 5 ? 'timedout' : 'complete') : 'unprobed', due: null };
    });
  };
  class DemoSession {
    constructor(now = () => performance.now()) {
      this.now = now; this.clock = new ScanClock(now); this.restore();
    }
    restore() {
      this.clock.reset(); this.channels = createSamples(); this.phase = 'idle';
      this.scanned = 0; this.total = 256; this.candidates = []; this.config = { enabled: true, concurrency: 2, timeout: 8 };
    }
    start(config) {
      if (this.busy) return false;
      this.config = config; this.channels = [];
      this.candidates = createSamples(config.start, config.end, config.port || 8000, false);
      this.total = config.end - config.start + 1; this.scanned = 0; this.phase = 'scanning';
      this.duration = Math.min(6000, Math.max(1600, this.total * 45)); this.clock.start();
      return true;
    }
    tick() {
      const now = this.now();
      if (this.phase === 'scanning') {
        const fraction = Math.min(1, this.clock.elapsed / this.duration);
        this.scanned = Math.floor(this.total * fraction);
        const found = Math.min(this.candidates.length, Math.floor(fraction * (this.candidates.length + 1)));
        for (const ch of this.candidates.slice(this.channels.length, found)) {
          ch.probe = this.config.enabled ? 'waiting' : 'unprobed'; this.channels.push(ch);
        }
        if (fraction >= 1) { this.phase = 'complete'; this.scanned = this.total; this.clock.stop(); }
      }
      for (const ch of this.channels) {
        if (ch.probe !== 'active' || now < ch.due) continue;
        const requiredMs = 1100 + ch.sampleIndex * 440;
        if (ch.sampleIndex === 5 || requiredMs > this.config.timeout * 500) ch.probe = 'timedout';
        else { ch.metadata = { ...ch.metadata, ...ch.fixture }; ch.probe = 'complete'; }
        ch.due = null;
      }
      let active = this.channels.filter(ch => ch.probe === 'active').length;
      for (const ch of this.channels) {
        if (ch.probe !== 'waiting' || active >= this.config.concurrency) continue;
        ch.probe = 'active'; ch.due = now + Math.min(1100 + ch.sampleIndex * 440, this.config.timeout * 500); active += 1;
      }
    }
    stop() {
      if (this.phase === 'scanning') { this.phase = 'stopped'; this.clock.stop(); }
      for (const ch of this.channels) if (['active', 'waiting'].includes(ch.probe)) { ch.probe = 'cancelled'; ch.due = null; }
    }
    retry(config) {
      if (this.busy || !config.enabled) return false;
      this.config = { ...this.config, ...config };
      for (const ch of this.channels) if (ch.checked && ch.probe !== 'complete') ch.probe = 'waiting';
      return this.channels.some(ch => ch.probe === 'waiting');
    }
    get busy() { return this.phase === 'scanning' || this.channels.some(ch => ['active', 'waiting'].includes(ch.probe)); }
  }
  const api = Object.freeze({ ScanClock, DemoSession, formatElapsed, cleanName, channelName, address, resolutionTier, selectResolution, playlist, ipv4, ipText, autoName, createSamples });
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else globalThis.ScannerDraft = api;
})();
