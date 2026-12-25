'use strict';

// VS Code Dark+ / Light+ ANSI 16 色默认主题（与 lib/mobile/terminal/terminal_theme.dart 保持一致）
const VscodeDarkTheme = {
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

const VscodeLightTheme = {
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

// 保留旧版 Primer 主题备用（不删除）
const DarkTheme = VscodeDarkTheme;
const LightTheme = VscodeLightTheme;

const HasUnicode11 =
  typeof Unicode11Addon !== 'undefined' &&
  typeof Unicode11Addon.Unicode11Addon === 'function';

const DefaultTermFont =
  "'Cascadia Code','Microsoft YaHei UI','OPPO Sans','PingFang SC','Noto Sans CJK SC','Segoe UI',monospace";

const Screen = new Terminal({
  scrollback: 5000,
  screenReaderMode: false,
  fontSize: 13.5,
  lineHeight: 1.32,
  letterSpacing: 0,
  fontWeight: '400',
  fontWeightBold: 'bold',
  fontFamily: DefaultTermFont,
  cursorStyle: 'bar',
  cursorWidth: 2,
  cursorBlink: false,
  cursorInactiveStyle: 'outline',
  minimumContrastRatio: 4.5,
  drawBoldTextInBrightColors: true,
  customGlyphs: true,
  rescaleOverlappingGlyphs: true,
  smoothScrollDuration: 150,
  scrollSensitivity: 1.4,
  fastScrollSensitivity: 5,
  macOptionIsMeta: true,
  rightClickSelectsWord: false,
  allowProposedApi: HasUnicode11,
  linkHandler: {
    activate(Event, Text) {
      if (Event && typeof Event.preventDefault === 'function') Event.preventDefault();
      if (IsAllowedLink(Text, State.allowedLinkSchemes)) {
        Report('link', Text);
      }
    },
    allowNonHttpProtocols: false,
  },
  theme: VscodeDarkTheme,
});

function Report(Type, Value) {
  try {
    TerminalUi.postMessage(JSON.stringify({ type: Type, value: Value }));
  } catch (_) {}
}

function SafeParseJson(Raw, Fallback) {
  if (Raw && typeof Raw === 'object') return Raw;
  if (typeof Raw !== 'string') return Fallback;
  try {
    return JSON.parse(Raw);
  } catch (_) {
    return Fallback;
  }
}

function SanitizeTitle(Raw) {
  if (typeof Raw !== 'string') return '';
  return Raw.replace(/[\x00-\x1f\x7f]/g, '').trim().slice(0, 120);
}

function IsAllowedLink(Uri, AllowedSchemes) {
  if (typeof Uri !== 'string' || !Uri) return false;
  const Match = /^([a-zA-Z][a-zA-Z0-9+.-]*):/.exec(Uri.trim());
  if (!Match) return false;
  const Scheme = Match[1].toLowerCase();
  const Allow = Array.isArray(AllowedSchemes) ? AllowedSchemes : ['http', 'https'];
  if (Scheme === 'javascript' || Scheme === 'vbscript' || Scheme === 'data') return false;
  return Allow.map(S => String(S).toLowerCase()).includes(Scheme);
}

const State = {
  gpuAcceleration: 'auto',
  webgl: null,
  webglActive: false,
  imageAddon: null,
  serializeAddon: null,
  progressAddon: null,
  clipboardAddon: null,
  unicodeAddon: null,
  unicodeVersion: '11',
  osc52Mode: 'prompt',
  allowedLinkSchemes: ['http', 'https'],
  enableFileLinks: true,
  enableImages: false,
  copyOnSelection: false,
  imeCompositionBridge: true,
  composing: false,
  ignoreNextInput: '',
  enableBell: true,
  enableVisualBell: true,
  bellDuration: 600,
  decorationsEnabled: 'both',
  shellIntegrationEnabled: true,
  stickyScrollEnabled: true,
  stickyScrollMaxLineCount: 5,
  stickyScrollIgnoredCommands: ['clear', 'cls', 'Clear-Host'],
  showCommandGuide: true,
  resizeOverlayEnabled: true,
  fixedCols: 0,
  fixedRows: 0,
  searchDecorations: {
    matchBackground: '#515c6a',
    activeMatchBackground: '#9e6a03',
    matchOverviewRuler: '#515c6a',
    activeMatchColorOverviewRuler: '#9e6a03',
  },
  lastSearchQuery: '',
  lastSearchOptions: {},
  stickyMods: { ctrl: false, alt: false, shift: false, meta: false },
  commandsToSkipShell: ['find', 'copy', 'paste', 'zoomIn', 'zoomOut'],
  sendKeybindingsToShell: false,
  rightClickBehavior: 'copyPaste',
  middleClickBehavior: 'paste',
  altClickMovesCursor: true,
  ignoreBracketedPasteMode: false,
  autoReplies: [],
};

const ShellApi =
  typeof PaperKiteShellIntegration !== 'undefined' ? PaperKiteShellIntegration : null;
const Commands = ShellApi ? new ShellApi.CommandStore(200) : null;

const Fit = new FitAddon.FitAddon();
const Search = new SearchAddon.SearchAddon();
Screen.loadAddon(Fit);
Screen.loadAddon(Search);

if (HasUnicode11) {
  try {
    State.unicodeAddon = new Unicode11Addon.Unicode11Addon();
    Screen.loadAddon(State.unicodeAddon);
    if (Screen.unicode) Screen.unicode.activeVersion = '11';
  } catch (_) {}
}

if (typeof WebLinksAddon !== 'undefined' && typeof WebLinksAddon.WebLinksAddon === 'function') {
  try {
    const Links = new WebLinksAddon.WebLinksAddon((Event, Uri) => {
      if (Event && typeof Event.preventDefault === 'function') Event.preventDefault();
      if (IsAllowedLink(Uri, State.allowedLinkSchemes)) {
        Report('link', Uri);
      }
    });
    Screen.loadAddon(Links);
  } catch (_) {}
}

if (typeof SerializeAddon !== 'undefined' && typeof SerializeAddon.SerializeAddon === 'function') {
  try {
    State.serializeAddon = new SerializeAddon.SerializeAddon();
    Screen.loadAddon(State.serializeAddon);
  } catch (_) {}
}

if (typeof ProgressAddon !== 'undefined' && typeof ProgressAddon.ProgressAddon === 'function') {
  try {
    State.progressAddon = new ProgressAddon.ProgressAddon();
    Screen.loadAddon(State.progressAddon);
    if (typeof State.progressAddon.onChange === 'function') {
      State.progressAddon.onChange(Info => {
        if (Info) Report('progress', { state: Info.state || 0, value: Info.value || 0 });
      });
    }
  } catch (_) {}
}

if (typeof Search.onDidChangeResults === 'function') {
  Search.onDidChangeResults(Res => {
    Report('searchResults', {
      resultIndex: Res && typeof Res.resultIndex === 'number' ? Res.resultIndex : -1,
      resultCount: Res && typeof Res.resultCount === 'number' ? Res.resultCount : 0,
    });
  });
}

function DisposeWebgl() {
  if (State.webgl) {
    try { State.webgl.dispose(); } catch (_) {}
    State.webgl = null;
  }
  State.webglActive = false;
}

function TryEnableWebgl() {
  if (State.gpuAcceleration === 'off') {
    DisposeWebgl();
    return false;
  }
  if (State.webgl) return true;
  if (typeof WebglAddon === 'undefined' || typeof WebglAddon.WebglAddon !== 'function') {
    return false;
  }
  try {
    const Addon = new WebglAddon.WebglAddon();
    if (typeof Addon.onContextLoss === 'function') {
      Addon.onContextLoss(() => {
        DisposeWebgl();
        Report('renderer', 'dom-fallback');
      });
    }
    Screen.loadAddon(Addon);
    State.webgl = Addon;
    State.webglActive = true;
    Report('renderer', 'webgl');
    return true;
  } catch (_) {
    DisposeWebgl();
    Report('renderer', 'dom-fallback');
    return false;
  }
}

function SetImageAddonEnabled(Enabled) {
  if (Enabled && !State.imageAddon) {
    if (typeof ImageAddon !== 'undefined' && typeof ImageAddon.ImageAddon === 'function') {
      try {
        const Addon = new ImageAddon.ImageAddon({
          enableSizeReports: false,
          pixelLimit: 8000000,
          storageLimit: 32,
          showPlaceholder: true,
          sixelSupport: true,
          iipSupport: true,
        });
        Screen.loadAddon(Addon);
        State.imageAddon = Addon;
      } catch (_) {}
    }
  } else if (!Enabled && State.imageAddon) {
    try { State.imageAddon.dispose(); } catch (_) {}
    State.imageAddon = null;
  }
  State.enableImages = !!Enabled;
}

const ScreenEl = document.getElementById('screen');
Screen.open(ScreenEl);
TryEnableWebgl();

function RefreshAfterFontReady() {
  if (typeof document === 'undefined' || !document.fonts || !document.fonts.ready) return;
  document.fonts.ready.then(() => {
    try {
      if (Screen._core && Screen._core._charSizeService &&
          typeof Screen._core._charSizeService.measure === 'function') {
        Screen._core._charSizeService.measure();
      }
      if (State.webgl && typeof State.webgl.clearTextureAtlas === 'function') {
        State.webgl.clearTextureAtlas();
      }
      Fit.fit();
      if (typeof Screen.refresh === 'function' && Screen.rows > 0) {
        Screen.refresh(0, Screen.rows - 1);
      }
      ScheduleOverlayRender();
    } catch (_) {}
  }).catch(() => {});
}

// 等待打包的 Cascadia Code 字体就绪后重测字宽并清理 WebGL 字形图集。
if (typeof document !== 'undefined' && document.fonts && typeof document.fonts.load === 'function') {
  document.fonts.load("13.5px 'Cascadia Code'").then(RefreshAfterFontReady).catch(RefreshAfterFontReady);
}
RefreshAfterFontReady();

// 安全的文件/路径链接提供器（不调用 window.open 或 eval）
if (typeof Screen.registerLinkProvider === 'function') {
  try {
    Screen.registerLinkProvider({
      provideLinks(LineNumber, Callback) {
        if (!State.enableFileLinks || !Screen.buffer || !Screen.buffer.active) {
          Callback(undefined);
          return;
        }
        const Line = Screen.buffer.active.getLine(LineNumber - 1);
        if (!Line) { Callback(undefined); return; }
        const Text = Line.translateToString(true);
        const Links = [];
        const Pattern = /(?:[A-Za-z]:[\\\/][\w.\-\\\/]+|\/[\w.\-\/]+)(?::\d+(?::\d+)?)?/g;
        let M;
        while ((M = Pattern.exec(Text)) !== null) {
          const Val = M[0];
          if (Val.length < 4) continue;
          Links.push({
            range: {
              start: { x: M.index + 1, y: LineNumber },
              end: { x: M.index + Val.length, y: LineNumber },
            },
            text: Val,
            activate: (Ev) => {
              if (Ev && Ev.preventDefault) Ev.preventDefault();
              Report('fileLink', { path: Val, cwd: Commands ? Commands.cwd : '' });
            },
          });
        }
        Callback(Links.length ? Links : undefined);
      },
    });
  } catch (_) {}
}

// OSC 52 受控剪贴板（off | prompt | allow，默认 prompt，不再无条件直写）
// 注意：OSC 8 链接由 xterm 6 原生 `linkHandler` 仅在用户点击时安全触发，不在输出解析时弹窗。
if (Screen.parser && typeof Screen.parser.registerOscHandler === 'function') {
  Screen.parser.registerOscHandler(52, Data => {
    if (State.osc52Mode === 'off') return true;
    const Sep = Data.indexOf(';');
    if (Sep < 0) return true;
    const Payload = Data.slice(Sep + 1);
    if (!Payload || Payload === '?') return true;
    try {
      const Raw = Uint8Array.from(atob(Payload), Ch => Ch.charCodeAt(0));
      const Text = new TextDecoder('utf-8', { fatal: false }).decode(Raw);
      if (Text) {
        if (State.osc52Mode === 'allow') {
          Report('clipboard', Text);
        } else {
          Report('clipboardPrompt', Text.slice(0, 65536));
        }
      }
    } catch (_) {}
    return true;
  });

  // Shell Integration: OSC 633 / OSC 133 / OSC 7
  function HandleShellEvent(Evt) {
    if (!State.shellIntegrationEnabled || !Commands || !Evt) return;
    const Buf = Screen.buffer && Screen.buffer.active;
    const Line = Buf ? Buf.baseY + Buf.cursorY : 0;
    let Marker = null;
    if (Evt.type === 'promptStart' && typeof Screen.registerMarker === 'function') {
      try { Marker = Screen.registerMarker(0); } catch (_) {}
    }
    const Out = Commands.handleEvent(Evt, Line, Marker, Date.now());
    if (!Out) return;
    if (Out.kind === 'property' && Out.key === 'Cwd') {
      Report('cwd', Out.cwd);
    } else if (Out.kind === 'commandEnd' || Out.kind === 'commandStart' || Out.kind === 'promptStart') {
      Report('command', Out);
    }
    ScheduleOverlayRender();
  }

  Screen.parser.registerOscHandler(633, Data => {
    if (!ShellApi) return true;
    HandleShellEvent(ShellApi.ParseOsc633(Data, Commands ? Commands.expectedNonce : ''));
    return true;
  });
  Screen.parser.registerOscHandler(133, Data => {
    if (!ShellApi) return true;
    HandleShellEvent(ShellApi.ParseOsc133(Data));
    return true;
  });
  Screen.parser.registerOscHandler(7, Data => {
    if (!ShellApi) return true;
    const Cwd = ShellApi.DecodeFileUriCwd(Data);
    if (Cwd) HandleShellEvent({ type: 'property', key: 'Cwd', value: Cwd });
    return true;
  });
}

// 标题、响铃、选区与二进制输入
if (typeof Screen.onTitleChange === 'function') {
  Screen.onTitleChange(Title => {
    const Clean = SanitizeTitle(Title);
    if (Clean) Report('title', Clean);
  });
}

let BellTimer = 0;
if (typeof Screen.onBell === 'function') {
  Screen.onBell(() => {
    if (!State.enableBell && !State.enableVisualBell) return;
    Report('bell', true);
    if (State.enableVisualBell) {
      const Wrap = document.getElementById('wrap');
      if (Wrap && Wrap.classList) {
        Wrap.classList.add('bell-flash');
        if (BellTimer) clearTimeout(BellTimer);
        BellTimer = setTimeout(() => {
          BellTimer = 0;
          try { Wrap.classList.remove('bell-flash'); } catch (_) {}
        }, Math.min(3000, Math.max(100, State.bellDuration || 600)));
      }
    }
  });
}

let SelTimer = 0;
if (typeof Screen.onSelectionChange === 'function') {
  Screen.onSelectionChange(() => {
    if (SelTimer) clearTimeout(SelTimer);
    SelTimer = setTimeout(() => {
      SelTimer = 0;
      const Text = typeof Screen.getSelection === 'function' ? Screen.getSelection() : '';
      const Clean = Text ? Text.replace(/\r\n/g, '\n') : '';
      Report('selection', { text: Clean.slice(0, 65536), hasSelection: Clean.length > 0 });
      if (State.copyOnSelection && Clean) {
        Report('clipboard', Clean);
      }
    }, 50);
  });
}

function ApplyStickyMods(Data) {
  if (!Data || typeof Data !== 'string') return Data;
  const M = State.stickyMods;
  if (!M.ctrl && !M.alt && !M.shift && !M.meta) return Data;
  let Out = Data;
  if (M.ctrl && Out.length === 1) {
    const Code = Out.toUpperCase().charCodeAt(0);
    if (Code >= 64 && Code <= 95) Out = String.fromCharCode(Code - 64);
    M.ctrl = false;
  }
  if (M.alt && Out.length === 1) {
    Out = '\x1b' + Out;
    M.alt = false;
  }
  if (M.shift && Out.length === 1) {
    Out = Out.toUpperCase();
    M.shift = false;
  }
  if (M.meta && Out.length === 1) {
    Out = '\x1b' + Out;
    M.meta = false;
  }
  return Out;
}

Screen.onData(Data => {
  if (State.imeCompositionBridge && State.composing) return;
  if (State.ignoreNextInput && Data === State.ignoreNextInput) {
    State.ignoreNextInput = '';
    return;
  }
  Report('input', ApplyStickyMods(Data));
});

if (typeof Screen.onBinary === 'function') {
  Screen.onBinary(Data => {
    if (typeof Data === 'string' && Data.length > 0) {
      Report('binaryInput', Array.from(Data, Ch => Ch.charCodeAt(0) & 0xff));
    }
  });
}

// 自定义键盘处理（Ctrl+C 有选区复制否则发 0x03，Ctrl+F 搜索，skipShell）
if (typeof Screen.attachCustomKeyEventHandler === 'function') {
  Screen.attachCustomKeyEventHandler(Ev => {
    if (!Ev || Ev.type !== 'keydown') return true;
    const Ctrl = !!(Ev.ctrlKey || Ev.metaKey);
    const Key = String(Ev.key || '').toLowerCase();
    if (Ctrl && !Ev.altKey && Key === 'c' && !Ev.shiftKey) {
      const Sel = typeof Screen.getSelection === 'function' ? Screen.getSelection() : '';
      if (Sel) {
        Report('clipboard', Sel.replace(/\r\n/g, '\n'));
        if (typeof Screen.clearSelection === 'function') Screen.clearSelection();
        if (Ev.preventDefault) Ev.preventDefault();
        return false;
      }
      return true;
    }
    if (Ctrl && !Ev.altKey && Key === 'f' && State.commandsToSkipShell.includes('find')) {
      Report('shortcut', 'find');
      if (Ev.preventDefault) Ev.preventDefault();
      return false;
    }
    if (Ctrl && Ev.shiftKey && Key === 'c' && State.commandsToSkipShell.includes('copy')) {
      const Sel = typeof Screen.getSelection === 'function' ? Screen.getSelection() : '';
      if (Sel) Report('clipboard', Sel.replace(/\r\n/g, '\n'));
      if (Ev.preventDefault) Ev.preventDefault();
      return false;
    }
    if (Ctrl && Ev.shiftKey && Key === 'v' && State.commandsToSkipShell.includes('paste')) {
      Report('shortcut', 'paste');
      if (Ev.preventDefault) Ev.preventDefault();
      return false;
    }
    return true;
  });
}

// Android WebView IME composition 兜底（防止 keyCode 229 重复发送）
if (ScreenEl && typeof ScreenEl.addEventListener === 'function') {
  ScreenEl.addEventListener('compositionstart', () => {
    if (State.imeCompositionBridge) State.composing = true;
  }, true);
  ScreenEl.addEventListener('compositionend', Ev => {
    if (!State.imeCompositionBridge) return;
    State.composing = false;
    const Text = Ev && typeof Ev.data === 'string' ? Ev.data : '';
    if (Text) {
      State.ignoreNextInput = Text;
      setTimeout(() => { State.ignoreNextInput = ''; }, 80);
      Report('input', Text);
    }
  }, true);

  // 双指 Pinch 缩放字号（非浏览器整页缩放）
  let PinchStartDist = 0;
  let PinchStartSize = 13.5;
  ScreenEl.addEventListener('touchstart', Ev => {
    if (Ev.touches && Ev.touches.length === 2) {
      const Dx = Ev.touches[0].clientX - Ev.touches[1].clientX;
      const Dy = Ev.touches[0].clientY - Ev.touches[1].clientY;
      PinchStartDist = Math.hypot(Dx, Dy);
      PinchStartSize = Number(Screen.options.fontSize) || 13.5;
    }
  }, { passive: true });
  ScreenEl.addEventListener('touchmove', Ev => {
    if (Ev.touches && Ev.touches.length === 2 && PinchStartDist > 10) {
      const Dx = Ev.touches[0].clientX - Ev.touches[1].clientX;
      const Dy = Ev.touches[0].clientY - Ev.touches[1].clientY;
      const Ratio = Math.hypot(Dx, Dy) / PinchStartDist;
      const Next = Math.min(32, Math.max(10, Math.round(PinchStartSize * Ratio * 2) / 2));
      if (Math.abs(Next - Screen.options.fontSize) >= 0.5) {
        Screen.options.fontSize = Next;
        ScheduleFit();
        Report('fontSize', Next);
      }
    }
  }, { passive: true });
  ScreenEl.addEventListener('touchend', () => { PinchStartDist = 0; }, { passive: true });
}

// Overlay：Gutter 命令装饰、Overview Ruler、Sticky Scroll、Command Guide、Resize 浮层
let OverlayRaf = 0;
function ScheduleOverlayRender() {
  if (OverlayRaf) return;
  const Run = () => {
    OverlayRaf = 0;
    RenderOverlays();
  };
  if (typeof requestAnimationFrame === 'function') {
    OverlayRaf = requestAnimationFrame(Run);
  } else {
    OverlayRaf = setTimeout(Run, 16);
  }
}

function RenderOverlays() {
  if (!Commands || typeof document.getElementById !== 'function') return;
  const GuideEl = document.getElementById('command-guide');
  const StickyEl = document.getElementById('sticky-scroll');
  const GutterEl = document.getElementById('cmd-gutter');
  const RulerEl = document.getElementById('cmd-ruler');
  const Buf = Screen.buffer && Screen.buffer.active;
  if (!Buf) return;

  const Items = Commands.list();
  if (GuideEl && GuideEl.style) {
    const HasCwd = !!Commands.cwd;
    const ActiveCmd = Commands.active && Commands.active.commandLine ? Commands.active.commandLine : '';
    if (State.showCommandGuide && (HasCwd || ActiveCmd)) {
      GuideEl.style.display = 'block';
      GuideEl.textContent = '';
      if (HasCwd) {
        const Segs = Commands.cwd.split(/[\\/]+/).filter(Boolean);
        const Visible = Segs.length > 4 ? ['…', ...Segs.slice(-3)] : Segs;
        for (let I = 0; I < Visible.length; ++I) {
          if (I > 0) {
            const Sep = document.createElement('span');
            Sep.className = 'pk-crumb-sep';
            Sep.textContent = '›';
            GuideEl.appendChild(Sep);
          }
          const Part = document.createElement('span');
          Part.textContent = Visible[I];
          GuideEl.appendChild(Part);
        }
      }
      if (ActiveCmd) {
        if (HasCwd) {
          const Sep = document.createElement('span');
          Sep.className = 'pk-crumb-sep';
          Sep.textContent = '›';
          GuideEl.appendChild(Sep);
        }
        const CmdSpan = document.createElement('span');
        CmdSpan.className = 'pk-crumb-cmd';
        CmdSpan.textContent = ActiveCmd;
        GuideEl.appendChild(CmdSpan);
      }
    } else {
      GuideEl.style.display = 'none';
    }
  }

  if (GutterEl) {
    GutterEl.textContent = '';
    const ShowGutter = State.decorationsEnabled === 'both' || State.decorationsEnabled === 'gutter';
    if (ShowGutter && Screen.rows > 0 && ScreenEl && ScreenEl.clientHeight > 0) {
      const RowH = ScreenEl.clientHeight / Screen.rows;
      for (const Rec of Items) {
        const Rel = Rec.promptStartLine - Buf.viewportY;
        if (Rel < 0 || Rel >= Screen.rows) continue;
        const Dot = document.createElement('div');
        const Cls =
          Rec.state === 'success' ? 'pk-dot-ok'
            : Rec.state === 'error' ? 'pk-dot-err'
              : 'pk-dot-run';
        Dot.className = 'pk-gutter-dot ' + Cls;
        Dot.style.top = Math.round(Rel * RowH + Math.max(0, (RowH - 7) / 2)) + 'px';
        Dot.title = (Rec.commandLine || '命令') +
          (Rec.exitCode != null ? ' (退出 ' + Rec.exitCode + ')' : '');
        Dot.addEventListener('click', () => {
          if (typeof Screen.scrollToLine === 'function') Screen.scrollToLine(Rec.promptStartLine);
        });
        GutterEl.appendChild(Dot);
      }
    }
  }

  if (RulerEl) {
    RulerEl.textContent = '';
    const ShowRuler = State.decorationsEnabled === 'both' || State.decorationsEnabled === 'overviewRuler';
    const Total = Math.max(1, Buf.baseY + Screen.rows);
    if (ShowRuler) {
      for (const Rec of Items) {
        const Mark = document.createElement('div');
        Mark.className = 'pk-ruler-mark';
        Mark.style.top = Math.min(99, Math.max(0, (Rec.promptStartLine / Total) * 100)) + '%';
        Mark.style.background =
          Rec.state === 'success' ? '#23d18b'
            : Rec.state === 'error' ? '#f14c4c'
              : '#3b8eea';
        Mark.addEventListener('click', () => {
          if (typeof Screen.scrollToLine === 'function') Screen.scrollToLine(Rec.promptStartLine);
        });
        RulerEl.appendChild(Mark);
      }
    }
  }

  if (StickyEl && StickyEl.style) {
    if (State.stickyScrollEnabled && Buf.viewportY < Buf.baseY && Items.length > 0) {
      const Current = Commands.getCommandAtLine(Buf.viewportY);
      const CmdText = Current ? (Current.commandLine || '').trim() : '';
      const Ignored = State.stickyScrollIgnoredCommands.includes(CmdText);
      if (Current && CmdText && !Ignored) {
        StickyEl.style.display = 'block';
        StickyEl.textContent = '';
        const Row = document.createElement('div');
        Row.className = 'pk-sticky-row';
        Row.textContent = CmdText;
        StickyEl.appendChild(Row);
        StickyEl.onclick = () => {
          if (typeof Screen.scrollToLine === 'function') Screen.scrollToLine(Current.promptStartLine);
        };
      } else {
        StickyEl.style.display = 'none';
      }
    } else {
      StickyEl.style.display = 'none';
    }
  }
}

if (typeof Screen.onScroll === 'function') {
  Screen.onScroll(ScheduleOverlayRender);
}

let ResizeOverlayTimer = 0;
function ShowResizeOverlay(Cols, Rows) {
  if (!State.resizeOverlayEnabled || typeof document.getElementById !== 'function') return;
  const El = document.getElementById('resize-overlay');
  if (!El) return;
  El.textContent = Cols + ' × ' + Rows;
  El.style.display = 'block';
  if (ResizeOverlayTimer) clearTimeout(ResizeOverlayTimer);
  ResizeOverlayTimer = setTimeout(() => {
    ResizeOverlayTimer = 0;
    El.style.display = 'none';
  }, 800);
}

Screen.onResize(({ cols, rows }) => {
  Report('resize', [cols, rows]);
  ShowResizeOverlay(cols, rows);
  ScheduleOverlayRender();
});

// 滞回防抖：统一 visualViewport 与 ResizeObserver（55ms）
let ResizeTimer = 0;
function ScheduleFit() {
  if (ResizeTimer) clearTimeout(ResizeTimer);
  ResizeTimer = setTimeout(() => {
    ResizeTimer = 0;
    if (State.fixedCols > 0 && State.fixedRows > 0 && typeof Screen.resize === 'function') {
      try { Screen.resize(State.fixedCols, State.fixedRows); } catch (_) {}
      return;
    }
    try { Fit.fit(); } catch (_) {}
  }, 55);
}
const ScreenObserver = new ResizeObserver(ScheduleFit);
if (ScreenEl) ScreenObserver.observe(ScreenEl);
if (typeof window.addEventListener === 'function') {
  window.addEventListener('resize', ScheduleFit);
}
if (typeof window.visualViewport !== 'undefined' && window.visualViewport && window.visualViewport.addEventListener) {
  window.visualViewport.addEventListener('resize', ScheduleFit);
}

window.DisposeTerminal = () => {
  if (ResizeTimer) { clearTimeout(ResizeTimer); ResizeTimer = 0; }
  if (SelTimer) { clearTimeout(SelTimer); SelTimer = 0; }
  if (BellTimer) { clearTimeout(BellTimer); BellTimer = 0; }
  if (ResizeOverlayTimer) { clearTimeout(ResizeOverlayTimer); ResizeOverlayTimer = 0; }
  if (Commands) Commands.clear();
  DisposeWebgl();
  if (State.imageAddon) { try { State.imageAddon.dispose(); } catch (_) {} State.imageAddon = null; }
  try { ScreenObserver.disconnect(); } catch (_) {}
  try { Screen.dispose(); } catch (_) {}
};
window.addEventListener('pagehide', window.DisposeTerminal);

window.RenderOutput = (Encoded, Reset) => {
  if (Reset) {
    Screen.reset();
    if (Commands) Commands.clear();
  }
  let Bytes;
  if (typeof Uint8Array.fromBase64 === 'function') {
    Bytes = Uint8Array.fromBase64(Encoded);
  } else {
    const Raw = atob(Encoded);
    Bytes = new Uint8Array(Raw.length);
    for (let I = 0; I < Raw.length; ++I) Bytes[I] = Raw.charCodeAt(I);
  }
  Screen.write(Bytes, () => Report('rendered', true));
};

window.FindText = (Query, Back, OptionsJson) => {
  const Extra = SafeParseJson(OptionsJson, {});
  if (!Query) {
    if (typeof Search.clearDecorations === 'function') Search.clearDecorations();
    return false;
  }
  if (Extra.regex) {
    try { new RegExp(Query); } catch (Err) {
      Report('searchError', String(Err && Err.message ? Err.message : Err));
      return false;
    }
  }
  const Opts = {
    regex: !!Extra.regex,
    caseSensitive: !!Extra.caseSensitive,
    wholeWord: !!Extra.wholeWord,
    incremental: !!Extra.incremental,
    decorations: Object.assign({}, State.searchDecorations, Extra.decorations || {}),
  };
  State.lastSearchQuery = Query;
  State.lastSearchOptions = Opts;
  return Back ? Search.findPrevious(Query, Opts) : Search.findNext(Query, Opts);
};

window.ClearSearch = () => {
  State.lastSearchQuery = '';
  if (typeof Search.clearDecorations === 'function') Search.clearDecorations();
  if (typeof Search.clearActiveDecoration === 'function') Search.clearActiveDecoration();
};

function IsLightHex(Hex) {
  if (typeof Hex !== 'string') return false;
  const M = /^#?([0-9a-fA-F]{6})$/.exec(Hex.trim());
  if (!M) return false;
  const N = parseInt(M[1], 16);
  const R = (N >> 16) & 255;
  const G = (N >> 8) & 255;
  const B = N & 255;
  return (0.299 * R + 0.587 * G + 0.114 * B) > 140;
}

function ApplyThemeCss(Palette) {
  if (!Palette || !document.documentElement || !document.documentElement.style) return;
  const Bg = Palette.background || '#1e1e1e';
  const Fg = Palette.foreground || '#cccccc';
  const Light = IsLightHex(Bg);
  const Style = document.documentElement.style;
  if (typeof Style.setProperty === 'function') {
    Style.setProperty('--pk-term-bg', Bg);
    Style.setProperty('--pk-term-fg', Fg);
    Style.setProperty('--pk-term-fg-muted', Light ? 'rgba(51,51,51,.68)' : 'rgba(204,204,204,.64)');
    Style.setProperty('--pk-term-surface', Light ? '#f3f3f3' : '#181818');
    Style.setProperty('--pk-term-surface-elevated', Light ? 'rgba(243,243,243,.94)' : 'rgba(37,37,38,.92)');
    Style.setProperty('--pk-term-border', Light ? 'rgba(0,0,0,.10)' : 'rgba(255,255,255,.10)');
    Style.setProperty('--pk-term-thumb', Light ? 'rgba(100,100,100,.30)' : 'rgba(139,148,158,.32)');
    Style.setProperty('--pk-term-thumb-hover', Light ? 'rgba(100,100,100,.50)' : 'rgba(139,148,158,.52)');
    Style.setProperty('--pk-term-shadow', Light ? '0 6px 18px rgba(0,0,0,.10)' : '0 6px 20px rgba(0,0,0,.38)');
    if (Palette.cursor) Style.setProperty('--pk-term-accent', Palette.cursor);
  }
  Style.backgroundColor = Bg;
  if (document.body && document.body.style) {
    document.body.style.backgroundColor = Bg;
  }
}

window.SetTheme = (ThemeJson) => {
  const Palette = SafeParseJson(ThemeJson, null);
  if (!Palette) return;
  Screen.options.theme = Palette;
  ApplyThemeCss(Palette);
  if (typeof Screen.refresh === 'function' && Screen.rows > 0) {
    try { Screen.refresh(0, Screen.rows - 1); } catch (_) {}
  }
};

window.Appearance = (Size, Dark) => {
  const Palette = Dark ? VscodeDarkTheme : VscodeLightTheme;
  Screen.options.fontSize = Size;
  Screen.options.theme = Palette;
  Screen.options.drawBoldTextInBrightColors = !!Dark;
  ApplyThemeCss(Palette);
  Fit.fit();
};

window.ApplyTerminalOptions = (OptionsJson) => {
  const Opt = SafeParseJson(OptionsJson, null);
  if (!Opt) return;
  const O = Screen.options;
  if (typeof Opt.fontFamily === 'string' && Opt.fontFamily) {
    O.fontFamily = Opt.fontFamily;
    if (document.documentElement && document.documentElement.style &&
        typeof document.documentElement.style.setProperty === 'function') {
      document.documentElement.style.setProperty('--pk-term-font', Opt.fontFamily);
    }
    if (State.webgl && typeof State.webgl.clearTextureAtlas === 'function') {
      try { State.webgl.clearTextureAtlas(); } catch (_) {}
    }
  }
  if (typeof Opt.fontSize === 'number') O.fontSize = Math.min(32, Math.max(10, Opt.fontSize));
  if (typeof Opt.lineHeight === 'number') O.lineHeight = Math.min(2.5, Math.max(0.8, Opt.lineHeight));
  if (typeof Opt.letterSpacing === 'number') O.letterSpacing = Opt.letterSpacing;
  if (typeof Opt.fontWeight === 'string') O.fontWeight = Opt.fontWeight;
  if (typeof Opt.fontWeightBold === 'string') O.fontWeightBold = Opt.fontWeightBold;
  if (typeof Opt.cursorStyle === 'string') O.cursorStyle = Opt.cursorStyle;
  if (typeof Opt.cursorWidth === 'number') O.cursorWidth = Opt.cursorWidth;
  if (typeof Opt.cursorBlink === 'boolean') O.cursorBlink = Opt.cursorBlink;
  if (typeof Opt.cursorStyleInactive === 'string') O.cursorInactiveStyle = Opt.cursorStyleInactive;
  if (typeof Opt.scrollback === 'number') O.scrollback = Math.min(10000, Math.max(100, Opt.scrollback));
  if (typeof Opt.scrollSensitivity === 'number') O.scrollSensitivity = Opt.scrollSensitivity;
  if (typeof Opt.fastScrollSensitivity === 'number') O.fastScrollSensitivity = Opt.fastScrollSensitivity;
  if (typeof Opt.smoothScrollDuration === 'number') O.smoothScrollDuration = Opt.smoothScrollDuration;
  if (typeof Opt.minimumContrastRatio === 'number') O.minimumContrastRatio = Opt.minimumContrastRatio;
  if (typeof Opt.drawBoldTextInBrightColors === 'boolean') O.drawBoldTextInBrightColors = Opt.drawBoldTextInBrightColors;
  if (typeof Opt.customGlyphs === 'boolean') O.customGlyphs = Opt.customGlyphs;
  if (typeof Opt.rescaleOverlappingGlyphs === 'boolean') O.rescaleOverlappingGlyphs = Opt.rescaleOverlappingGlyphs;
  if (typeof Opt.tabStopWidth === 'number') O.tabStopWidth = Opt.tabStopWidth;
  if (typeof Opt.screenReaderMode === 'boolean') O.screenReaderMode = Opt.screenReaderMode;
  if (typeof Opt.ignoreBracketedPasteMode === 'boolean') O.ignoreBracketedPasteMode = Opt.ignoreBracketedPasteMode;
  if (typeof Opt.wordSeparators === 'string') O.wordSeparator = Opt.wordSeparators;
  if (Opt.fontLigatures && document.documentElement && document.documentElement.style &&
      typeof document.documentElement.style.setProperty === 'function') {
    const Lig = Opt.fontLigatures;
    document.documentElement.style.setProperty(
      '--pk-term-ligatures',
      Lig.enabled ? (Lig.featureSettings || '"calt" 1, "liga" 1') : '"calt" 0, "liga" 0'
    );
    document.documentElement.style.setProperty(
      '--pk-term-ligature-variant',
      Lig.enabled ? 'normal' : 'none'
    );
  }
  if (typeof Opt.gpuAcceleration === 'string') {
    State.gpuAcceleration = Opt.gpuAcceleration;
    if (Opt.gpuAcceleration === 'off') DisposeWebgl();
    else TryEnableWebgl();
  }
  if (typeof Opt.unicodeVersion === 'string' && Screen.unicode) {
    State.unicodeVersion = Opt.unicodeVersion;
    try { Screen.unicode.activeVersion = Opt.unicodeVersion; } catch (_) {}
  }
  if (typeof Opt.osc52ClipboardMode === 'string') State.osc52Mode = Opt.osc52ClipboardMode;
  if (Array.isArray(Opt.allowedLinkSchemes)) State.allowedLinkSchemes = Opt.allowedLinkSchemes;
  if (typeof Opt.enableFileLinks === 'boolean') State.enableFileLinks = Opt.enableFileLinks;
  if (typeof Opt.enableImages === 'boolean') SetImageAddonEnabled(Opt.enableImages);
  if (typeof Opt.copyOnSelection === 'boolean') State.copyOnSelection = Opt.copyOnSelection;
  if (typeof Opt.imeCompositionBridge === 'boolean') State.imeCompositionBridge = Opt.imeCompositionBridge;
  if (typeof Opt.enableBell === 'boolean') State.enableBell = Opt.enableBell;
  if (typeof Opt.enableVisualBell === 'boolean') State.enableVisualBell = Opt.enableVisualBell;
  if (typeof Opt.bellDuration === 'number') State.bellDuration = Opt.bellDuration;
  if (typeof Opt.stickyScrollEnabled === 'boolean') State.stickyScrollEnabled = Opt.stickyScrollEnabled;
  if (typeof Opt.stickyScrollMaxLineCount === 'number') State.stickyScrollMaxLineCount = Opt.stickyScrollMaxLineCount;
  if (Array.isArray(Opt.stickyScrollIgnoredCommands)) State.stickyScrollIgnoredCommands = Opt.stickyScrollIgnoredCommands;
  if (typeof Opt.decorationsEnabled === 'string') State.decorationsEnabled = Opt.decorationsEnabled;
  if (typeof Opt.shellIntegrationEnabled === 'boolean') State.shellIntegrationEnabled = Opt.shellIntegrationEnabled;
  if (typeof Opt.showCommandGuide === 'boolean') State.showCommandGuide = Opt.showCommandGuide;
  if (typeof Opt.resizeDimensionsOverlayEnabled === 'boolean') State.resizeOverlayEnabled = Opt.resizeDimensionsOverlayEnabled;
  if (typeof Opt.fixedDimensionsCols === 'number') State.fixedCols = Opt.fixedDimensionsCols;
  if (typeof Opt.fixedDimensionsRows === 'number') State.fixedRows = Opt.fixedDimensionsRows;
  if (Opt.searchDecorations) State.searchDecorations = Opt.searchDecorations;
  if (Opt.theme) {
    O.theme = Opt.theme;
    ApplyThemeCss(Opt.theme);
  }
  ScheduleFit();
  if (typeof Screen.refresh === 'function' && Screen.rows > 0) {
    try { Screen.refresh(0, Screen.rows - 1); } catch (_) {}
  }
  ScheduleOverlayRender();
};

window.SetShellNonce = (Nonce) => {
  if (Commands) Commands.setNonce(Nonce);
};

window.NavigateCommand = (Direction) => {
  if (!Commands || !Screen.buffer || !Screen.buffer.active) return false;
  const Line = Screen.buffer.active.viewportY;
  const Target = Direction < 0 ? Commands.getPrevCommand(Line) : Commands.getNextCommand(Line);
  if (!Target) return false;
  if (typeof Screen.scrollToLine === 'function') {
    Screen.scrollToLine(Target.promptStartLine);
  }
  return true;
};

window.PasteText = (Text) => {
  if (typeof Text !== 'string' || !Text) return;
  if (typeof Screen.paste === 'function' && !Screen.options.ignoreBracketedPasteMode) {
    Screen.paste(Text);
  } else {
    Report('input', Text.replace(/\r\n/g, '\n').replace(/\n/g, '\r'));
  }
};

window.SerializeBuffer = () => {
  if (State.serializeAddon && typeof State.serializeAddon.serialize === 'function') {
    try { return State.serializeAddon.serialize(); } catch (_) {}
  }
  return '';
};

window.RestoreBuffer = (Serialized) => {
  if (typeof Serialized !== 'string' || !Serialized) return;
  try {
    Screen.reset();
    Screen.write(Serialized);
  } catch (_) {}
};

window.ClearSelection = () => {
  if (typeof Screen.clearSelection === 'function') Screen.clearSelection();
};

window.Selection = () => Screen.getSelection();
window.FocusTerminal = () => Screen.focus();
window.__pkTerminalHelpers = {
  IsAllowedLink,
  SanitizeTitle,
  SafeParseJson,
  VscodeDarkTheme,
  VscodeLightTheme,
  State,
};

Fit.fit();
Report('ready', [Screen.cols, Screen.rows]);
