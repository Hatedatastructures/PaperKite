#!/usr/bin/env python3
"""Offline loopback tests for ReceiveDiagnostics.py.

Only ordinary-user temporary directories and 127.0.0.1 ephemeral ports are
used. Run: python scripts/Support/TestDiagnostics.py [--log-file PATH]
"""

from __future__ import annotations

import argparse
import copy
import http.client
import io
import json
import socket
import sys
import tempfile
import threading
import time
import traceback
from contextlib import contextmanager, redirect_stderr
from pathlib import Path

sys.dont_write_bytecode = True

Here = Path(__file__).resolve().parent
if str(Here) not in sys.path:
    sys.path.insert(0, str(Here))

import ReceiveDiagnostics as Receiver


SampleSession = {
    "network": 1,
    "duration": 320,
    "stalls": 2,
    "recoveries": 1,
    "lost": 3,
    "dropped": 4,
    "rtt": 321,
    "jitter": 10,
    "issue": 3,
}
AllowedRecordFields = frozenset(("version",) + Receiver.SessionFields)


class Recorder:
    def __init__(self, LogPath: Path | None) -> None:
        self.Passed = 0
        self.Failed = 0
        self._Handle = None
        if LogPath is not None:
            LogPath.parent.mkdir(parents=True, exist_ok=True)
            self._Handle = LogPath.open("w", encoding="utf-8", newline="\n")

    def Write(self, Text: str = "") -> None:
        print(Text, flush=True)
        if self._Handle is not None:
            self._Handle.write(Text + "\n")
            self._Handle.flush()

    def Check(self, Name: str, Condition: bool, Detail: str = "") -> bool:
        if Condition:
            self.Passed += 1
        else:
            self.Failed += 1
            self.Write("  FAIL: " + Name + (" :: " + Detail if Detail else ""))
        return Condition

    def Equal(self, Name: str, Actual: object, Expected: object) -> bool:
        return self.Check(Name, Actual == Expected, f"actual={Actual!r} expected={Expected!r}")

    def Close(self) -> None:
        if self._Handle is not None:
            self._Handle.close()
            self._Handle = None


@contextmanager
def Section(Log: Recorder, Name: str):
    StartPassed, StartFailed = Log.Passed, Log.Failed
    Log.Write("[" + Name + "]")
    try:
        yield
    except Exception:
        Log.Failed += 1
        Log.Write("  FAIL: unexpected exception")
        for Line in traceback.format_exc().splitlines():
            Log.Write("    " + Line)
    Passed = Log.Passed - StartPassed
    Failed = Log.Failed - StartFailed
    Log.Write(f"  {'PASS' if Failed == 0 else 'FAIL'} {Name}: {Passed} checks, {Failed} failed")


@contextmanager
def Serving(Directory: Path, MaxBytes: int = Receiver.MaxTotalBytes,
            SegmentBytes: int = Receiver.DefaultSegmentBytes):
    Server = Receiver.CreateServer(Directory, 0, MaxBytes, SegmentBytes)
    Thread = threading.Thread(target=Server.serve_forever, kwargs={"poll_interval": 0.01}, daemon=True)
    Thread.start()
    try:
        yield Server
    finally:
        Server.shutdown()
        Server.server_close()
        Thread.join(timeout=5)


def NewModel() -> dict:
    return {"schema": 1, "version": "0.6.62", "sessions": [dict(SampleSession)]}


def ToJson(Model: object) -> bytes:
    return json.dumps(Model, separators=(",", ":")).encode("utf-8")


def JsonHeaders(Extra: dict | None = None) -> dict:
    Headers = {"Content-Type": "application/json"}
    if Extra:
        Headers.update(Extra)
    return Headers


def SendRequest(Port: int, Method: str = "POST", Path: str = "/v1/diagnostics",
                Body: bytes = b"", Headers: dict | None = None):
    Connection = http.client.HTTPConnection("127.0.0.1", Port, timeout=10)
    try:
        Connection.request(Method, Path, body=Body, headers=Headers or {})
        Response = Connection.getresponse()
        ReplyHeaders = {Key.lower(): Value for Key, Value in Response.getheaders()}
        return Response.status, ReplyHeaders, Response.read()
    finally:
        Connection.close()


