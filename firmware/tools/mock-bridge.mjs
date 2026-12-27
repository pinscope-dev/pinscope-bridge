// A pretend bridge for working on the web page without a board:
//   node firmware/tools/mock-bridge.mjs [port]      then open http://localhost:8098
// It serves main/web/index.html and answers the same API and WebSocket as the
// firmware, with a made-up ESP32 target that boots, logs and answers commands.
// TARGET=linux shows the console of a made-up Linux gateway instead (for pictures).
// Needs the "ws" package (npm i ws, or NODE_PATH pointing at a node_modules with it).
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const require = createRequire(import.meta.url);
let WebSocketServer;
for (const p of ['ws', process.env.WS_PATH].filter(Boolean)) {
  try { ({ WebSocketServer } = require(p)); break; } catch { /* next */ }
}
if (!WebSocketServer) { console.error('needs the ws package: npm i ws (or WS_PATH=/path/to/node_modules/ws)'); process.exit(1); }

const PORT = +process.argv[2] || 8098;
const PAGE = path.join(here, '../main/web/index.html');
const t0 = Date.now();
const now = () => Date.now() - t0;

const S = { ssid: 'Workshop', name: 'Bridge 3F2A', has_key: true, has_pin: false, baud: 115200, data_bits: 8, parity: 0, stop_bits: 1,
  line_end: 3, pwr_active_high: true, pwr_boot: 1, kind: 4, rst_wired: true, pwr_wired: true, rst_ms: 100, cycle_ms: 1000, usb_mirror: true, forward: true, brightness: 30,
  gpio_mode: [0, 1], gpio_out: [0, 1] };
const st = { rx: 0, tx: 0, lines: 0, rate: 0, last: 0, power: true, holding: false, detecting: false };
const events = [];
let macros = [{ n: 'Version', c: 'version', le: 3 }, { n: 'Heap', c: 'heap', le: 3 }, { n: 'Reboot', c: 'restart', le: 3 }];
const history = [];
let histBytes = 0;
const clients = new Set();
let rateAcc = 0;

function rec(data, sent) {
  const b = Buffer.from(data);
  const h = Buffer.alloc(6);
  h.writeUInt32LE(now() >>> 0, 0);
  h.writeUInt16LE(b.length | (sent ? 0x8000 : 0), 4);
  return Buffer.concat([h, b]);
}
function out(text, sent = false) {
  if (!sent && (!st.power || st.holding || st.mute)) return;
  const r = rec(text, sent);
  history.push(r); histBytes += r.length;
  while (histBytes > 24576) histBytes -= history.shift().length;
  if (!sent) { st.rx += Buffer.byteLength(text); st.last = now(); rateAcc += Buffer.byteLength(text); st.lines += (text.match(/\n/g) || []).length; }
  for (const c of clients) c.send(r);
}
const json = (o) => { const s = JSON.stringify(o); for (const c of clients) c.send(s); };
function event(what, who = '127.0.0.1') { const e = { t: now(), what, who }; events.push(e); if (events.length > 24) events.shift(); json({ ev: 'event', ...e }); }

const C = { g: '\x1b[0;32m', y: '\x1b[0;33m', r: '\x1b[0;31m', x: '\x1b[0m' };
const ms = () => String(now() % 100000).padStart(5, ' ');
const I = (tag, m) => `${C.g}I (${ms()}) ${tag}: ${m}${C.x}\r\n`;
const W = (tag, m) => `${C.y}W (${ms()}) ${tag}: ${m}${C.x}\r\n`;
const E = (tag, m) => `${C.r}E (${ms()}) ${tag}: ${m}${C.x}\r\n`;

