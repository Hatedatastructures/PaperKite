'use strict';
const Test = require('node:test');
const Assert = require('node:assert/strict');
const Fs = require('node:fs');
const Path = require('node:path');
const Vm = require('node:vm');

const SiSource = Fs.readFileSync(
  Path.resolve(__dirname, '../../../../assets/terminal/shellIntegration.js'),
  'utf8',
);
const TermSource = Fs.readFileSync(
  Path.resolve(__dirname, '../../../../assets/terminal/terminal.js'),
  'utf8',
);

function MakeKernelFixture(Opts = {}) {
  const Messages = [];
  const CssVars = {};
  const OscHandlers = {};
  const ScreenListeners = {};
  const Events = [];
  let WebglDisposed = false;
  let ContextLossCb = null;
  let SearchCleared = 0;

  class ByteArray extends Uint8Array {
    static fromBase64 = (V) => new ByteArray(Buffer.from(V, 'base64'));
  }

  class MockTerminal {
    constructor(Init) {
      this.options = Object.assign({}, Init);
      this.cols = 80;
      this.rows = 24;
      this.unicode = { activeVersion: '6' };
      this.buffer = { active: { baseY: 0, viewportY: 0, cursorY: 0, getLine: () => null } };
      this.parser = {
        registerOscHandler(Code, Fn) {
          OscHandlers[Code] = Fn;
        },
      };
    }
    loadAddon() {}
    open() {}
    onData(Fn) { ScreenListeners.data = Fn; }
    onResize(Fn) { ScreenListeners.resize = Fn; }
    onTitleChange(Fn) { ScreenListeners.title = Fn; }
    onBell(Fn) { ScreenListeners.bell = Fn; }
    onSelectionChange(Fn) { ScreenListeners.selection = Fn; }
    onBinary(Fn) { ScreenListeners.binary = Fn; }
    onScroll(Fn) { ScreenListeners.scroll = Fn; }
    refresh() { Events.push('refresh'); }
    focus() { Events.push('focus'); }
    reset() { Events.push('reset'); }
    write(D, Cb) { Events.push({ write: D }); if (Cb) Cb(); }
    getSelection() { return Opts.selection || ''; }
    clearSelection() { Events.push('clearSelection'); }
    registerLinkProvider() {}
    registerMarker() { return { line: this.buffer.active.baseY + this.buffer.active.cursorY, dispose() {} }; }
    attachCustomKeyEventHandler(Fn) { ScreenListeners.key = Fn; }
    scrollToLine(L) { Events.push({ scrollToLine: L }); }
    dispose() { Events.push('dispose'); }
  }

  class MockWebgl {
    onContextLoss(Cb) { ContextLossCb = Cb; }
    dispose() { WebglDisposed = true; }
  }

  const DocStyle = {
    setProperty(K, V) { CssVars[K] = V; },
    backgroundColor: '',
  };
  const WrapEl = {
    classList: { add() {}, remove() {} },
    style: {},
  };
  const ScreenEl = {
    clientHeight: 480,
    listeners: {},
    addEventListener(Name, Fn) { this.listeners[Name] = Fn; },
  };
  const Window = {
    addEventListener() {},
    visualViewport: { addEventListener() {} },
  };

  const Ctx = {
    Uint8Array: ByteArray,
    atob,
    TextDecoder,
    setTimeout,
    clearTimeout,
    window: Window,
    console,
    TerminalUi: { postMessage: M => Messages.push(JSON.parse(M)) },
    Terminal: MockTerminal,
    document: {
      documentElement: { style: DocStyle },
      body: { style: { backgroundColor: '' } },
      getElementById: (Id) => (Id === 'wrap' ? WrapEl : ScreenEl),
      createElement: () => ({ className: '', style: {}, addEventListener() {}, appendChild() {} }),
    },
    FitAddon: { FitAddon: class { fit() {} } },
    SearchAddon: {
      SearchAddon: class {
        findNext() { return true; }
        findPrevious() { return true; }
        clearDecorations() { SearchCleared++; }
        clearActiveDecoration() {}
        onDidChangeResults(Fn) { ScreenListeners.searchResults = Fn; }
      },
    },
    WebglAddon: { WebglAddon: MockWebgl },
    Unicode11Addon: { Unicode11Addon: class {} },
    WebLinksAddon: { WebLinksAddon: class {} },
    SerializeAddon: { SerializeAddon: class { serialize() { return 'SNAP'; } } },
    ProgressAddon: { ProgressAddon: class { onChange(Fn) { ScreenListeners.progress = Fn; } } },
    ResizeObserver: class { observe() {} disconnect() {} },
  };
  Vm.runInNewContext(SiSource, Ctx);
  Vm.runInNewContext(TermSource, Ctx);
  return {
    Window,
    Messages,
    CssVars,
    OscHandlers,
    ScreenListeners,
    ScreenEl,
    Events,
    triggerContextLoss: () => ContextLossCb && ContextLossCb(),
    isWebglDisposed: () => WebglDisposed,
    searchCleared: () => SearchCleared,
  };
}

