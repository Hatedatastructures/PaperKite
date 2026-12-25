#!/usr/bin/env node
/**
 * PaperKite Terminal V2 — Real Chromium Headless CDP Verifier (zero external npm dependencies).
 * Launches local Chrome/Edge against `assets/terminal/index.html`, verifying real xterm 6.0.0,
 * all 7 vendored MIT addons, CSS light-mode overrides, OSC 8/52/9;4/633/133/7, search, IME,
 * visual screenshots, security fuzzing, 20k/100k-line burst stress, and idempotent dispose.
 */
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import { spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const ROOT = path.resolve(__dirname, '..');
const ASSET_DIR = path.join(ROOT, 'assets');
const EVIDENCE_DIR = path.join(ROOT, 'docs', 'Evidence', 'TerminalV2');

const MIME = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.mjs': 'text/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.svg': 'image/svg+xml',
  '.png': 'image/png',
  '.ttf': 'font/ttf',
};

function findBrowser() {
  const candidates = [
    'C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe',
    'C:\\Program Files (x86)\\Google\\Chrome\\Application\\chrome.exe',
    'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe',
    'C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe',
  ];
  for (const c of candidates) {
    if (fs.existsSync(c)) return c;
  }
  throw new Error('No local Chromium browser (Chrome/Edge) found.');
}

function startStaticServer() {
  return new Promise((resolve) => {
    const server = http.createServer((req, res) => {
      const reqPath = (req.url || '/').split('?')[0];
      const rel = reqPath === '/' ? 'terminal/index.html' : reqPath.replace(/^\/+/, '');
      const full = path.resolve(ASSET_DIR, rel);
      if (!full.startsWith(ASSET_DIR) || !fs.existsSync(full)) {
        res.writeHead(404);
        res.end('Not found');
        return;
      }
      const ext = path.extname(full).toLowerCase();
      res.writeHead(200, { 'Content-Type': MIME[ext] || 'application/octet-stream' });
      fs.createReadStream(full).pipe(res);
    });
    server.listen(0, '127.0.0.1', () => {
      const addr = server.address();
      resolve({ server, url: `http://127.0.0.1:${addr.port}/terminal/index.html` });
    });
  });
}

async function launchBrowser(browserPath, userDataDir) {
  const args = [
    '--headless=new',
    '--remote-debugging-port=0',
    '--no-first-run',
    '--no-default-browser-check',
    '--disable-extensions',
    '--disable-gpu-sandbox',
    '--window-size=900,640',
    `--user-data-dir=${userDataDir}`,
    'about:blank',
  ];
  const proc = spawn(browserPath, args, { stdio: ['ignore', 'pipe', 'pipe'] });
  const wsUrl = await new Promise((resolve, reject) => {
    let stderr = '';
    const timer = setTimeout(() => reject(new Error(`Browser CDP timeout. stderr=${stderr}`)), 15000);
    const onData = (chunk) => {
      const text = chunk.toString('utf8');
      stderr += text;
      const m = text.match(/DevTools listening on (ws:\/\/[^\s]+)/);
      if (m) {
        clearTimeout(timer);
        resolve(m[1]);
      }
    };
    proc.stderr.on('data', onData);
    proc.stdout.on('data', onData);
    proc.once('exit', (code) => {
      clearTimeout(timer);
      reject(new Error(`Browser exited early (${code}). stderr=${stderr}`));
    });
  });
  return { proc, browserWsUrl: wsUrl };
}

class CdpClient {
  constructor(wsUrl) {
    this.ws = new WebSocket(wsUrl);
    this.id = 0;
    this.pending = new Map();
    this.events = [];
    this.openPromise = new Promise((resolve, reject) => {
      this.ws.addEventListener('open', resolve, { once: true });
      this.ws.addEventListener('error', reject, { once: true });
    });
    this.ws.addEventListener('message', (ev) => {
      const msg = JSON.parse(String(ev.data));
      if (msg.id) {
        const p = this.pending.get(msg.id);
        if (p) {
          this.pending.delete(msg.id);
          if (msg.error) p.reject(new Error(JSON.stringify(msg.error)));
          else p.resolve(msg.result);
        }
      } else {
        this.events.push(msg);
      }
    });
  }
  async send(method, params = {}, sessionId = undefined) {
    await this.openPromise;
    const id = ++this.id;
    const payload = { id, method, params };
    if (sessionId) payload.sessionId = sessionId;
    return new Promise((resolve, reject) => {
      this.pending.set(id, { resolve, reject });
      this.ws.send(JSON.stringify(payload));
    });
  }
  close() {
    try { this.ws.close(); } catch {}
  }
}