const LINUX = process.env.TARGET === 'linux';
if (LINUX) {
  S.kind = 1; S.name = 'gateway-07'; S.rst_wired = true;
  macros = [{ n: 'Uptime', c: 'uptime', le: 3 }, { n: 'Disk', c: 'df -h', le: 3 }, { n: 'Network', c: 'ip addr', le: 3 }];
}
function bootLinux() {
  const k = (s, m) => `[${s.toFixed(6).padStart(12)}] ${m}\r\n`;
  const ok = (m) => `[  ${C.g}OK${C.x}  ] ${m}\r\n`;
  const lines = [
    '\r\nU-Boot 2025.10 (Nov 04 2026)\r\nDRAM:  1 GiB\r\nMMC:   mmc@7e340000: 0\r\n',
    'Hit any key to stop autoboot:  0\r\nStarting kernel ...\r\n\r\n',
    k(0, 'Booting Linux on physical CPU 0x0'), k(0, 'Linux version 6.12.58 (build@gateway) #1 SMP PREEMPT'),
    k(0.412087, 'mmc0: new high speed SDHC card at address 0001'), k(1.034551, 'EXT4-fs (mmcblk0p2): recovery complete'),
    k(1.041206, 'EXT4-fs (mmcblk0p2): mounted filesystem, ordered data mode'), k(1.688340, 'systemd[1]: Hostname set to <gateway-07>.'),
    ok('Started Journal Service.'), ok('Mounted /data.'), ok('Started Modbus collector.'),
    k(6.220914, 'eth0: Link is Down'),
    `[${C.r}FAILED${C.x}] Failed to start Wait for Network to be Configured.\r\n`,
    ok('Reached target Multi-User System.'),
    '\r\ngateway-07 login: ',
  ];
  lines.forEach((l, i) => setTimeout(() => out(l), 120 + i * 90));
}

function boot() {
  if (LINUX) return bootLinux();
  const lines = [
    'ESP-ROM:esp32s3-20210327\r\nBuild:Mar 27 2021\r\nrst:0x1 (POWERON),boot:0x8 (SPI_FAST_FLASH_BOOT)\r\n',
    'SPIWP:0xee\r\nmode:DIO, clock div:1\r\nload:0x3fce2810,len:0x178c\r\nentry 0x403c8930\r\n',
    I('boot', 'ESP-IDF v5.4.1 2nd stage bootloader'),
    I('boot', 'Loaded app from partition at offset 0x10000'),
    I('cpu_start', 'Pro cpu start user code'),
    I('app_init', 'Project name:     greenhouse-ctrl'),
    I('app_init', 'App version:      2.3.1'),
    I('wifi', 'connecting to "greenhouse-net"'),
    I('wifi', 'connected, rssi -61, ip 10.0.4.23'),
    I('sensor', 'SHT40 found at 0x44'),
    'greenhouse> ',
  ];
  lines.forEach((l, i) => setTimeout(() => out(l), 120 + i * 90));
}

const cmds = {
  help: 'commands: help, version, heap, status, restart, valve <on|off>\r\n',
  version: 'greenhouse-ctrl 2.3.1 (esp-idf v5.4.1, built Dec 10 2026)\r\n',
  heap: () => `free heap: ${180000 + Math.floor(Math.random() * 9000)} bytes, min ${171204}\r\n`,
  status: () => `uptime ${Math.floor(now() / 1000)} s, temp 23.${Math.floor(Math.random() * 9)} C, rh 61 %, valve closed\r\n`,
};
let lineBuf = '';
function fromHost(buf, who) {
  st.tx += buf.length;
  out(buf, true);
  if (!st.power || st.holding) return;
  for (const ch of buf.toString('latin1')) {
    if (ch === '\x03') { out('^C\r\ngreenhouse> '); lineBuf = ''; continue; }
    if (ch === '\r' || ch === '\n') {
      const c = lineBuf.trim(); lineBuf = '';
      if (ch === '\n' && c === '') continue;
      out('\r\n');
      if (c === 'restart') { out('Restarting...\r\n'); setTimeout(boot, 400); continue; }
      const r = cmds[c.split(' ')[0]];
      if (c) out(r ? (typeof r === 'function' ? r() : r) : `unknown command: ${c}\r\n`);
      out('greenhouse> ');
    } else if (ch === '\x7f') { if (lineBuf) { lineBuf = lineBuf.slice(0, -1); out('\b \b'); } }
    else { lineBuf += ch; out(ch); }
  }
}