def DataFiles(Directory: Path) -> list[Path]:
    return sorted(
        Entry for Entry in Directory.iterdir()
        if Entry.is_file() and (Entry.name == "diagnostics.jsonl" or Entry.name.startswith("diagnostics.jsonl."))
    )


def TotalBytes(Directory: Path) -> int:
    return sum(Entry.stat().st_size for Entry in DataFiles(Directory))


def ReadRecords(Directory: Path) -> list[dict]:
    Records = []
    for Entry in DataFiles(Directory):
        for Line in Entry.read_bytes().splitlines():
            Records.append(json.loads(Line))
    return Records


def InvalidCases() -> list[tuple[str, bytes]]:
    Cases: list[tuple[str, bytes]] = []

    def Add(Name: str, Body: bytes) -> None:
        Cases.append((Name, Body))

    Add("empty-body", b"")
    Add("whitespace-only", b" \n\t")
    Add("truncated-json", b'{"schema":1')
    Add("top-level-array", ToJson([NewModel()]))
    Add("top-level-null", b"null")
    Add("top-level-string", b'"hello"')

    for Field in ("schema", "version", "sessions"):
        Model = NewModel()
        del Model[Field]
        Add("missing-" + Field, ToJson(Model))
    Model = NewModel()
    Model["extra"] = 1
    Add("extra-top-field", ToJson(Model))
    Model = NewModel()
    Model["nested"] = {"a": 1}
    Add("nested-top-field", ToJson(Model))

    for Value in (0, 2, True, "1", 1.0, None):
        Model = NewModel()
        Model["schema"] = Value
        Add("bad-schema-" + repr(Value), ToJson(Model))
    for Value in ("", "0.6.62-beta", "v0.6.62", ".6.62", "0.6.62.", "0..1",
                  "0.6.62\n", " 0.6.62", "0.6.62 "):
        Model = NewModel()
        Model["version"] = Value
        Add("bad-version-" + repr(Value), ToJson(Model))
    for Value in (6062, 0.6, None, [], {}):
        Model = NewModel()
        Model["version"] = Value
        Add("bad-version-type-" + type(Value).__name__, ToJson(Model))

    for Value in ([], None, {}, "sessions", 1):
        Model = NewModel()
        Model["sessions"] = Value
        Add("bad-sessions-" + type(Value).__name__, ToJson(Model))
    Model = NewModel()
    Model["sessions"] = [dict(SampleSession) for _ in range(13)]
    Add("sessions-13", ToJson(Model))
    for Value in (1, "x", None, []):
        Model = NewModel()
        Model["sessions"] = [Value]
        Add("session-not-object-" + type(Value).__name__, ToJson(Model))

    for Field in Receiver.SessionFields:
        Model = NewModel()
        del Model["sessions"][0][Field]
        Add("missing-session-" + Field, ToJson(Model))
        Model = NewModel()
        Model["sessions"][0][Field] = True
        Add("bool-session-" + Field, ToJson(Model))
        Model = NewModel()
        Model["sessions"][0][Field] = 1.5
        Add("float-session-" + Field, ToJson(Model))
        Low, High = Receiver.SessionLimits[Field]
        for Value in (Low - 1, High + 1):
            Model = NewModel()
            Model["sessions"][0][Field] = Value
            Add(f"range-{Field}-{Value}", ToJson(Model))
    Model = NewModel()
    Model["sessions"][0]["extra"] = 0
    Add("extra-session-field", ToJson(Model))
    for Value in ("1", None, [], {"duration": 1}):
        Model = NewModel()
        Model["sessions"][0]["duration"] = Value
        Add("bad-duration-type-" + type(Value).__name__, ToJson(Model))

    ValidText = ToJson(NewModel()).decode("utf-8")
    Add("duplicate-top-key", (ValidText[:-1] + ',"schema":1}').encode("utf-8"))
    Add("duplicate-session-key", ValidText.replace('"network":1', '"network":1,"network":1', 1).encode("utf-8"))
    Add("trailing-document", ToJson(NewModel()) + ToJson(NewModel()))
    Add("trailing-garbage", ToJson(NewModel()) + b" x")
    Add("invalid-utf8", ToJson(NewModel()).replace(b"0.6.62", b"0.6.6\xff"))
    Add("nan-number", ValidText.replace('"duration":320', '"duration":NaN').encode("utf-8"))
    Add("infinity-number", ValidText.replace('"duration":320', '"duration":Infinity').encode("utf-8"))
    Add("huge-integer-literal", ValidText.replace('"duration":320', '"duration":' + "9" * 5000).encode("utf-8"))
    return Cases