Test('WebGL context loss disposes addon and falls back to DOM without throwing', () => {
  const F = MakeKernelFixture();
  Assert.ok(F.Messages.some(M => M.type === 'renderer' && M.value === 'webgl'));
  F.triggerContextLoss();
  Assert.equal(F.isWebglDisposed(), true);
  Assert.ok(F.Messages.some(M => M.type === 'renderer' && M.value === 'dom-fallback'));
});

Test('SetTheme updates CSS variables for Light mode (no hardcoded #000)', () => {
  const F = MakeKernelFixture();
  F.Window.SetTheme(JSON.stringify({ background: '#ffffff', foreground: '#333333', cursor: '#005fb8' }));
  Assert.equal(F.CssVars['--pk-term-bg'], '#ffffff');
  Assert.equal(F.CssVars['--pk-term-fg'], '#333333');
  Assert.equal(F.CssVars['--pk-term-accent'], '#005fb8');
});

Test('IsAllowedLink blocks javascript/vbscript/data and allows http/https', () => {
  const F = MakeKernelFixture();
  const { IsAllowedLink, SanitizeTitle } = F.Window.__pkTerminalHelpers;
  Assert.equal(IsAllowedLink('https://example.com', ['http', 'https']), true);
  Assert.equal(IsAllowedLink('http://127.0.0.1:8080/a', ['http', 'https']), true);
  Assert.equal(IsAllowedLink('javascript:alert(1)', ['http', 'https']), false);
  Assert.equal(IsAllowedLink('data:text/html,<script>', ['http', 'https']), false);
  Assert.equal(IsAllowedLink('file:///etc/passwd', ['http', 'https']), false);
  Assert.equal(SanitizeTitle('ab\x07\x1bcd' + 'x'.repeat(200)).length, 120);
});

Test('OSC 52 respects off / prompt / allow modes', () => {
  const F = MakeKernelFixture();
  const Enc = Buffer.from('secret-clip', 'utf8').toString('base64');
  // Default prompt mode: never emits direct clipboard write
  F.Messages.length = 0;
  F.OscHandlers[52]('c;' + Enc);
  Assert.ok(F.Messages.some(M => M.type === 'clipboardPrompt' && M.value === 'secret-clip'));
  Assert.ok(!F.Messages.some(M => M.type === 'clipboard'));

  // Off mode: emits nothing
  F.Messages.length = 0;
  F.Window.ApplyTerminalOptions(JSON.stringify({ osc52ClipboardMode: 'off' }));
  F.OscHandlers[52]('c;' + Enc);
  Assert.equal(F.Messages.length, 0);

  // Allow mode: emits clipboard
  F.Window.ApplyTerminalOptions(JSON.stringify({ osc52ClipboardMode: 'allow' }));
  F.OscHandlers[52]('c;' + Enc);
  Assert.ok(F.Messages.some(M => M.type === 'clipboard' && M.value === 'secret-clip'));
});