setInterval(() => {
  if (LINUX) return;
  const r = Math.random();
  if (r < 0.55) out(I('sensor', `t=23.${Math.floor(Math.random() * 9)} rh=${60 + Math.floor(Math.random() * 4)}%`));
  else if (r < 0.75) out(I('mqtt', 'published 3 values'));
  else if (r < 0.88) out(W('wifi', 'beacon timeout, retrying'));
  else if (r < 0.94) out(E('mqtt', 'publish failed: -1 (connection reset)'));
}, 1700);

setInterval(() => {
  st.rate = rateAcc; rateAcc = 0;
  json({ ev: 'status', ...status() });
}, 1000);

// Wi-Fi joining from the wizard (pass "wrong" fails); ?nokey shows it without a project key.
let net = { wifi: true, ip: '10.0.4.40', hotspot: false, trying: false, err: '' };
function status() {
  return { now: now(), rx: st.rx, tx: st.tx, lines: st.lines, rate: st.rate, silent: st.last ? now() - st.last : -1,
    power: st.power, holding: st.holding, detecting: st.detecting, dropped: 0, baud: S.baud, gpio: [1, S.gpio_out[1]],
    wifi: net.wifi, rssi: -58, ip: net.ip, host: 'bridge-3f2a', hotspot: net.hotspot, trying: net.trying, wifi_err: net.err,
    pinscope: S.has_key === false ? 'off' : 'online', url: 'https://bridge-3f2a.pinscope.dev', heap: 168432, viewers: clients.size };
}

const body = (req) => new Promise((res) => { const c = []; req.on('data', (d) => c.push(d)); req.on('end', () => res(Buffer.concat(c))); });
const send = (res, o, code = 200) => { res.writeHead(code, { 'content-type': 'application/json' }); res.end(JSON.stringify(o)); };