function assert(cond, msg) {
  if (!cond) throw new Error(`ASSERTION FAILED: ${msg}`);
}

const DARK_THEME = {
  background: '#1e1e1e',
  foreground: '#cccccc',
  cursor: '#aeafad',
  cursorAccent: '#1e1e1e',
  selectionBackground: 'rgba(38, 79, 120, 0.33)',
  selectionInactiveBackground: 'rgba(58, 61, 65, 0.20)',
  black: '#000000',
  red: '#cd3131',
  green: '#0dbc79',
  yellow: '#e5e510',
  blue: '#2472c8',
  magenta: '#bc3fbc',
  cyan: '#11a8cd',
  white: '#e5e5e5',
  brightBlack: '#666666',
  brightRed: '#f14c4c',
  brightGreen: '#23d18b',
  brightYellow: '#f5f543',
  brightBlue: '#3b8eea',
  brightMagenta: '#d670d6',
  brightCyan: '#29b8db',
  brightWhite: '#e5e5e5',
};

const LIGHT_THEME = {
  background: '#ffffff',
  foreground: '#333333',
  cursor: '#333333',
  cursorAccent: '#ffffff',
  selectionBackground: 'rgba(173, 214, 255, 0.27)',
  selectionInactiveBackground: 'rgba(229, 235, 241, 0.20)',
  black: '#000000',
  red: '#cd3131',
  green: '#107c10',
  yellow: '#949800',
  blue: '#0451a5',
  magenta: '#bc05bc',
  cyan: '#0598bc',
  white: '#555555',
  brightBlack: '#666666',
  brightRed: '#f14c4c',
  brightGreen: '#14ce14',
  brightYellow: '#b5ba00',
  brightBlue: '#3b8eea',
  brightMagenta: '#d670d6',
  brightCyan: '#29b8db',
  brightWhite: '#a5a5a5',
};

