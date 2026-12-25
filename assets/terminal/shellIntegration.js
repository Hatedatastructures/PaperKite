'use strict';

/**
 * PaperKite Terminal V2 Shell Integration 纯 JS 核心模块：
 * - 解析 OSC 633 (A/B/C/D/E/P/SetMark)、OSC 133 (A/B/C/D) 与 OSC 7 (file:// cwd)
 * - 容忍任意字节分片（由 xterm parser 处理完整 OSC 边界，同时提供流式测试解析器）
 * - nonce 校验：仅当 633;E 的 nonce 与宿主 PAPERKITE_SHELL_NONCE 完全一致时标记 trusted=true
 * - CommandStore：以动态 marker.line 跟随缓冲滚动/重排，提供 prev/next/atLine 导航
 */
(function (Global) {
  function DecodeFileUriCwd(UriText) {
    if (typeof UriText !== 'string' || !UriText) return '';
    try {
      const Cleaned = UriText.trim();
      if (!Cleaned.toLowerCase().startsWith('file://')) return '';
      let Rest = Cleaned.slice(7);
      const SlashIdx = Rest.indexOf('/');
      if (SlashIdx < 0) return '';
      Rest = Rest.slice(SlashIdx);
      Rest = decodeURIComponent(Rest);
      // Windows file:///C:/foo -> C:/foo
      if (/^\/[A-Za-z]:\//.test(Rest)) {
        return Rest.slice(1);
      }
      return Rest;
    } catch (_) {
      return '';
    }
  }

  function UnescapeOsc633(Text) {
    if (typeof Text !== 'string' || !Text) return '';
    return Text.replace(/\\x([0-9a-fA-F]{2})/g, (_, Hex) =>
      String.fromCharCode(parseInt(Hex, 16))
    ).replace(/\\\\/g, '\\');
  }

  function ParseOsc633(Payload, ExpectedNonce) {
    if (typeof Payload !== 'string' || !Payload) return null;
    const Parts = Payload.split(';');
    const Code = Parts[0];
    if (Code === 'A') return { type: 'promptStart' };
    if (Code === 'B') return { type: 'promptEnd' };
    if (Code === 'C') return { type: 'commandStart' };
    if (Code === 'D') {
      const HasCode = Parts.length > 1 && Parts[1] !== '';
      const Parsed = HasCode ? parseInt(Parts[1], 10) : 0;
      return { type: 'commandEnd', exitCode: Number.isFinite(Parsed) ? Parsed : 0 };
    }
    if (Code === 'E') {
      const RawCmd = Parts.length > 1 ? Parts[1] : '';
      const Nonce = Parts.length > 2 ? Parts[2] : '';
      const Trusted =
        typeof ExpectedNonce === 'string' &&
        ExpectedNonce.length >= 16 &&
        Nonce === ExpectedNonce;
      return {
        type: 'commandLine',
        commandLine: UnescapeOsc633(RawCmd).slice(0, 2048),
        trusted: Trusted,
      };
    }
    if (Code === 'P') {
      const Kv = Parts.slice(1).join(';');
      const Eq = Kv.indexOf('=');
      if (Eq <= 0) return null;
      const Key = Kv.slice(0, Eq).trim();
      const Value = UnescapeOsc633(Kv.slice(Eq + 1));
      return { type: 'property', key: Key, value: Value };
    }
    if (Code === 'SetMark') return { type: 'setMark' };
    return null;
  }

  function ParseOsc133(Payload) {
    if (typeof Payload !== 'string' || !Payload) return null;
    const Parts = Payload.split(';');
    const Code = Parts[0];
    if (Code === 'A') return { type: 'promptStart' };
    if (Code === 'B') return { type: 'promptEnd' };
    if (Code === 'C') return { type: 'commandStart' };
    if (Code === 'D') {
      const HasCode = Parts.length > 1 && Parts[1] !== '';
      const Parsed = HasCode ? parseInt(Parts[1], 10) : 0;
      return { type: 'commandEnd', exitCode: Number.isFinite(Parsed) ? Parsed : 0 };
    }
    return null;
  }

  class StreamOscScanner {
    constructor(OnOsc) {
      this._OnOsc = OnOsc;
      this._State = 0; // 0=text, 1=esc, 2=osc-num, 3=osc-body, 4=osc-esc
      this._Num = '';
      this._Body = '';
      this._MaxBody = 8192;
    }

    feed(Chunk) {
      if (typeof Chunk !== 'string' || !Chunk) return;
      for (let I = 0; I < Chunk.length; ++I) {
        const Ch = Chunk[I];
        const Code = Ch.charCodeAt(0);
        if (this._State === 0) {
          if (Code === 0x1b) this._State = 1;
        } else if (this._State === 1) {
          if (Ch === ']') {
            this._State = 2;
            this._Num = '';
            this._Body = '';
          } else {
            this._State = Code === 0x1b ? 1 : 0;
          }
        } else if (this._State === 2) {
          if (Code >= 0x30 && Code <= 0x39 && this._Num.length < 6) {
            this._Num += Ch;
          } else if (Ch === ';') {
            this._State = 3;
          } else if (Code === 0x07) {
            this._emit();
          } else if (Code === 0x1b) {
            this._State = 4;
          } else {
            this._State = 0;
          }
        } else if (this._State === 3) {
          if (Code === 0x07) {
            this._emit();
          } else if (Code === 0x1b) {
            this._State = 4;
          } else if (this._Body.length < this._MaxBody) {
            this._Body += Ch;
          }
        } else if (this._State === 4) {
          if (Ch === '\\') {
            this._emit();
          } else if (Code === 0x1b) {
            this._State = 4;
          } else {
            this._State = 0;
          }
        }
      }
    }

    _emit() {
      const Num = parseInt(this._Num, 10);
      const Body = this._Body;
      this._State = 0;
      this._Num = '';
      this._Body = '';
      if (Number.isFinite(Num) && this._OnOsc) this._OnOsc(Num, Body);
    }
  }

  class CommandStore {
    constructor(MaxRecords) {
      this._Max = MaxRecords > 0 ? MaxRecords : 200;
      this.records = [];
      this.active = null;
      this.cwd = '';
      this.promptType = '';
      this.expectedNonce = '';
      this._NextId = 1;
    }

    _lineOf(Marker, Fallback) {
      if (Marker && typeof Marker.line === 'number') return Marker.line;
      return Fallback;
    }

    _trim() {
      while (this.records.length > this._Max) {
        const Old = this.records.shift();
        if (Old && Old.marker && typeof Old.marker.dispose === 'function') {
          try { Old.marker.dispose(); } catch (_) {}
        }
      }
    }

    clear() {
      for (const Rec of this.records) {
        if (Rec && Rec.marker && typeof Rec.marker.dispose === 'function') {
          try { Rec.marker.dispose(); } catch (_) {}
        }
      }
      this.records = [];
      this.active = null;
    }

    setNonce(Nonce) {
      this.expectedNonce = typeof Nonce === 'string' ? Nonce : '';
    }

    handleEvent(Evt, Line, Marker, NowMs) {
      if (!Evt) return null;
      const Ts = typeof NowMs === 'number' ? NowMs : Date.now();
      if (Evt.type === 'property') {
        if (Evt.key === 'Cwd' && Evt.value) this.cwd = Evt.value;
        if (Evt.key === 'PromptType') this.promptType = Evt.value;
        if (this.active && Evt.key === 'Cwd' && Evt.value) {
          this.active.cwd = Evt.value;
        }
        return { kind: 'property', key: Evt.key, value: Evt.value, cwd: this.cwd };
      }
      if (Evt.type === 'promptStart') {
        const Rec = {
          id: this._NextId++,
          commandLine: '',
          cwd: this.cwd,
          startedAt: Ts,
          endedAt: null,
          exitCode: null,
          promptStartLine: Line,
          promptEndLine: null,
          outputStartLine: null,
          outputEndLine: null,
          marker: Marker || null,
          state: 'prompt',
          trusted: false,
        };
        this.active = Rec;
        this.records.push(Rec);
        this._trim();
        return { kind: 'promptStart', record: this._snapshot(Rec) };
      }
      if (Evt.type === 'promptEnd') {
        if (!this.active) {
          this.handleEvent({ type: 'promptStart' }, Line, Marker, Ts);
        }
        this.active.promptEndLine = Line;
        return { kind: 'promptEnd', record: this._snapshot(this.active) };
      }
      if (Evt.type === 'commandLine') {
        if (!this.active) {
          this.handleEvent({ type: 'promptStart' }, Line, Marker, Ts);
        }
        this.active.commandLine = Evt.commandLine;
        this.active.trusted = !!Evt.trusted;
        return { kind: 'commandLine', record: this._snapshot(this.active) };
      }
      if (Evt.type === 'commandStart') {
        // 容错：无 B 直接来 C
        if (!this.active) {
          this.handleEvent({ type: 'promptStart' }, Line, Marker, Ts);
        }
        this.active.outputStartLine = Line;
        this.active.startedAt = Ts;
        this.active.state = 'running';
        return { kind: 'commandStart', record: this._snapshot(this.active) };
      }
      if (Evt.type === 'commandEnd') {
        // 容错：无 C 直接来 D
        if (!this.active) {
          this.handleEvent({ type: 'promptStart' }, Line, Marker, Ts);
        }
        const Rec = this.active;
        Rec.outputEndLine = Line;
        Rec.endedAt = Ts;
        Rec.exitCode = typeof Evt.exitCode === 'number' ? Evt.exitCode : 0;
        Rec.state = Rec.exitCode === 0 ? 'success' : 'error';
        this.active = null;
        return { kind: 'commandEnd', record: this._snapshot(Rec) };
      }
      if (Evt.type === 'setMark') {
        return { kind: 'setMark', line: Line };
      }
      return null;
    }

    _snapshot(Rec) {
      if (!Rec) return null;
      return {
        id: Rec.id,
        commandLine: Rec.commandLine,
        cwd: Rec.cwd,
        startedAt: Rec.startedAt,
        endedAt: Rec.endedAt,
        exitCode: Rec.exitCode,
        promptStartLine: this._lineOf(Rec.marker, Rec.promptStartLine),
        promptEndLine: Rec.promptEndLine,
        outputStartLine: Rec.outputStartLine,
        outputEndLine: Rec.outputEndLine,
        state: Rec.state,
        trusted: Rec.trusted,
      };
    }

    list() {
      return this.records
        .map(R => this._snapshot(R))
        .filter(R => R && R.promptStartLine >= 0);
    }

    getPrevCommand(CurrentLine) {
      const Items = this.list();
      for (let I = Items.length - 1; I >= 0; --I) {
        if (Items[I].promptStartLine < CurrentLine) return Items[I];
      }
      return null;
    }

    getNextCommand(CurrentLine) {
      const Items = this.list();
      for (let I = 0; I < Items.length; ++I) {
        if (Items[I].promptStartLine > CurrentLine) return Items[I];
      }
      return null;
    }

    getCommandAtLine(Line) {
      const Items = this.list();
      for (let I = Items.length - 1; I >= 0; --I) {
        const Rec = Items[I];
        const Start = Rec.promptStartLine;
        const End = Rec.outputEndLine != null ? Rec.outputEndLine : Number.MAX_SAFE_INTEGER;
        if (Line >= Start && Line <= End) return Rec;
      }
      return null;
    }
  }

  const Api = {
    DecodeFileUriCwd,
    UnescapeOsc633,
    ParseOsc633,
    ParseOsc133,
    StreamOscScanner,
    CommandStore,
  };
  Global.PaperKiteShellIntegration = Api;
  if (typeof module !== 'undefined' && module.exports) {
    module.exports = Api;
  }
})(typeof globalThis !== 'undefined' ? globalThis : window);