def TestSuccess(Log: Recorder, Root: Path) -> None:
    Directory = Root / "success"
    with Serving(Directory) as Server:
        Port = Server.server_address[1]
        Log.Equal("server address is the IPv4 loopback only", Server.server_address[0], "127.0.0.1")
        Status, _, Body = SendRequest(Port, Body=ToJson(NewModel()), Headers=JsonHeaders())
        Log.Equal("valid report returns 204", Status, 204)
        Log.Equal("204 response has no body", Body, b"")
        Files = DataFiles(Directory)
        Log.Check("one data file exists", len(Files) == 1, repr(Files))
        Expected = (
            b'{"version":"0.6.62","network":1,"duration":320,"stalls":2,"recoveries":1,'
            b'"lost":3,"dropped":4,"rtt":321,"jitter":10,"issue":3}\n'
        )
        Log.Equal("compact numeric JSONL record", Files[0].read_bytes(), Expected)
        Log.Check("record contains no padding spaces", b": " not in Files[0].read_bytes() and b", " not in Files[0].read_bytes())

        Boundary = NewModel()
        Zero = {Field: 0 for Field in Receiver.SessionFields}
        Top = {Field: 0xFFFFFFFF for Field in Receiver.SessionFields}
        Top["network"] = 31
        Top["issue"] = 10
        Boundary["sessions"] = [Zero, Top]
        Status, _, _ = SendRequest(Port, Body=ToJson(Boundary), Headers=JsonHeaders())
        Log.Equal("zero and maximum boundary values return 204", Status, 204)

        Many = NewModel()
        Many["sessions"] = [
            {**SampleSession, "network": Index, "duration": 1000 + Index, "issue": Index % 11}
            for Index in range(12)
        ]
        Status, _, _ = SendRequest(Port, Body=ToJson(Many), Headers=JsonHeaders())
        Log.Equal("12 sessions in one report return 204", Status, 204)

        Status, _, _ = SendRequest(
            Port, Body=ToJson(NewModel()), Headers={"Content-Type": "application/json; charset=utf-8"}
        )
        Log.Equal("application/json with charset=utf-8 is accepted", Status, 204)

        Padded = ToJson(NewModel())
        Padded = Padded + b" " * (Receiver.MaxBodyBytes - len(Padded))
        Log.Equal("body padded to exactly 16 KiB has the expected length", len(Padded), Receiver.MaxBodyBytes)
        Status, _, _ = SendRequest(Port, Body=Padded, Headers=JsonHeaders())
        Log.Equal("body of exactly 16 KiB returns 204", Status, 204)

        Records = ReadRecords(Directory)
        Log.Equal("accepted records count", len(Records), 1 + 2 + 12 + 1 + 1)
        Log.Check("stored record keys are exactly the allowed fields",
                  all(set(Record) == set(AllowedRecordFields) for Record in Records))
        Log.Check("stored numbers stay in their contract ranges",
                  all(all(type(Record[Field]) is int for Field in Receiver.SessionFields) for Record in Records))