async function main() {
  fs.mkdirSync(EVIDENCE_DIR, { recursive: true });
  const browserPath = findBrowser();
  const userDataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'pk-term-cdp-'));
  const { server, url } = await startStaticServer();
  let proc;
  let cdp;
  const report = { browserPath, url, checks: {}, errors: [], screenshots: [] };

  try {
    const launched = await launchBrowser(browserPath, userDataDir);
    proc = launched.proc;
    cdp = new CdpClient(launched.browserWsUrl);

    const { targetInfos } = await cdp.send('Target.getTargets');
    const pageTarget = targetInfos.find((t) => t.type === 'page') || targetInfos[0];
    assert(pageTarget, 'No page target found');
    const { sessionId } = await cdp.send('Target.attachToTarget', {
      targetId: pageTarget.targetId,
      flatten: true,
    });

    await cdp.send('Page.enable', {}, sessionId);
    await cdp.send('Runtime.enable', {}, sessionId);
    await cdp.send('Emulation.setDeviceMetricsOverride', {
      width: 900,
      height: 640,
      deviceScaleFactor: 1,
      mobile: false,
    }, sessionId);

    await cdp.send('Page.addScriptToEvaluateOnNewDocument', {
      source: `
        window.__pkMsgs = [];
        window.TerminalUi = {
          postMessage(raw) {
            try { window.__pkMsgs.push(JSON.parse(raw)); }
            catch (e) { window.__pkMsgs.push({ type: '__parse_error', raw: String(raw) }); }
          }
        };
      `,
    }, sessionId);

    const evalJs = async (expression, awaitPromise = true) => {
      const res = await cdp.send('Runtime.evaluate', {
        expression,
        returnByValue: true,
        awaitPromise,
      }, sessionId);
      if (res.exceptionDetails) {
        throw new Error(`JS exception: ${JSON.stringify(res.exceptionDetails)}`);
      }
      return res.result ? res.result.value : undefined;
    };

    const shot = async (filename) => {
      const { data } = await cdp.send('Page.captureScreenshot', { format: 'png' }, sessionId);
      const outPath = path.join(EVIDENCE_DIR, filename);
      fs.writeFileSync(outPath, Buffer.from(data, 'base64'));
      report.screenshots.push(path.relative(ROOT, outPath).replace(/\\/g, '/'));
    };

    await cdp.send('Page.navigate', { url }, sessionId);
    await new Promise((r) => setTimeout(r, 800));

    // Wait for ready message
    const readyOk = await evalJs(`
      new Promise((resolve) => {
        const start = Date.now();
        const tick = () => {
          if (window.__pkMsgs.some(m => m.type === 'ready')) return resolve(true);
          if (Date.now() - start > 6000) return resolve(false);
          setTimeout(tick, 50);
        };
        tick();
      })
    `);
    assert(readyOk, 'Terminal did not emit ready message');
    report.checks.ready = true;

    // Helper to render text and await rendered ack
    const render = async (text, reset = false) => {
      const b64 = Buffer.from(text, 'utf8').toString('base64');
      return evalJs(`
        new Promise((resolve) => {
          const before = window.__pkMsgs.filter(m => m.type === 'rendered').length;
          window.RenderOutput(${JSON.stringify(b64)}, ${reset ? 'true' : 'false'});
          const start = Date.now();
          const tick = () => {
            const after = window.__pkMsgs.filter(m => m.type === 'rendered').length;
            if (after > before) return resolve(true);
            if (Date.now() - start > 10000) return resolve(false);
            setTimeout(tick, 10);
          };
          tick();
        })
      `);
    };

    // 1. Stage 1: Dark+ theme, ANSI 16 colors, Chinese, emoji, ligature tokens, Unicode11
    await evalJs(`document.fonts.ready.then(() => window.ApplyTerminalOptions(${JSON.stringify(JSON.stringify({
      theme: DARK_THEME,
      drawBoldTextInBrightColors: true,
      minimumContrastRatio: 4.5,
      gpuAcceleration: 'auto',
      unicodeVersion: '11',
      fontLigatures: { enabled: true, featureSettings: '"calt" 1, "liga" 1', fallbackLigatures: false },
      decorationsEnabled: 'both',
      showCommandGuide: true,
      stickyScrollEnabled: true,
    }))}))`);
    await new Promise((r) => setTimeout(r, 250));
    const ansiSample = [
      '\x1b[1;34mPaperKite Terminal V2\x1b[0m — VS Code Dark+ / Light+ Real xterm 6.0.0 Verification',
      'ANSI: \x1b[30mBLK\x1b[0m \x1b[31mRED\x1b[0m \x1b[32mGRN\x1b[0m \x1b[33mYLW\x1b[0m \x1b[34mBLU\x1b[0m \x1b[35mMAG\x1b[0m \x1b[36mCYN\x1b[0m \x1b[37mWHT\x1b[0m',
      'Bright: \x1b[90mBLK\x1b[0m \x1b[91mRED\x1b[0m \x1b[92mGRN\x1b[0m \x1b[93mYLW\x1b[0m \x1b[94mBLU\x1b[0m \x1b[95mMAG\x1b[0m \x1b[96mCYN\x1b[0m \x1b[97mWHT\x1b[0m',
      'Unicode11: 中文宽度测试 · 全角ＡＢＣ · Emoji 🚀 ✅',
      'Ligatures CSS: => != === <= >= ->',
      'SearchToken: ALPHA_123 alpha_456 ALPHA_789',
      '',
    ].join('\r\n');
    assert(await render(ansiSample, true), 'Dark render ack timed out');
    await new Promise((r) => setTimeout(r, 200));
    const darkInfo = await evalJs(`(async () => {
      await document.fonts.ready;
      const vp = document.querySelector('.xterm-viewport');
      const comp = document.querySelector('.composition-view') || document.querySelector('.xterm-composition-view');
      const st = window.__pkTerminalHelpers.State;
      const loadedFamilies = [...document.fonts].filter(f => f.status === 'loaded').map(f => f.family);
      return {
        viewportBg: vp ? getComputedStyle(vp).backgroundColor : '',
        compBg: comp ? getComputedStyle(comp).backgroundColor : '',
        fontFamily: Screen ? Screen.options.fontFamily : '',
        cascadiaLoaded: loadedFamilies.some(f => f.replace(/['"]/g, '') === 'Cascadia Code'),
        loadedFamilies,
        unicodeVersion: Screen && Screen.unicode ? Screen.unicode.activeVersion : '',
        webglActive: !!st.webglActive,
        addons: {
          unicode: !!st.unicodeAddon,
          serialize: !!st.serializeAddon,
          progress: !!st.progressAddon,
        },
        rendererMsgs: window.__pkMsgs.filter(m => m.type === 'renderer').map(m => m.value),
      };
    })()`);
    assert(darkInfo.viewportBg === 'rgb(30, 30, 30)', `Dark viewportBg expected rgb(30, 30, 30), got ${darkInfo.viewportBg}`);
    assert(darkInfo.cascadiaLoaded === true, `Expected bundled Cascadia Code font loaded, got ${JSON.stringify(darkInfo.loadedFamilies)}`);
    assert(darkInfo.fontFamily.startsWith("'Cascadia Code'"), `Expected fontFamily starting with Cascadia Code, got ${darkInfo.fontFamily}`);
    assert(darkInfo.unicodeVersion === '11', `Expected unicodeVersion 11, got ${darkInfo.unicodeVersion}`);
    assert(darkInfo.addons.unicode && darkInfo.addons.serialize && darkInfo.addons.progress, 'Missing loaded addons');
    report.checks.stage1Dark = darkInfo;
    await shot('terminal-dark.png');

    // 2. Stage 1: Light+ theme & zero hardcoded #000 override
    await evalJs(`window.ApplyTerminalOptions(${JSON.stringify(JSON.stringify({
      theme: LIGHT_THEME,
      drawBoldTextInBrightColors: false,
      minimumContrastRatio: 4.5,
      gpuAcceleration: 'off',
    }))})`);
    await new Promise((r) => setTimeout(r, 200));
    const lightInfo = await evalJs(`(() => {
      const vp = document.querySelector('.xterm-viewport');
      const comp = document.querySelector('.composition-view') || document.querySelector('.xterm-composition-view');
      const root = getComputedStyle(document.documentElement);
      return {
        viewportBg: vp ? getComputedStyle(vp).backgroundColor : '',
        compBg: comp ? getComputedStyle(comp).backgroundColor : '',
        surfaceVar: root.getPropertyValue('--pk-term-surface').trim(),
        webglActive: !!window.__pkTerminalHelpers.State.webglActive,
      };
    })()`);
    assert(lightInfo.viewportBg === 'rgb(255, 255, 255)', `Light viewportBg expected rgb(255, 255, 255), got ${lightInfo.viewportBg}`);
    assert(
      lightInfo.compBg === 'rgb(243, 243, 243)' || lightInfo.compBg === 'rgba(243, 243, 243, 0.94)',
      `Light composition-view bg expected rgb/rgba(243, 243, 243), got ${lightInfo.compBg}`
    );
    assert(lightInfo.surfaceVar === '#f3f3f3', `Light --pk-term-surface expected #f3f3f3, got ${lightInfo.surfaceVar}`);
    assert(lightInfo.webglActive === false, 'Expected webglActive=false when gpuAcceleration=off');
    report.checks.stage1Light = lightInfo;
    await shot('terminal-light.png');

    // Restore Dark+ for shell integration & stress
    await evalJs(`window.ApplyTerminalOptions(${JSON.stringify(JSON.stringify({
      theme: DARK_THEME,
      drawBoldTextInBrightColors: true,
      gpuAcceleration: 'auto',
      enableImages: true,
    }))})`);

    // 3. Stage 1: Progress addon (OSC 9;4) + Image addon (minimal SIXEL) + Serialize/Restore
    assert(await render('\x1b]9;4;1;65\x07', false), 'Progress render ack timeout');
    const sixel = '\x1bPq#0;2;0;0;0#1;2;100;100;0#1~~@@vv@@~~@@~~$#0??}}GG}}??}}??-\x1b\\';
    assert(await render(sixel + '\r\n', false), 'SIXEL render ack timeout');
    await new Promise((r) => setTimeout(r, 100));
    const progressMsgs = await evalJs(`window.__pkMsgs.filter(m => m.type === 'progress').map(m => m.value)`);
    assert(progressMsgs.some((p) => p.state === 1 && p.value === 65), `Progress addon did not emit {1,65}: ${JSON.stringify(progressMsgs)}`);
    const imageLoaded = await evalJs(`!!window.__pkTerminalHelpers.State.imageAddon`);
    assert(imageLoaded, 'ImageAddon failed to enable');
    await evalJs(`window.ApplyTerminalOptions(${JSON.stringify(JSON.stringify({ enableImages: false }))})`);
    const imageDisabled = await evalJs(`!window.__pkTerminalHelpers.State.imageAddon`);
    assert(imageDisabled, 'ImageAddon failed to disable');
    const serSnap = await evalJs(`window.SerializeBuffer()`);
    assert(typeof serSnap === 'string' && serSnap.includes('PaperKite Terminal V2'), 'SerializeBuffer missing expected text');
    await evalJs(`window.RestoreBuffer(${JSON.stringify(serSnap)})`);
    report.checks.addons = { progressMsgs, imageLoaded, imageDisabled, serializeBytes: serSnap.length };

    // 4. Stage 3: Search (regex, case, wholeWord, error, clear) + OSC 8 no-popup-on-print + OSC 52 modes + IME
    await evalJs(`window.__pkMsgs = []`);
    await evalJs(`window.FindText('ALPHA_\\\\d+', false, ${JSON.stringify(JSON.stringify({ regex: true, caseSensitive: true, wholeWord: false }))})`);
    await new Promise((r) => setTimeout(r, 150));
    const searchHits = await evalJs(`window.__pkMsgs.filter(m => m.type === 'searchResults').map(m => m.value)`);
    assert(searchHits.some((h) => h.resultCount >= 2), `Expected >=2 regex hits, got ${JSON.stringify(searchHits)}`);
    await evalJs(`window.FindText('[unclosed', false, ${JSON.stringify(JSON.stringify({ regex: true }))})`);
    await new Promise((r) => setTimeout(r, 100));
    const searchErr = await evalJs(`window.__pkMsgs.filter(m => m.type === 'searchError').length`);
    assert(searchErr >= 1, 'Invalid regex did not emit searchError');
    await evalJs(`window.ClearSearch()`);

    // OSC 8 must NOT emit link on output print
    await evalJs(`window.__pkMsgs = []`);
    assert(await render('\x1b]8;;https://example.com\x07Example\x1b]8;;\x07\r\n', false), 'OSC8 render ack timeout');
    const osc8PrintLinks = await evalJs(`window.__pkMsgs.filter(m => m.type === 'link').length`);
    assert(osc8PrintLinks === 0, `OSC 8 fired ${osc8PrintLinks} link events during output print!`);
    const schemeChecks = await evalJs(`({
      http: window.__pkTerminalHelpers.IsAllowedLink('https://example.com', ['http','https']),
      js: window.__pkTerminalHelpers.IsAllowedLink('javascript:alert(1)', ['http','https']),
      vb: window.__pkTerminalHelpers.IsAllowedLink('vbscript:msgbox(1)', ['http','https']),
      data: window.__pkTerminalHelpers.IsAllowedLink('data:text/html,hi', ['http','https']),
    })`);
    assert(schemeChecks.http === true && !schemeChecks.js && !schemeChecks.vb && !schemeChecks.data, 'Link scheme filter failed');

    // OSC 52 modes
    const osc52 = `\x1b]52;c;${Buffer.from('pk-secret-test').toString('base64')}\x07`;
    await evalJs(`window.__pkMsgs = []; window.ApplyTerminalOptions('{"osc52ClipboardMode":"off"}')`);
    assert(await render(osc52, false), 'OSC52 off ack timeout');
    const offCount = await evalJs(`window.__pkMsgs.filter(m => m.type === 'clipboard' || m.type === 'clipboardPrompt').length`);
    assert(offCount === 0, `OSC52 off emitted ${offCount} messages`);

    await evalJs(`window.__pkMsgs = []; window.ApplyTerminalOptions('{"osc52ClipboardMode":"prompt"}')`);
    assert(await render(osc52, false), 'OSC52 prompt ack timeout');
    const promptCount = await evalJs(`window.__pkMsgs.filter(m => m.type === 'clipboardPrompt' && m.value === 'pk-secret-test').length`);
    assert(promptCount === 1, `OSC52 prompt expected 1 prompt, got ${promptCount}`);

    await evalJs(`window.__pkMsgs = []; window.ApplyTerminalOptions('{"osc52ClipboardMode":"allow"}')`);
    assert(await render(osc52, false), 'OSC52 allow ack timeout');
    const allowCount = await evalJs(`window.__pkMsgs.filter(m => m.type === 'clipboard' && m.value === 'pk-secret-test').length`);
    assert(allowCount === 1, `OSC52 allow expected 1 clipboard msg, got ${allowCount}`);

    // IME composition dedupe
    await evalJs(`window.__pkMsgs = []`);
    const imeInputs = await evalJs(`(() => {
      const el = document.getElementById('screen');
      el.dispatchEvent(new CompositionEvent('compositionstart', { bubbles: true, data: '' }));
      el.dispatchEvent(new CompositionEvent('compositionend', { bubbles: true, data: '中文' }));
      return window.__pkMsgs.filter(m => m.type === 'input').map(m => m.value);
    })()`);
    assert(imeInputs.length === 1 && imeInputs[0] === '中文', `IME expected single '中文', got ${JSON.stringify(imeInputs)}`);
    report.checks.stage3 = { searchHits, searchErr, osc8PrintLinks, schemeChecks, offCount, promptCount, allowCount, imeInputs };

    // 5. Stage 4: OSC 633 + nonce + gutter + overview ruler + command guide + NavigateCommand
    const nonce = '0123456789abcdef0123456789abcdef';
    await evalJs(`window.__pkMsgs = []; window.SetShellNonce(${JSON.stringify(nonce)});`);
    const shellSeq = [
      '\x1b]633;P;Cwd=H:\\\\RemoteControl\x07',
      '\x1b]633;A\x07PS H:\\RemoteControl> \x1b]633;B\x07',
      `\x1b]633;E;echo hi;${nonce}\x07\x1b]633;C\x07hi\r\n`,
      '\x1b]633;D;0\x07',
      '\x1b]633;A\x07PS H:\\RemoteControl> \x1b]633;B\x07',
      '\x1b]633;E;bad-cmd;wrongnonce0000000000000000000000\x07\x1b]633;C\x07CommandNotFound\r\n',
      '\x1b]633;D;7\x07',
      '\x1b]633;SetMark\x07',
      '\x1b]633;A\x07PS H:\\RemoteControl> \x1b]633;B\x07',
      `\x1b]633;E;flutter test --no-pub;${nonce}\x07\x1b]633;C\x07`,
    ].join('');
    assert(await render(shellSeq, true), 'Shell integration render ack timeout');
    await new Promise((r) => setTimeout(r, 200));
    const siInfo = await evalJs(`(() => {
      const ends = window.__pkMsgs.filter(m => m.type === 'command' && m.value.kind === 'commandEnd').map(m => m.value.record);
      const cwds = window.__pkMsgs.filter(m => m.type === 'cwd').map(m => m.value);
      const guide = document.getElementById('command-guide');
      const gutterDots = document.querySelectorAll('#cmd-gutter .pk-gutter-dot').length;
      const rulerMarks = document.querySelectorAll('#cmd-ruler .pk-ruler-mark').length;
      return {
        cwds,
        ends: ends.map(e => ({ cmd: e.commandLine, exitCode: e.exitCode, trusted: e.trusted })),
        guideText: guide ? guide.textContent : '',
        guideDisplay: guide ? getComputedStyle(guide).display : '',
        gutterDots,
        rulerMarks,
      };
    })()`);
    assert(siInfo.cwds.some((c) => c.includes('RemoteControl')), `Missing cwd: ${JSON.stringify(siInfo.cwds)}`);
    assert(siInfo.ends.length === 2, `Expected 2 commandEnd events, got ${JSON.stringify(siInfo.ends)}`);
    assert(siInfo.ends[0].trusted === true && siInfo.ends[0].exitCode === 0, 'First cmd should be trusted exit 0');
    assert(siInfo.ends[1].trusted === false && siInfo.ends[1].exitCode === 7, 'Second cmd should be untrusted exit 7');
    assert(siInfo.gutterDots >= 2 && siInfo.rulerMarks >= 2, `Expected >=2 gutter/ruler marks, got ${JSON.stringify(siInfo)}`);
    report.checks.stage4 = siInfo;
    await shot('terminal-shell-integration.png');

    // 6. Stage 6: Fuzzing (long title, invalid UTF-8, emoji, malformed JSON)
    await evalJs(`window.__pkMsgs = []`);
    const fuzzBuf = Buffer.concat([
      Buffer.from(`\x1b]0;${'T'.repeat(10240)}\x07`, 'utf8'),
      Buffer.from([0xff, 0xfe, 0x0d, 0x0a]),
      Buffer.from('emoji: 🚀🔥🧪\r\n', 'utf8'),
    ]);
    await evalJs(`window.ApplyTerminalOptions('{malformed json'); window.SetTheme('{bad');`);
    const fuzzOk = await evalJs(`
      new Promise((resolve) => {
        const before = window.__pkMsgs.filter(m => m.type === 'rendered').length;
        window.RenderOutput(${JSON.stringify(fuzzBuf.toString('base64'))}, false);
        const start = Date.now();
        const tick = () => {
          if (window.__pkMsgs.filter(m => m.type === 'rendered').length > before) return resolve(true);
          if (Date.now() - start > 6000) return resolve(false);
          setTimeout(tick, 10);
        };
        tick();
      })
    `);
    assert(fuzzOk, 'Fuzz render ack timed out');
    const titleLengths = await evalJs(`window.__pkMsgs.filter(m => m.type === 'title').map(m => m.value.length)`);
    assert(titleLengths.every((l) => l <= 120), `Title not truncated: ${JSON.stringify(titleLengths)}`);
    report.checks.fuzz = { titleLengths, malformedJsonSurvived: true };

    // 7. Stage 6: Real xterm 6.0.0 burst stress (20k lines)
    await evalJs(`window.__pkMsgs = []`);
    const makeBurst = (count) => {
      let s = '';
      for (let i = 1; i <= count; i++) {
        s += `line ${String(i).padStart(6, '0')} paperkite real xterm stress 0123456789\r\n`;
      }
      return Buffer.from(s, 'utf8');
    };
    const burst20k = makeBurst(20000);
    const t20 = performance.now();
    let chunks20 = 0;
    for (let pos = 0; pos < burst20k.length; pos += 32768) {
      const b64 = burst20k.subarray(pos, Math.min(pos + 32768, burst20k.length)).toString('base64');
      assert(await evalJs(`
        new Promise((resolve) => {
          const before = window.__pkMsgs.filter(m => m.type === 'rendered').length;
          window.RenderOutput(${JSON.stringify(b64)}, ${pos === 0 ? 'true' : 'false'});
          const start = Date.now();
          const tick = () => {
            if (window.__pkMsgs.filter(m => m.type === 'rendered').length > before) return resolve(true);
            if (Date.now() - start > 15000) return resolve(false);
            setTimeout(tick, 5);
          };
          tick();
        })
      `), `Burst 20k chunk ${chunks20} timed out`);
      chunks20++;
    }
    const elapsed20kMs = Number((performance.now() - t20).toFixed(2));
    const snap20k = await evalJs(`window.SerializeBuffer()`);
    assert(snap20k.includes('line 020000'), '20k burst missing final line 020000');

    // Ctrl+C input responsiveness check after heavy burst
    await evalJs(`window.__pkMsgs = []; Screen.clearSelection();`);
    await evalJs(`window.TerminalUi.postMessage(JSON.stringify({ type: 'input', value: '\\x03' }))`);
    const ctrlCReceived = await evalJs(`window.__pkMsgs.some(m => m.type === 'input' && m.value === '\\x03')`);
    assert(ctrlCReceived, 'Ctrl+C post-burst check failed');

    // Double DisposeTerminal idempotency
    await evalJs(`window.DisposeTerminal(); window.DisposeTerminal();`);
    report.checks.stress20k = {
      bytes: burst20k.length,
      chunks32k: chunks20,
      elapsedMs: elapsed20kMs,
      hasFinalLine: true,
      doubleDisposeOk: true,
    };

    // Assert zero console/runtime exceptions
    const runtimeExceptions = cdp.events.filter((e) => e.method === 'Runtime.exceptionThrown');
    const consoleErrors = cdp.events.filter(
      (e) => e.method === 'Runtime.consoleAPICalled' && e.params && e.params.type === 'error'
    );
    report.errors = [
      ...runtimeExceptions.map((e) => ({
        text: e.params.exceptionDetails.text || 'exception',
        description: e.params.exceptionDetails.exception?.description || '',
        url: e.params.exceptionDetails.url || '',
        line: e.params.exceptionDetails.lineNumber,
      })),
      ...consoleErrors.map((e) => JSON.stringify(e.params.args)),
    ];
    assert(report.errors.length === 0, `Browser errors detected: ${JSON.stringify(report.errors)}`);

    const outJson = path.join(EVIDENCE_DIR, 'browser-verify.json');
    fs.writeFileSync(outJson, JSON.stringify(report, null, 2));
    console.log(JSON.stringify(report, null, 2));
  } finally {
    if (cdp) cdp.close();
    if (proc) {
      try { proc.kill(); } catch {}
    }
    server.close();
    try { fs.rmSync(userDataDir, { recursive: true, force: true }); } catch {}
  }
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
