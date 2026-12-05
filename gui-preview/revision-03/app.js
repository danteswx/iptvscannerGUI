'use strict';

(() => {
  const $ = id => document.getElementById(id);
  const M = globalThis.ScannerDraft;
  const session = new M.DemoSession();
  const rows = new Map();
  const shots = new Map();
  const errors = new Map();
  const states = { complete: '完成', partial: '部分信息', timedout: '超时', cancelled: '已取消', active: '探测中', waiting: '等待中', unprobed: '未探测' };
  let selected = null;
  let editing = null;
  let tickTimer = null;
  let shotJob = null;
  let shotSequence = 0;
  let drawnKey = '';
  let generatedAt = new Date();
  let failNext = false;
  const current = () => session.channels.find(ch => ch.id === selected);
  const text = (element, value) => { if (element.textContent !== value) element.textContent = value; };
  const notify = (message, error = false) => { text($('feedback'), message); $('feedback').classList.toggle('error', error); };
  const element = (tag, cls = '') => { const el = document.createElement(tag); el.className = cls; return el; };
  const resolutionOptions = [...document.querySelectorAll('#resolution-panel input[type=checkbox]')];
  const selectedTiers = new Set();
  let selectionMode = 'all';
  function setResolutionOpen(open, focus = false) {
    $('resolution-panel').hidden = !open;
    $('resolution').setAttribute('aria-expanded', String(open));
    if (focus) (open ? resolutionOptions[0] : $('resolution')).focus({ preventScroll: true });
  }
  function resetSelection() {
    selectedTiers.clear(); selectionMode = 'all'; setResolutionOpen(false);
  }
  function renderSelection(count) {
    const byResolution = selectionMode === 'resolution';
    const tiers = resolutionOptions.filter(option => selectedTiers.has(option.value)).map(option => option.value);
    const summary = tiers.length ? tiers.join('、') : '按分辨率选择…';
    $('select-all').checked = !byResolution && count > 0 && count === session.channels.length;
    $('select-all').indeterminate = !byResolution && count > 0 && count < session.channels.length;
    $('select-all').disabled = !session.channels.length;
    $('resolution').disabled = !session.channels.length;
    $('resolution').title = tiers.length ? `已选 ${summary}，可多选，勾选即生效` : '按分辨率选择，可多选，勾选即生效';
    $('resolution').setAttribute('aria-label', $('resolution').title);
    text($('resolution-summary'), summary);
    for (const option of resolutionOptions) { option.checked = selectedTiers.has(option.value); option.disabled = !session.channels.length; }
    if (!session.channels.length) setResolutionOpen(false);
    text($('selection-hint'), byResolution
      ? tiers.length ? `已选 ${summary} 档 · 对应 ${count} 个频道，勾选即生效。` : '已取消全部分辨率，频道勾选已清空。'
      : selectionMode === 'manual' ? '当前为手动勾选；选择分辨率将按所选档位重新勾选。'
      : selectionMode === 'none' ? '频道勾选已清空；可全选或按分辨率多选。' : '分辨率支持多选，勾选即生效，不隐藏频道。');
  }

  function readConfig() {
    document.querySelectorAll('[aria-invalid=true]').forEach(el => el.removeAttribute('aria-invalid'));
    const bad = (id, message) => { $(id).setAttribute('aria-invalid', 'true'); $(id).focus(); throw new Error(message); };
    const start = M.ipv4($('start-ip').value), end = M.ipv4($('end-ip').value);
    if (start === null || start < 0xe0000000 || start > 0xefffffff) bad('start-ip', '请输入有效的 IPv4 组播开始地址。');
    if (end === null || end < start || end > 0xefffffff) bad('end-ip', '结束地址应为不小于开始地址的 IPv4 组播地址。');
    const number = (id, min, max, label) => {
      const raw = $(id).value.trim(), value = Number(raw);
      if (!/^\d+$/.test(raw) || !Number.isSafeInteger(value) || value < min || value > max) bad(id, `${label}须在 ${min}–${max} 之间。`);
      return value;
    };
    const port = $('port').value.trim() ? number('port', 1, 65535, '端口') : 0;
    return { start, end, port, interval: number('interval', 1, 60000, '观察时间'), threads: number('threads', 1, 32, '扫描线程'), enabled: $('probe-enabled').checked,
      concurrency: number('concurrency', 1, 4, '探测并发'), timeout: number('timeout', 1, 30, '探测超时') };
  }
  function outputInfo() {
    const raw = $('filename').value.trim();
    const filename = raw ? (/\.m3u$/i.test(raw) ? raw : `${raw}.m3u`) : M.autoName(generatedAt);
    if (/[<>:"/\\|?*\u0000-\u001f]/.test(raw) || /[. ]$/.test(raw) || /^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\.|$)/i.test(raw)) throw new Error('文件名包含 Windows 禁用字符或保留名。');
    const prefix = $('prefix').value.trim();
    if (prefix) {
      let url;
      try { url = new URL(prefix); } catch { throw new Error('前置地址请使用有效的 http:// 或 https:// 地址，或留空。'); }
      if (!['http:', 'https:'].includes(url.protocol) || /[\s?#]/.test(prefix)) throw new Error('前置地址不能含空白、查询参数或片段。');
    }
    const directory = $('directory').value.trim() || '.\\';
    return { target: `${directory}${/[\\/]$/.test(directory) ? '' : '\\'}${filename}`, prefix };
  }
  function renderOutput() {
    const count = session.channels.filter(ch => ch.checked).length;
    try {
      const out = outputInfo();
      text($('target'), out.target);
      text($('playlist'), M.playlist(session.channels, out.prefix, $('use-name').checked));
      $('export').disabled = !count;
      $('copy').disabled = !count;
    } catch (error) {
      text($('target'), error.message); text($('playlist'), `输出设置有误：${error.message}`);
      $('export').disabled = true; $('copy').disabled = true;
    }
  }
  function pick(id, focus = false) {
    if (editing && editing.id !== id) finishEdit(true, false);
    selected = id; renderRows(); renderInspector(); renderControls();
    if (focus) rows.get(id)?.tr.focus({ preventScroll: true });
  }
  function addRow(ch) {
    const tr = element('tr'); tr.dataset.id = ch.id; tr.tabIndex = -1;
    const cells = Array.from({ length: 7 }, () => element('td'));
    const wrap = element('div', 'name-cell'), check = element('input'), name = element('span', 'channel-name');
    check.type = 'checkbox'; wrap.append(check, name); cells[0].append(wrap); tr.append(...cells);
    check.addEventListener('change', () => {
      ch.checked = check.checked; selectedTiers.clear(); selectionMode = 'manual'; setResolutionOpen(false); pick(ch.id);
      renderOutput();
    });
    tr.addEventListener('click', event => { if (event.target !== check && !event.target.classList.contains('name-editor')) pick(ch.id); });
    cells[0].addEventListener('dblclick', event => { if (event.target !== check && !event.target.classList.contains('name-editor')) beginEdit(ch.id); });
    tr.addEventListener('keydown', event => {
      if (event.target === check || event.target.classList.contains('name-editor')) return;
      if (event.key === 'F2') { event.preventDefault(); beginEdit(ch.id); }
      else if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
        event.preventDefault(); const index = session.channels.indexOf(ch), direction = event.key === 'ArrowDown' ? 1 : -1;
        const next = session.channels[Math.max(0, Math.min(session.channels.length - 1, index + direction))];
        pick(next.id, true);
      } else if (event.key === 'Enter') { event.preventDefault(); pick(ch.id); }
    });
    $('channel-rows').append(tr); rows.set(ch.id, { tr, cells, wrap, check, name });
  }
  function renderRows() {
    if (selectionMode === 'resolution') M.selectResolution(session.channels, selectedTiers);
    else if (selectionMode === 'all' || selectionMode === 'none') session.channels.forEach(ch => { ch.checked = selectionMode === 'all'; });
    if (!current()) selected = session.channels[0]?.id ?? null;
    for (const [id, row] of rows) if (!session.channels.some(ch => ch.id === id)) { row.tr.remove(); rows.delete(id); }
    for (const ch of session.channels) {
      if (!rows.has(ch.id)) addRow(ch);
      const row = rows.get(ch.id), name = M.channelName(ch), m = ch.metadata;
      row.tr.classList.toggle('current', ch.id === selected); row.tr.tabIndex = ch.id === selected ? 0 : -1;
      row.tr.setAttribute('aria-label', `${name}，${states[ch.probe]}${ch.id === selected ? '，当前频道' : ''}`);
      row.check.checked = ch.checked; row.check.setAttribute('aria-label', `勾选 ${name}`);
      text(row.name, name); row.name.title = `${name} · 双击或 F2 编辑`;
      const bitrate = m.bitrate?.replace(/\s*[（(]TS\s*接收[）)]/g, '').replace(/\s+(?=[kMGT]?b\/s\b)/g, '').trim();
      [ch.id, m.video || '—', m.resolution || '—', m.fps || '—', bitrate || '—', m.audioFull || m.audio || '—'].forEach((value, i) => { text(row.cells[i + 1], value); row.cells[i + 1].title = value; });
    }
    const count = session.channels.filter(ch => ch.checked).length;
    text($('counts'), `发现 ${session.channels.length} · 已勾选 ${count}`);
    renderSelection(count);
    $('empty').hidden = !!session.channels.length;
  }
  function beginEdit(id = selected) {
    const ch = session.channels.find(item => item.id === id);
    if (!ch || editing?.id === id) { editing?.input.focus(); return; }
    if (editing) finishEdit(true, false);
    pick(id);
    const input = element('input', 'name-editor'); input.type = 'text'; input.maxLength = 128;
    input.value = ch.userName ?? ch.metadata.name ?? ''; input.placeholder = '填写频道名称';
    input.setAttribute('aria-label', `编辑频道名称：${M.channelName(ch)}`);
    const row = rows.get(id); row.wrap.classList.add('editing'); row.wrap.append(input);
    editing = { id, input, composing: false };
    input.addEventListener('compositionstart', () => { if (editing?.input === input) editing.composing = true; });
    input.addEventListener('compositionend', () => { if (editing?.input === input) editing.composing = false; });
    input.addEventListener('keydown', event => {
      if (event.isComposing || event.keyCode === 229 || editing?.composing) return;
      if (event.key === 'Enter' || event.key === 'Escape') {
        event.preventDefault(); event.stopPropagation(); finishEdit(event.key === 'Enter', true);
      }
    });
    input.addEventListener('blur', () => { if (editing?.input === input) finishEdit(true, false); });
    input.focus({ preventScroll: true }); input.select();
    notify('编辑频道名称：Enter 或离开输入框确认，Esc 取消。空名称会保留原名。');
  }
  function finishEdit(commit, focus) {
    if (!editing) return;
    const edit = editing; editing = null;
    const ch = session.channels.find(item => item.id === edit.id), row = rows.get(edit.id);
    const name = M.cleanName(edit.input.value);
    if (commit && ch && name) {
      ch.userName = name;
      text($('sync-status'), '名称已同步到当前 M3U');
      notify(`「${name}」已更新到频道列表、详情和 M3U。已导出的文件需重新保存。`);
    } else notify(commit ? '名称为空，已保留原名称。' : '已取消编辑，频道名称没有改变。');
    edit.input.remove(); row?.wrap.classList.remove('editing'); render();
    if (focus) row?.tr.focus({ preventScroll: true });
  }
  function drawFrame(ch, shot) {
    const canvas = $('thumbnail'), ctx = canvas.getContext('2d');
    ctx.clearRect(0, 0, canvas.width, canvas.height);
    ctx.fillStyle = '#10263e'; ctx.fillRect(0, 0, 576, 324);
    const sd = M.resolutionTier(ch.metadata.resolution) === '576';
    const left = sd ? 72 : 0, width = sd ? 432 : 576;
    ctx.save(); ctx.beginPath(); ctx.rect(left, 0, width, 324); ctx.clip();
    const shade = (ch.sampleIndex * 18 + shot.sequence * 9) % 75;
    const sky = ctx.createLinearGradient(0, 0, 0, 324);
    sky.addColorStop(0, `hsl(${204 + shade}, 48%, 36%)`); sky.addColorStop(.6, '#adc7d8'); sky.addColorStop(1, '#dae1df');
    ctx.fillStyle = sky; ctx.fillRect(left, 0, width, 324);
    ctx.fillStyle = '#f7e4b4'; ctx.beginPath(); ctx.arc(left + width * .75, 92 + shot.sequence % 4 * 9, 29, 0, Math.PI * 2); ctx.fill();
    const mountain = (offset, color) => {
      ctx.beginPath(); ctx.moveTo(left, 324);
      for (let x = 0; x <= width + 60; x += 60) ctx.lineTo(left + x, 160 + offset + Math.sin(x / 65 + shot.sequence * .5) * 39);
      ctx.lineTo(left + width, 324); ctx.closePath(); ctx.fillStyle = color; ctx.fill();
    };
    mountain(12, '#72919f'); mountain(65, '#426976');
    ctx.fillStyle = '#173348b8'; ctx.fillRect(left, 256, width, 68);
    ctx.fillStyle = '#fff'; ctx.font = 'bold 24px "Microsoft YaHei", sans-serif'; ctx.fillText('山河之间', left + 22, 288);
    ctx.font = '14px "Microsoft YaHei", sans-serif'; ctx.fillStyle = '#c5d7e4'; ctx.fillText(`离线画面示意  /  FRAME ${String(shot.sequence).padStart(2, '0')}`, left + 22, 311);
    // Fictional logo stays inside the frame; user edits never alter the captured logo.
    const logo = (ch.fixture.name || '示例频道').replace('频道', '');
    ctx.fillStyle = '#fff'; ctx.font = 'bold 27px "Microsoft YaHei", sans-serif';
    ctx.shadowColor = '#183b5c'; ctx.shadowBlur = 3; ctx.fillText(logo, left + 24, 40); ctx.shadowBlur = 0;
    ctx.fillStyle = '#ebf4ff'; ctx.fillRect(left + 24, 48, 46, 4);
    ctx.font = '12px "Segoe UI", sans-serif'; ctx.fillText('HD · DEMO', left + 80, 54);
    ctx.restore(); canvas.dataset.frame = `${ch.id}:${shot.sequence}`;
  }
  function renderInspector() {
    const ch = current();
    text($('detail-name'), ch ? M.channelName(ch) : '尚未选择频道');
    text($('detail-address'), ch?.id ?? '发现频道后点击一行查看详情');
    const m = ch?.metadata ?? {};
    text($('detail-video'), [m.video, m.resolution, m.fps ? `${m.fps} fps` : ''].filter(Boolean).join(' · ') || '未知');
    text($('detail-audio'), m.audioFull || m.audio || '未知');
    text($('detail-provider'), `${m.provider || '未知'} / ${m.serviceId || '未知'}`);
    text($('detail-state'), ch ? states[ch.probe] : '待选择');
    text($('detail-note'), ch?.probe === 'timedout' ? '详情超时仍保留频道，可手动截图或稍后补全。示例状态不代表真实频道可用性。' : '截图用于辨认台标，完整保留画面比例。手动改名不修改服务商、节目号或地址。');
    const shot = shots.get(ch?.id), pending = shotJob?.id === ch?.id && !!ch;
    $('thumbnail').hidden = !shot; $('shot-placeholder').hidden = !!shot; $('shot-loader').hidden = !pending;
    $('shot-status').classList.toggle('error', errors.has(ch?.id));
    text($('shot-status'), pending ? '正在获取新画面（模拟）' : errors.get(ch?.id) || (shot ? shot.sequence === 0 ? '预置示意 · 点击截图换一帧' : `第 ${shot.sequence} 次截图 · ${shot.time}` : '未截图 · 手动点击获取'));
    if (shot && drawnKey !== `${ch.id}:${shot.sequence}`) { drawFrame(ch, shot); drawnKey = `${ch.id}:${shot.sequence}`; }
    text($('shot-size'), '最大 288 × 162 · 等比缩放');
  }
  function renderControls() {
    $('start').disabled = session.busy || !!shotJob;
    $('stop').disabled = !session.busy && !shotJob;
    $('probe').disabled = session.busy || !session.channels.some(ch => ch.checked && ch.probe !== 'complete') || !$('probe-enabled').checked;
    $('scan-fields').disabled = session.busy || !!shotJob; $('probe-fields').disabled = session.busy;
    $('rename').disabled = !current(); $('capture').disabled = !current() || !!shotJob;
    text($('capture').querySelector('span'), shotJob ? '截图中…' : shots.has(selected) ? '重新截图' : '截图');
  }
  function renderProgress() {
    text($('elapsed'), M.formatElapsed(session.clock.elapsed));
    $('scan-progress').value = session.scanned / session.total * 100;
    const counts = Object.fromEntries(Object.keys(states).map(state => [state, session.channels.filter(ch => ch.probe === state).length]));
    const description = { idle: '等待开始 · 当前为示例频道', scanning: `模拟扫描中 · ${session.scanned} / ${session.total} 个地址`, complete: `扫描完成 · ${session.total} / ${session.total} 个地址`, stopped: `扫描已停止 · ${session.scanned} / ${session.total} 个地址` };
    text($('scan-status'), description[session.phase]);
    text($('queue-status'), Object.entries(counts).filter(([, count]) => count).map(([state, count]) => `${states[state]} ${count}`).join(' · ').replace(/^/, '详情：') || '详情：等待发现频道');
    text($('timer-state'), session.phase === 'scanning' ? '计时中 · 演示扫描约 6 秒' : session.phase === 'idle' ? '开始即计时，扫描结束即停止' : `用时已冻结${session.busy ? ' · 详情继续探测' : ''}`);
  }
  function render() { renderRows(); renderProgress(); renderInspector(); renderOutput(); renderControls(); }
  function pump() {
    session.tick(); render();
    if (!session.busy) { clearInterval(tickTimer); tickTimer = null; }
  }
  function ensureTimer() { if (tickTimer === null) tickTimer = setInterval(pump, 100); }
  function cancelCapture() {
    if (!shotJob) return;
    clearTimeout(shotJob.timer); errors.set(shotJob.id, shots.has(shotJob.id) ? '截图已取消 · 保留上一张' : '截图已取消'); shotJob = null;
  }
  function capture() {
    const ch = current(); if (!ch || shotJob) return;
    const failed = failNext; failNext = false; $('fail-next').setAttribute('aria-pressed', 'false');
    errors.delete(ch.id);
    const job = { id: ch.id, timer: null };
    shotJob = job;
    job.timer = setTimeout(() => {
      if (shotJob !== job) return;
      shotJob = null;
      if (failed) { errors.set(ch.id, shots.has(ch.id) ? '模拟失败 · 保留上一张，可重试' : '模拟失败 · 可重新截图'); notify('本次模拟截图失败，频道和已有缩略图均保留，可再次点击截图。', true); }
      else {
        shotSequence += 1; shots.set(ch.id, { sequence: shotSequence, time: new Date().toLocaleTimeString('zh-CN', { hour12: false }) });
        notify(`已为「${M.channelName(ch)}」生成第 ${shotSequence} 次截图示意。只更新该频道，不代表真实取流成功。`);
      }
      renderInspector(); renderControls();
    }, 850);
    renderInspector(); renderControls();
  }
  function restore() {
    if (editing) finishEdit(false, false);
    clearInterval(tickTimer); tickTimer = null; cancelCapture();
    session.restore(); shots.clear(); errors.clear(); shotSequence = 0; drawnKey = ''; generatedAt = new Date(); failNext = false;
    $('fail-next').setAttribute('aria-pressed', 'false');
    resetSelection();
    const defaults = { 'start-ip': '239.49.0.0', 'end-ip': '239.49.0.255', port: '', interval: '3000', threads: '4', concurrency: '2', timeout: '8', directory: '.\\', filename: '', prefix: 'http://192.168.10.1:5140' };
    for (const [id, value] of Object.entries(defaults)) $(id).value = value;
    $('probe-enabled').checked = true; $('use-name').checked = true; $('adapter').selectedIndex = 0;
    document.querySelectorAll('[aria-invalid=true]').forEach(el => el.removeAttribute('aria-invalid'));
    // Drop row closures when replacing the fixture objects, preserving identity during normal updates.
    $('channel-rows').replaceChildren(); rows.clear(); selected = session.channels[0].id;
    shots.set(selected, { sequence: 0, time: '' });
    text($('sync-status'), '与勾选和频道名同步');
    render(); notify('先选中一行，试试截图或编辑频道名；下方 M3U 会同步变化。');
    $('table-scroll').scrollLeft = 0; $('playlist').scrollTop = 0;
  }
  $('start').addEventListener('click', () => {
    try {
      const config = readConfig(); if (!session.start(config)) return;
      shots.clear(); errors.clear(); drawnKey = ''; selected = null; generatedAt = new Date();
      $('channel-rows').replaceChildren(); rows.clear(); resetSelection();
      render(); ensureTimer(); notify('仅演示扫描流程，不访问网卡或组播网络。扫描用时按真实经过的时间递增。');
    } catch (error) { notify(error.message, true); }
  });
  $('stop').addEventListener('click', () => { session.stop(); cancelCapture(); clearInterval(tickTimer); tickTimer = null; render(); notify('已停止模拟任务。扫描用时冻结，现有频道、名称及截图保留。'); });
  $('probe').addEventListener('click', () => {
    try { if (session.retry(readConfig())) { ensureTimer(); render(); notify('仅补全已勾选且未完成的频道详情，不重启扫描计时。'); } } catch (error) { notify(error.message, true); }
  });
  $('probe-enabled').addEventListener('change', renderControls);
  $('select-all').addEventListener('change', () => {
    selectionMode = $('select-all').checked ? 'all' : 'none'; selectedTiers.clear(); setResolutionOpen(false); render();
    notify(selectionMode === 'all' ? '已全选所有频道，并清空分辨率勾选。' : '已取消全选，频道勾选已清空。');
  });
  $('resolution').addEventListener('click', () => setResolutionOpen($('resolution-panel').hidden));
  $('resolution').addEventListener('keydown', event => {
    if (event.key === 'ArrowDown' && !$('resolution').disabled) { event.preventDefault(); setResolutionOpen(true, true); }
  });
  $('resolution-picker').addEventListener('keydown', event => {
    if (event.key === 'Escape' && !$('resolution-panel').hidden) { event.preventDefault(); event.stopPropagation(); setResolutionOpen(false, true); }
  });
  for (const eventName of ['pointerdown', 'focusin']) document.addEventListener(eventName, event => {
    if (!$('resolution-picker').contains(event.target)) setResolutionOpen(false);
  });
  for (const option of resolutionOptions) option.addEventListener('change', () => {
    selectionMode = 'resolution';
    if (option.checked) selectedTiers.add(option.value); else selectedTiers.delete(option.value);
    $('select-all').checked = false; $('select-all').indeterminate = false;
    render();
    notify(selectedTiers.size ? `分辨率勾选已立即生效；当前选择 ${session.channels.filter(ch => ch.checked).length} 个频道，M3U 已同步。可继续勾选其他档位。` : '已取消最后一个分辨率，频道勾选及 M3U 条目已清空。');
  });
  $('rename').addEventListener('click', () => beginEdit()); $('capture').addEventListener('click', capture);
  $('fail-next').addEventListener('click', () => { failNext = !failNext; $('fail-next').setAttribute('aria-pressed', String(failNext)); notify(failNext ? '下一次手动截图将演示失败状态；不会自动开始截图。' : '已取消截图失败演示。'); });
  $('restore').addEventListener('click', restore);
  ['directory', 'filename', 'prefix', 'use-name'].forEach(id => $(id).addEventListener('input', renderOutput));
  $('auto-name').addEventListener('click', () => { generatedAt = new Date(); $('filename').value = ''; renderOutput(); notify('已恢复自动文件名。'); });
  $('browse').addEventListener('click', () => notify('目录选择为界面占位。此预览不打开本机文件夹选择器，也不读写目录；可直接编辑路径。'));
  $('export').addEventListener('click', () => {
    try { text($('export-target'), outputInfo().target); text($('export-count'), `将导出 ${session.channels.filter(ch => ch.checked).length} 个频道，使用当前 M3U 中的名称。`); $('export-dialog').showModal(); } catch (error) { notify(error.message, true); }
  });
  $('copy').addEventListener('click', async () => {
    try { await navigator.clipboard.writeText($('playlist').textContent); notify('M3U 预览已复制。'); }
    catch { const range = document.createRange(); range.selectNodeContents($('playlist')); const selection = window.getSelection(); selection.removeAllRanges(); selection.addRange(range); notify('浏览器不允许直接复制，已选中内容，可按 Ctrl+C。'); }
  });
  window.addEventListener('pagehide', () => { clearInterval(tickTimer); cancelCapture(); });
  restore();
})();