const server = http.createServer(async (req, res) => {
  const url = new URL(req.url, 'http://x');
  const b = req.method === 'POST' ? await body(req) : null;
  const j = () => { try { return JSON.parse(b.toString()); } catch { return {}; } };
  const font = /^\/fonts\/(plex-[a-z]+-\d+\.woff2)$/.exec(url.pathname);
  if (font) {
    res.writeHead(200, { 'content-type': 'font/woff2' });
    return res.end(fs.readFileSync(path.join(path.dirname(PAGE), 'fonts', font[1])));
  }
  switch (url.pathname) {
    case '/': case '/index.html':
      res.writeHead(200, { 'content-type': 'text/html; charset=utf-8', 'cache-control': 'no-cache' });
      return res.end(fs.readFileSync(PAGE));
    case '/api/state':
    { // open http://localhost:8098/?setup or /?nokey: the page's address arrives as the referer
      const page = new URL(req.headers.referer || 'http://x/');
      if (page.searchParams.has('nokey')) S.has_key = false;
      // /?nodevice: nothing wired; the first check fails, the second one finds the device
      if (page.searchParams.has('nodevice') && st.mute === undefined) { Object.assign(S, { kind: 0, pwr_wired: false }); st.mute = true; st.rx = 0; st.last = 0; history.length = 0; histBytes = 0; }
      if (page.searchParams.has('setup') && !net.trying && !net.hotspot) net = { wifi: false, ip: '', hotspot: true, trying: false, err: '' };
      url.searchParams.set('setup', page.searchParams.has('setup') && !net.trying ? '1' : '');
      if (!url.searchParams.get('setup')) url.searchParams.delete('setup');
    }
      return send(res, { settings: S, status: status(), events, authed: true,
        device: { product: 'Pinscope Bridge', board: 'v0.2', firmware: '0.1.0', idf: 'v5.5.3', sdk: '0.3.0', host: 'bridge-3f2a', hotspot_name: 'Pinscope-Bridge-3F2A', setup: url.searchParams.has('setup') } });
    case '/api/settings': {
      const o = j();
      for (const k of Object.keys(o)) if (k in S && k !== 'has_pin') S[k] = o[k];
      if ('pin' in o) { S.has_pin = !!o.pin; event(o.pin ? 'control PIN set' : 'control PIN removed'); }
      else event(o.baud ? `baud ${o.baud}` : 'settings changed');
      json({ ev: 'settings' });
      return send(res, { ok: true });
    }
    case '/api/action': {
      const a = j().do;
      if (a === 'reset') { event('reset'); st.holding = true; setTimeout(() => { st.holding = false; boot(); }, S.rst_ms); }
      else if (a === 'boot') { event('reset into bootloader'); setTimeout(() => out('ESP-ROM:esp32s3-20210327\r\nrst:0x1 (POWERON),boot:0x0 (DOWNLOAD(USB/UART0))\r\nwaiting for download\r\n'), 200); }
      else if (a === 'power_on') { st.power = true; event('power on'); boot(); }
      else if (a === 'power_off') { st.power = false; event('power off'); }
      else if (a === 'power_cycle') { event('power cycle'); st.power = false; setTimeout(() => { st.power = true; boot(); }, S.cycle_ms); }
      else if (a === 'hold') { st.holding = true; event('reset held'); }
      else if (a === 'release') { st.holding = false; event('reset released'); boot(); }
      else if (a === 'detect') {
        st.detecting = true;
        const rates = [115200, 9600, 74880, 57600, 230400];
        rates.forEach((r, i) => setTimeout(() => json({ ev: 'detect', state: 'try', baud: r, step: i + 1, of: 14, pass: 1 }), i * 350));
        if (st.mute && !st.tried) { st.tried = true; setTimeout(() => { st.detecting = false; event('baud not detected: no readable output'); json({ ev: 'detect', state: 'done', baud: S.baud, found: false }); }, 1900); return send(res, { ok: true }); }
        if (st.mute) { st.mute = false; setTimeout(boot, 1900); }
        setTimeout(() => { st.detecting = false; S.baud = 115200; event('baud detected: 115200 (100% text)'); json({ ev: 'detect', state: 'done', baud: 115200, found: true }); json({ ev: 'settings' }); }, 1900);
      } else if (a === 'restart') event('bridge restart');
      else if (a === 'hotspot') event('setup hotspot on', 'button');
      return send(res, { ok: true });
    }
    case '/api/send': fromHost(b, '127.0.0.1'); return send(res, { sent: b.length });
    case '/api/scan':
      return setTimeout(() => send(res, [{ ssid: 'Workshop', rssi: -48, open: false }, { ssid: 'greenhouse-net', rssi: -63, open: false }, { ssid: 'Guest', rssi: -77, open: true }]), 900);
    case '/api/wifi': {
      const o = j();
      if (!o.test) { event('network settings saved, restarting'); return send(res, { ok: true }); }
      event('network saved, joining');
      net = { wifi: false, ip: '', hotspot: true, trying: true, err: '' };
      setTimeout(() => { if (o.pass === 'wrong') net.err = 'password'; else Object.assign(net, { wifi: true, ip: '10.0.4.57' }); }, 3000);
      return send(res, { ok: true, testing: true });
    }
    case '/api/macros':
      if (req.method === 'POST') { macros = j(); json({ ev: 'macros' }); return send(res, { ok: true }); }
      return send(res, macros);
  }
  res.writeHead(404); res.end('not found');
});

const wss = new WebSocketServer({ server, path: '/ws' });
wss.on('connection', (c) => {
  clients.add(c);
  c.send(JSON.stringify({ ev: 'hello', now: now(), history: histBytes }));
  if (history.length) c.send(Buffer.concat(history));
  c.on('message', (d, isBinary) => { if (isBinary) fromHost(Buffer.from(d), 'ws'); else { /* auth: always ok here */ c.send(JSON.stringify({ ev: 'auth', ok: true })); } });
  c.on('close', () => clients.delete(c));
});
server.listen(PORT, '127.0.0.1', () => { console.log(`mock bridge on http://localhost:${PORT}`); boot(); event('bridge started', ''); });
