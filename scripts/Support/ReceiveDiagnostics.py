#!/usr/bin/env python3
"""Loopback-only receiver for PaperKite's reduced diagnostics reports.

The optional self-hosted service listens only on 127.0.0.1 and accepts
POST /v1/diagnostics with an application/json body of at most 16 KiB. Valid
reports become compact numeric JSONL records. See README.md for the contract
and deployment notes.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit

ListenAddress = "127.0.0.1"
DefaultPort = 8787
MaxBodyBytes = 16 * 1024
MaxTotalBytes = 10_000_000
DefaultSegmentBytes = 2_000_000
MaxSessions = 12
MaxUint32 = 0xFFFFFFFF

SessionFields = ("network", "duration", "stalls", "recoveries", "lost", "dropped", "rtt", "jitter", "issue")
SessionLimits = {
    "network": (0, 31),
    "duration": (0, MaxUint32),
    "stalls": (0, MaxUint32),
    "recoveries": (0, MaxUint32),
    "lost": (0, MaxUint32),
    "dropped": (0, MaxUint32),
    "rtt": (0, MaxUint32),
    "jitter": (0, MaxUint32),
    "issue": (0, 10),
}
TopFields = frozenset(("schema", "version", "sessions"))
VersionPattern = re.compile(r"[0-9]+(?:\.[0-9]+)*")
LengthPattern = re.compile(r"[0-9]{1,12}")


class InvalidDiagnostics(ValueError):
    """The request body does not match the diagnostics wire contract."""


class QuotaExceeded(RuntimeError):
    """The record cannot fit in the configured storage."""


def _RejectConstant(Value: str) -> None:
    raise InvalidDiagnostics("non-finite number")


def _UniqueObject(Pairs: list[tuple[str, object]]) -> dict[str, object]:
    Object: dict[str, object] = {}
    for Key, Value in Pairs:
        if Key in Object:
            raise InvalidDiagnostics("duplicate key")
        Object[Key] = Value
    return Object


def ParseDiagnostics(Body: bytes) -> tuple[str, list[dict[str, int]]]:
    """Validate one report and return its version and normalised sessions."""
    try:
        Text = Body.decode("utf-8")
    except UnicodeDecodeError as Error:
        raise InvalidDiagnostics("body is not UTF-8") from Error
    try:
        Value = json.loads(Text, object_pairs_hook=_UniqueObject, parse_constant=_RejectConstant)
    except InvalidDiagnostics:
        raise
    except (ValueError, RecursionError) as Error:
        raise InvalidDiagnostics("body is not valid JSON") from Error

    if type(Value) is not dict or set(Value) != TopFields:
        raise InvalidDiagnostics("top-level object keys")
    if type(Value["schema"]) is not int or Value["schema"] != 1:
        raise InvalidDiagnostics("schema must be the integer 1")
    Version = Value["version"]
    if type(Version) is not str or VersionPattern.fullmatch(Version) is None:
        raise InvalidDiagnostics("version must contain digits and dots only")
    Sessions = Value["sessions"]
    if type(Sessions) is not list or not 1 <= len(Sessions) <= MaxSessions:
        raise InvalidDiagnostics("sessions must contain 1..12 objects")

    Clean: list[dict[str, int]] = []
    for Session in Sessions:
        if type(Session) is not dict or set(Session) != frozenset(SessionFields):
            raise InvalidDiagnostics("session keys")
        for Field in SessionFields:
            Number = Session[Field]
            Low, High = SessionLimits[Field]
            if type(Number) is not int or not Low <= Number <= High:
                raise InvalidDiagnostics("session number range")
        Clean.append(Session)
    return Version, Clean


def EncodeRecord(Version: str, Session: dict[str, int]) -> bytes:
    """Encode one accepted session as a compact, numeric JSONL line."""
    Record: dict[str, object] = {"version": Version}
    for Field in SessionFields:
        Record[Field] = Session[Field]
    return (json.dumps(Record, ensure_ascii=True, separators=(",", ":"), allow_nan=False) + "\n").encode("ascii")


class DiagnosticStore:
    """Append-only, size-bounded JSONL storage under one directory.

    One active file is filled up to SegmentBytes; older segments are numbered
    .1 (newest) to .Segments-1 (oldest). MaxBytes // SegmentBytes segments
    exist at most, so their combined size never exceeds MaxBytes.
    """

    def __init__(
        self,
        Directory: Path | str,
        MaxBytes: int = MaxTotalBytes,
        SegmentBytes: int = DefaultSegmentBytes,
    ) -> None:
        if type(MaxBytes) is not int or not 1 <= MaxBytes <= MaxTotalBytes:
            raise ValueError("MaxBytes must be an integer in 1..10000000")
        if type(SegmentBytes) is not int or SegmentBytes < 1:
            raise ValueError("SegmentBytes must be a positive integer")
        self.Directory = Path(Directory)
        self.MaxBytes = MaxBytes
        self.SegmentBytes = min(SegmentBytes, MaxBytes)
        self.Segments = max(1, MaxBytes // self.SegmentBytes)
        self.ActivePath = self.Directory / "diagnostics.jsonl"
        self._Lock = threading.Lock()
        self.Directory.mkdir(parents=True, exist_ok=True)
        self._Prepare()

    def _RotatedPath(self, Index: int) -> Path:
        return self.Directory / f"diagnostics.jsonl.{Index}"

    def _ExistingPaths(self) -> list[Path]:
        Paths = [self.ActivePath] if self.ActivePath.exists() else []
        for Index in range(1, self.Segments):
            Path = self._RotatedPath(Index)
            if Path.exists():
                Paths.append(Path)
        return Paths

    def TotalBytes(self) -> int:
        return sum(Path.stat().st_size for Path in self._ExistingPaths())

    def _Prepare(self) -> None:
        for Candidate in self.Directory.glob("diagnostics.jsonl.*"):
            Suffix = Candidate.name.rpartition(".")[2]
            if Suffix.isdigit() and int(Suffix) >= self.Segments:
                Candidate.unlink()
        while self.TotalBytes() > self.MaxBytes:
            Removable = [
                self._RotatedPath(Index)
                for Index in range(self.Segments - 1, 0, -1)
                if self._RotatedPath(Index).exists()
            ]
            if Removable:
                Removable[0].unlink()
            elif self.ActivePath.exists():
                self.ActivePath.unlink()
            else:
                break

    def _Rotate(self) -> None:
        if self.Segments == 1:
            self.ActivePath.unlink(missing_ok=True)
            return
        self._RotatedPath(self.Segments - 1).unlink(missing_ok=True)
        for Index in range(self.Segments - 2, 0, -1):
            Source = self._RotatedPath(Index)
            if Source.exists():
                os.replace(Source, self._RotatedPath(Index + 1))
        if self.ActivePath.exists():
            os.replace(self.ActivePath, self._RotatedPath(1))

    def Append(self, Version: str, Sessions: list[dict[str, int]]) -> int:
        """Append all accepted sessions or raise without writing a partial batch."""
        Lines = [EncodeRecord(Version, Session) for Session in Sessions]
        with self._Lock:
            if any(len(Line) > self.SegmentBytes for Line in Lines):
                raise QuotaExceeded("record does not fit a storage segment")
            for Line in Lines:
                Size = self.ActivePath.stat().st_size if self.ActivePath.exists() else 0
                if Size + len(Line) > self.SegmentBytes:
                    self._Rotate()
                with self.ActivePath.open("ab") as Output:
                    Output.write(Line)
            if self.TotalBytes() > self.MaxBytes:
                raise RuntimeError("diagnostics storage exceeded its byte limit")
        return len(Lines)


def IsJsonContentType(Value: str | None) -> bool:
    if Value is None:
        return False
    Parts = [Part.strip() for Part in Value.split(";")]
    if Parts[0].lower() != "application/json":
        return False
    for Part in Parts[1:]:
        if not Part:
            continue
        Name, Separator, Parameter = Part.partition("=")
        if Separator != "=" or Name.strip().lower() != "charset":
            return False
        if Parameter.strip().strip('"').lower() not in ("utf-8", "utf8"):
            return False
    return True


class DiagnosticsHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "PaperKiteDiagnostics/1.0"
    sys_version = ""
    timeout = 15

    def log_message(self, Format: str, *Args: object) -> None:
        """Suppress request logging: no client address, URL or header is kept."""
        return

    def _SendError(self, Status: int, Code: str, AllowPost: bool = False) -> None:
        Body = json.dumps({"error": Code}, separators=(",", ":")).encode("ascii")
        self.send_response(Status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(Body)))
        if AllowPost:
            self.send_header("Allow", "POST")
        self.send_header("Connection", "close")
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(Body)
        self.close_connection = True

    def _RejectMethod(self) -> None:
        self._SendError(405, "method_not_allowed", AllowPost=True)

    do_GET = do_HEAD = do_PUT = do_DELETE = do_PATCH = _RejectMethod
    do_OPTIONS = do_TRACE = do_CONNECT = _RejectMethod

    def do_POST(self) -> None:
        try:
            self._HandlePost()
        except (BrokenPipeError, ConnectionResetError):
            return
        except Exception:
            try:
                self._SendError(500, "internal_error")
            except Exception:
                return

    def _HandlePost(self) -> None:
        if urlsplit(self.path).path != "/v1/diagnostics":
            self._SendError(404, "not_found")
            return
        if self.headers.get("Transfer-Encoding") is not None:
            self._SendError(400, "invalid_request")
            return
        ContentEncoding = self.headers.get("Content-Encoding")
        if ContentEncoding is not None and ContentEncoding.strip().lower() != "identity":
            self._SendError(415, "unsupported_content_encoding")
            return
        if not IsJsonContentType(self.headers.get("Content-Type")):
            self._SendError(415, "unsupported_media_type")
            return

        Lengths = self.headers.get_all("Content-Length") or []
        if not Lengths:
            self._SendError(411, "length_required")
            return
        if len(Lengths) != 1 or LengthPattern.fullmatch(Lengths[0].strip()) is None:
            self._SendError(400, "invalid_content_length")
            return
        Length = int(Lengths[0].strip())
        if Length > MaxBodyBytes:
            self._SendError(413, "payload_too_large")
            return

        Body = self.rfile.read(Length)
        if len(Body) != Length:
            self._SendError(400, "invalid_request")
            return
        try:
            Version, Sessions = ParseDiagnostics(Body)
        except InvalidDiagnostics:
            self._SendError(400, "invalid_diagnostics")
            return
        try:
            self.server.Store.Append(Version, Sessions)
        except QuotaExceeded:
            self._SendError(507, "insufficient_storage")
            return
        except OSError:
            self._SendError(500, "storage_error")
            return

        self.send_response(204)
        self.end_headers()


class DiagnosticsServer(ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, Address: tuple[str, int], Store: DiagnosticStore) -> None:
        self.Store = Store
        super().__init__(Address, DiagnosticsHandler)


def CreateServer(
    DataDirectory: Path | str,
    Port: int = 0,
    MaxBytes: int = MaxTotalBytes,
    SegmentBytes: int = DefaultSegmentBytes,
) -> DiagnosticsServer:
    """Create a loopback-only server; Port 0 asks the system for a free port."""
    Store = DiagnosticStore(Path(DataDirectory), MaxBytes, SegmentBytes)
    return DiagnosticsServer((ListenAddress, Port), Store)


def DefaultDataDirectory() -> Path:
    Local = os.environ.get("LOCALAPPDATA")
    if Local:
        return Path(Local) / "PaperKiteDiagnostics"
    return Path.home() / ".paperkite-diagnostics"


def BuildParser() -> argparse.ArgumentParser:
    Parser = argparse.ArgumentParser(
        description="Receive PaperKite reduced diagnostics on the loopback interface only."
    )
    Parser.add_argument("--port", type=int, default=DefaultPort, help="TCP port on 127.0.0.1 (default: 8787)")
    Parser.add_argument(
        "--data-dir",
        type=Path,
        default=None,
        help="JSONL data directory (default: LOCALAPPDATA/PaperKiteDiagnostics or ~/.paperkite-diagnostics)",
    )
    Parser.add_argument(
        "--max-bytes",
        type=int,
        default=MaxTotalBytes,
        help="total byte limit for current plus rotated files; may only be lowered (max 10000000)",
    )
    Parser.add_argument(
        "--segment-bytes",
        type=int,
        default=DefaultSegmentBytes,
        help="size at which the active file rotates (default: 2000000)",
    )
    return Parser


def Main(Argv: list[str] | None = None) -> int:
    Parser = BuildParser()
    Args = Parser.parse_args(Argv)
    if not 0 <= Args.port <= 65535:
        Parser.error("--port must be in 0..65535")
    if not 1 <= Args.max_bytes <= MaxTotalBytes:
        Parser.error("--max-bytes must be in 1..10000000")
    if not 1 <= Args.segment_bytes <= MaxTotalBytes:
        Parser.error("--segment-bytes must be a positive integer")
    Directory = Args.data_dir if Args.data_dir is not None else DefaultDataDirectory()
    try:
        Server = CreateServer(Directory, Args.port, Args.max_bytes, Args.segment_bytes)
    except OSError as Error:
        print(f"Cannot start diagnostics receiver: {Error}", file=sys.stderr)
        return 2
    BoundPort = Server.server_address[1]
    print(f"Listening on http://{ListenAddress}:{BoundPort}/v1/diagnostics", flush=True)
    print(f"Data directory: {Directory}", flush=True)
    try:
        Server.serve_forever(poll_interval=0.2)
    except KeyboardInterrupt:
        pass
    finally:
        Server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(Main())