def TestRejection(Log: Recorder, Root: Path) -> None:
    Directory = Root / "rejection"
    with Serving(Directory) as Server:
        Port = Server.server_address[1]
        Cases = InvalidCases()
        Failures = []
        for Name, Body in Cases:
            Status, _, _ = SendRequest(Port, Body=Body, Headers=JsonHeaders())
            if Status != 400:
                Failures.append(f"{Name} -> {Status}")
        Log.Check(f"all {len(Cases)} malformed or contract-violating bodies return 400",
                  not Failures, "; ".join(Failures[:8]))
        Log.Equal("rejected bodies write nothing", TotalBytes(Directory), 0)

        Mixed = NewModel()
        Bad = dict(SampleSession)
        Bad["issue"] = 11
        Mixed["sessions"].append(Bad)
        Status, _, _ = SendRequest(Port, Body=ToJson(Mixed), Headers=JsonHeaders())
        Log.Equal("a mixed valid and invalid session batch returns 400", Status, 400)
        Log.Equal("a rejected batch writes no partial record", TotalBytes(Directory), 0)


def TestHttpContract(Log: Recorder, Root: Path) -> None:
    Directory = Root / "http"
    with Serving(Directory) as Server:
        Port = Server.server_address[1]
        for Method in ("GET", "PUT", "DELETE", "PATCH", "OPTIONS", "HEAD", "TRACE"):
            Status, Headers, _ = SendRequest(Port, Method=Method)
            Log.Check(f"{Method} is 405 with Allow: POST",
                      Status == 405 and Headers.get("allow") == "POST", f"{Status} {Headers.get('allow')}")

        for Path in ("/", "/v1/diagnostics/", "/v1/diagnostics-x", "/v1/other"):
            Status, _, _ = SendRequest(Port, Path=Path, Body=ToJson(NewModel()), Headers=JsonHeaders())
            Log.Equal("unknown path " + Path + " returns 404", Status, 404)

        for ContentType in (None, "text/plain", "application/jsonp", "application/json; charset=latin-1"):
            Headers = {} if ContentType is None else {"Content-Type": ContentType}
            Status, _, _ = SendRequest(Port, Body=ToJson(NewModel()), Headers=Headers)
            Log.Equal("Content-Type " + repr(ContentType) + " returns 415", Status, 415)

        Status, _, _ = SendRequest(
            Port, Body=ToJson(NewModel()), Headers=JsonHeaders({"Content-Encoding": "gzip"})
        )
        Log.Equal("Content-Encoding gzip returns 415", Status, 415)

        Oversize = ToJson(NewModel())
        Oversize = Oversize + b" " * (Receiver.MaxBodyBytes + 1 - len(Oversize))
        Status, _, _ = SendRequest(Port, Body=Oversize, Headers=JsonHeaders())
        Log.Equal("16 KiB + 1 byte body returns 413", Status, 413)

        # Low-level requests exercise framing errors that http.client.request() cannot produce.
        Connection = http.client.HTTPConnection("127.0.0.1", Port, timeout=10)
        Connection.putrequest("POST", "/v1/diagnostics")
        Connection.putheader("Content-Type", "application/json")
        Connection.endheaders()
        Response = Connection.getresponse()
        Log.Equal("missing Content-Length returns 411", Response.status, 411)
        Response.read()
        Connection.close()

        Connection = http.client.HTTPConnection("127.0.0.1", Port, timeout=10)
        Connection.putrequest("POST", "/v1/diagnostics")
        Connection.putheader("Content-Type", "application/json")
        Connection.putheader("Content-Length", "not-a-number")
        Connection.endheaders()
        Response = Connection.getresponse()
        Log.Equal("non-numeric Content-Length returns 400", Response.status, 400)
        Response.read()
        Connection.close()

        Connection = http.client.HTTPConnection("127.0.0.1", Port, timeout=10)
        Connection.putrequest("POST", "/v1/diagnostics")
        Connection.putheader("Content-Type", "application/json")
        Connection.putheader("Content-Length", "999999999")
        Connection.endheaders()
        Response = Connection.getresponse()
        Log.Equal("huge Content-Length returns 413 without reading it", Response.status, 413)
        Response.read()
        Connection.close()

        Connection = http.client.HTTPConnection("127.0.0.1", Port, timeout=10)
        Connection.putrequest("POST", "/v1/diagnostics")
        Connection.putheader("Content-Type", "application/json")
        Connection.putheader("Transfer-Encoding", "chunked")
        Connection.endheaders()
        Response = Connection.getresponse()
        Log.Equal("Transfer-Encoding chunked is rejected", Response.status, 400)
        Response.read()
        Connection.close()

        Connection = http.client.HTTPConnection("127.0.0.1", Port, timeout=10)
        Connection.putrequest("POST", "/v1/diagnostics")
        Connection.putheader("Content-Type", "application/json")
        Connection.putheader("Content-Length", str(len(ToJson(NewModel()))))
        Connection.putheader("Content-Length", str(len(ToJson(NewModel()))))
        Connection.endheaders(ToJson(NewModel()))
        Response = Connection.getresponse()
        Log.Equal("duplicate Content-Length is rejected", Response.status, 400)
        Response.read()
        Connection.close()

        Log.Equal("HTTP errors write no data", TotalBytes(Directory), 0)