Test('FindText catches invalid regex and ClearSearch clears decorations', () => {
  const F = MakeKernelFixture();
  F.Messages.length = 0;
  const Ok = F.Window.FindText('[unclosed', false, JSON.stringify({ regex: true }));
  Assert.equal(Ok, false);
  Assert.ok(F.Messages.some(M => M.type === 'searchError'));
  F.Window.ClearSearch();
  Assert.equal(F.searchCleared(), 1);
});

Test('IME compositionend deduplicates duplicate onData emission', () => {
  const F = MakeKernelFixture();
  F.Messages.length = 0;
  F.ScreenEl.listeners.compositionstart();
  F.ScreenListeners.data('拼');
  Assert.equal(F.Messages.filter(M => M.type === 'input').length, 0);
  F.ScreenEl.listeners.compositionend({ data: '你好' });
  F.ScreenListeners.data('你好');
  const Inputs = F.Messages.filter(M => M.type === 'input');
  Assert.equal(Inputs.length, 1);
  Assert.equal(Inputs[0].value, '你好');
});

Test('ShellIntegration parses OSC 633 across arbitrary chunk splits and checks nonce', () => {
  const Si = require(Path.resolve(__dirname, '../../../../assets/terminal/shellIntegration.js'));
  const Nonce = '0123456789abcdef0123456789abcdef';
  const Store = new Si.CommandStore(50);
  Store.setNonce(Nonce);
  const Events = [];
  const Scanner = new Si.StreamOscScanner((Num, Body) => {
    if (Num === 633) {
      const E = Si.ParseOsc633(Body, Nonce);
      if (E) {
        Store.handleEvent(E, 5, null, 1000);
        Events.push(E);
      }
    } else if (Num === 7) {
      const Cwd = Si.DecodeFileUriCwd(Body);
      if (Cwd) Store.handleEvent({ type: 'property', key: 'Cwd', value: Cwd }, 5, null, 1000);
    }
  });
  const Stream =
    `\x1b]633;P;Cwd=C:\\Demo\x07` +
    `\x1b]633;A\x07prompt> ` +
    `\x1b]633;B\x07` +
    `\x1b]633;E;echo hi;${Nonce}\x07` +
    `\x1b]633;C\x07hi\r\n` +
    `\x1b]633;D;7\x07` +
    `\x1b]633;A\x07` +
    `\x1b]633;E;evil;badnonce\x07` +
    `\x1b]633;D;0\x1b\\`;
  // Feed 3 characters per chunk to stress OSC boundary splits
  for (let I = 0; I < Stream.length; I += 3) {
    Scanner.feed(Stream.slice(I, I + 3));
  }
  const List = Store.list();
  Assert.equal(List.length, 2);
  Assert.equal(List[0].commandLine, 'echo hi');
  Assert.equal(List[0].trusted, true);
  Assert.equal(List[0].exitCode, 7);
  Assert.equal(List[0].state, 'error');
  Assert.equal(List[0].cwd, 'C:\\Demo');
  Assert.equal(List[1].commandLine, 'evil');
  Assert.equal(List[1].trusted, false);
  Assert.equal(List[1].exitCode, 0);
  Assert.equal(List[1].state, 'success');
  Assert.equal(Si.DecodeFileUriCwd('file:///C:/Users/Test/My%20App'), 'C:/Users/Test/My App');
  Assert.equal(Si.DecodeFileUriCwd('file://host/home/dev'), '/home/dev');
});

Test('Ctrl+C copies when selection exists and clears selection', () => {
  const F = MakeKernelFixture({ selection: 'hello\r\nworld' });
  F.Messages.length = 0;
  let Prevented = false;
  const Pass = F.ScreenListeners.key({
    type: 'keydown',
    ctrlKey: true,
    key: 'c',
    preventDefault() { Prevented = true; },
  });
  Assert.equal(Pass, false);
  Assert.equal(Prevented, true);
  Assert.ok(F.Messages.some(M => M.type === 'clipboard' && M.value === 'hello\nworld'));
  Assert.ok(F.Events.includes('clearSelection'));
});