def TestQuota(Log: Recorder, Root: Path) -> None:
    Log.Equal("hard total default is 10,000,000 bytes", Receiver.MaxTotalBytes, 10_000_000)
    DefaultStore = Receiver.DiagnosticStore(Root / "defaults")
    Log.Equal("default store uses 5 segments of 2,000,000 bytes", (DefaultStore.Segments, DefaultStore.SegmentBytes), (5, 2_000_000))
    try:
        Receiver.DiagnosticStore(Root / "too-large", MaxBytes=10_000_001)
        Log.Check("a limit above 10,000,000 is refused", False)
    except ValueError:
        Log.Check("a limit above 10,000,000 is refused", True)

    Directory = Root / "quota"
    with Serving(Directory, MaxBytes=1000, SegmentBytes=300) as Server:
        Port = Server.server_address[1]
        SeenMax = 0
        AllAccepted = True
        for Index in range(24):
            Model = NewModel()
            Model["sessions"][0]["duration"] = 1000 + Index
            Status, _, _ = SendRequest(Port, Body=ToJson(Model), Headers=JsonHeaders())
            AllAccepted = AllAccepted and Status == 204
            SeenMax = max(SeenMax, TotalBytes(Directory))
        Log.Check("all 24 posts within the rolling quota return 204", AllAccepted)
        Log.Check("combined current and rotated bytes never exceed the lowered limit", SeenMax <= 1000, str(SeenMax))
        Log.Equal("highest observed combined bytes", SeenMax, 768)
        Files = DataFiles(Directory)
        Log.Equal("rotation leaves active plus two rotated files", [Entry.name for Entry in Files],
                  ["diagnostics.jsonl", "diagnostics.jsonl.1", "diagnostics.jsonl.2"])
        Log.Check("every file is at most one segment", all(Entry.stat().st_size <= 300 for Entry in Files))
        Records = ReadRecords(Directory)
        Durations = sorted(Record["duration"] for Record in Records)
        Log.Equal("rotation keeps exactly the six newest records", Durations, list(range(1018, 1024)))
        Log.Check("oldest records were evicted", 1000 not in Durations and 1017 not in Durations)
        Log.Check("all retained JSONL lines parse as complete JSON objects",
                  all(isinstance(Record, dict) for Record in Records))
        Log.Write(f"  evidence: max observed total={SeenMax} bytes; files={[Entry.name for Entry in Files]}; "
                  f"retained durations={Durations}")

    Small = Root / "quota-oversize"
    with Serving(Small, MaxBytes=100, SegmentBytes=100) as Server:
        Status, _, _ = SendRequest(Server.server_address[1], Body=ToJson(NewModel()), Headers=JsonHeaders())
        Log.Equal("a record that cannot fit returns 507", Status, 507)
        Log.Equal("the refused record writes nothing", TotalBytes(Small), 0)

    Log.Equal("default scale: 5 x 2,000,000 equals the 10,000,000 hard limit", 5 * 2_000_000, Receiver.MaxTotalBytes)


def TestPrivacy(Log: Recorder, Root: Path) -> None:
    Directory = Root / "privacy"
    with Serving(Directory) as Server:
        Port = Server.server_address[1]
        Sentinels = ["TOPSECRET", "203.0.113.51", "User-Agent", "Cookie", "Referer", "Authorization"]
        Headers = JsonHeaders({
            "User-Agent": "PaperKite-Test-Agent TOPSECRET",
            "X-Forwarded-For": "203.0.113.51",
            "Referer": "https://collector.invalid/private?token=TOPSECRET",
            "Cookie": "sid=TOPSECRET",
            "Authorization": "Bearer TOPSECRET",
        })
        Captured = io.StringIO()
        with redirect_stderr(Captured):
            Status, _, Body = SendRequest(
                Port, Path="/v1/diagnostics?token=TOPSECRET", Body=ToJson(NewModel()), Headers=Headers
            )
        Log.Equal("request with identifying headers still returns 204", Status, 204)
        Log.Equal("204 stays empty", Body, b"")
        Log.Check("server emits no request log line", Captured.getvalue() == "", repr(Captured.getvalue()))

        Raw = DataFiles(Directory)[0].read_bytes()
        Log.Check("stored file contains no sentinel from the URL or headers",
                  all(Sentinel.encode() not in Raw for Sentinel in Sentinels))
        Log.Check("stored file contains no address, scheme or header names",
                  all(Word not in Raw for Word in (b"127.0.0.1", b"http", b"host", b"user-agent")))
        Record = json.loads(Raw.splitlines()[0])
        Log.Equal("stored record has only version and the nine session fields", set(Record), set(AllowedRecordFields))
        Log.Check("stored record has exactly ten scalar values", len(Record) == 10)
        Log.Check("only version is a string; everything else is a real integer",
                  type(Record["version"]) is str and
                  all(type(Record[Field]) is int for Field in Receiver.SessionFields))

        Bad = b'{"schema":1,"version":"TOPSECRET","sessions":[]}'
        Status, _, ErrorBody = SendRequest(Port, Body=Bad, Headers=JsonHeaders())
        Log.Equal("an invalid report is still 400", Status, 400)
        Log.Check("the error response does not echo the report", b"TOPSECRET" not in ErrorBody)


def Run(Log: Recorder) -> None:
    Log.Write("PaperKite diagnostics collector - offline loopback tests")
    Log.Write("Python " + sys.version.split()[0] + "; stdlib only; temp directories and 127.0.0.1:0 only")
    with tempfile.TemporaryDirectory(prefix="PaperKite-Collector-") as Name:
        Root = Path(Name)
        Log.Write("Temporary directory: " + Root.name)
        with Section(Log, "success"):
            TestSuccess(Log, Root)
        with Section(Log, "rejection"):
            TestRejection(Log, Root)
        with Section(Log, "http-contract"):
            TestHttpContract(Log, Root)
        with Section(Log, "quota-and-rotation"):
            TestQuota(Log, Root)
        with Section(Log, "privacy"):
            TestPrivacy(Log, Root)


def Main(Argv: list[str] | None = None) -> int:
    DefaultLog = Path(__file__).resolve().parents[2] / "dist/windows/PaperKite-0.6.65/evidence/collector.log"
    Parser = argparse.ArgumentParser(description="Run offline loopback tests for ReceiveDiagnostics.py.")
    Parser.add_argument("--log-file", type=Path, default=DefaultLog,
                        help="write the transcript here (default: dist/.../evidence/collector.log)")
    Args = Parser.parse_args(Argv)
    RecorderObject = Recorder(Args.log_file)
    Started = time.monotonic()
    try:
        Run(RecorderObject)
    except Exception:
        RecorderObject.Failed += 1
        RecorderObject.Write("FAIL: unexpected top-level exception")
        for Line in traceback.format_exc().splitlines():
            RecorderObject.Write("  " + Line)
    Elapsed = time.monotonic() - Started
    Result = "PASS" if RecorderObject.Failed == 0 else "FAIL"
    RecorderObject.Write("")
    RecorderObject.Write(f"RESULT: {Result} - {RecorderObject.Passed} checks passed, {RecorderObject.Failed} failed, {Elapsed:.2f}s")
    RecorderObject.Close()
    return 0 if RecorderObject.Failed == 0 else 1


if __name__ == "__main__":
    raise SystemExit(Main())
