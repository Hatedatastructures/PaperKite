"""Run two isolated desktop runtimes against the shipped Windows service and proxy fixtures."""
import argparse
import base64
import hashlib
import heapq
import ipaddress
import os
from pathlib import Path
import select
import shutil
import socket
import socketserver
import struct
import subprocess
import tempfile
import threading
import time
from contextlib import ExitStack
from zipfile import ZipFile


def Receive(Conn, N):
    Data = bytearray()
    while len(Data) < N:
        Chunk = Conn.recv(N - len(Data))
        if not Chunk:
            raise EOFError()
        Data.extend(Chunk)
    return bytes(Data)


class Tunnel(socketserver.BaseRequestHandler):
    def handle(Self):
        Conn = Self.request
        Conn.settimeout(5)
        try:
            if Self.server.Socks:
                if Receive(Conn, 1) != b"\x05" or b"\x02" not in Receive(Conn, Receive(Conn, 1)[0]):
                    return
                Conn.sendall(b"\x05\x02")
                if Receive(Conn, 1) != b"\x01":
                    return
                User = Receive(Conn, Receive(Conn, 1)[0])
                Password = Receive(Conn, Receive(Conn, 1)[0])
                if (User, Password) != (b"path-user", b"path-secret"):
                    Conn.sendall(b"\x01\x01")
                    return
                Conn.sendall(b"\x01\x00")
                if Receive(Conn, 4) != b"\x05\x01\x00\x01":
                    return
                Host = str(ipaddress.IPv4Address(Receive(Conn, 4)))
                Port, = struct.unpack("!H", Receive(Conn, 2))
            else:
                Headers = bytearray()
                while not Headers.endswith(b"\r\n\r\n") and len(Headers) < 8192:
                    Headers.extend(Receive(Conn, 1))
                Header = bytes(Headers).split(b"\r\n")
                Method, Authority, _ = Header[0].decode("ascii").split()
                Host, Raw = Authority.split(":")
                Port = int(Raw)
                Authorization = base64.b64encode(b"path-user:path-secret")
                if Method != "CONNECT" or not any(
                    Line.partition(b":")[0].lower() == b"proxy-authorization" and
                    Line.partition(b":")[2].split(maxsplit=1)[-1:] == [Authorization] for Line in Header
                ):
                    Conn.sendall(b"HTTP/1.1 407 Proxy Authentication Required\r\nContent-Length: 0\r\n\r\n")
                    return
            if (Host, Port) != Self.server.Destination:
                return
            with socket.create_connection(Self.server.Destination, 5) as Upstream:
                if Self.server.Socks:
                    Conn.sendall(b"\x05\x00\x00\x01\x7f\x00\x00\x01\x00\x00")
                else:
                    Conn.sendall(b"HTTP/1.1 200 Connection Established\r\n\r\n")
                with Self.server.Lock:
                    Self.server.Tunnels += 1
                Queue, Finish, Serial, Pending = [], {}, 0, 0
                while not Self.server.Stop.is_set():
                    while Queue and Queue[0][0] <= time.monotonic():
                        _, _, Target, Part = heapq.heappop(Queue)
                        Target.sendall(Part)
                        Pending -= len(Part)
                        with Self.server.Lock:
                            Self.server.Samples.append((time.time_ns() // 1_000_000, len(Part)))
                    Wait = min(.2, max(0, Queue[0][0] - time.monotonic())) if Queue else .2
                    if Pending >= 512 * 1024:
                        Self.server.Stop.wait(Wait)
                        continue
                    Matches, _, _ = select.select([Conn, Upstream], [], [], Wait)
                    for Client in Matches:
                        Part = Client.recv(4096 if Self.server.Shape else 65536)
                        if not Part:
                            while Queue:
                                Due, _, Target, Part = heapq.heappop(Queue)
                                Self.server.Stop.wait(max(0, Due - time.monotonic()))
                                Target.sendall(Part)
                            return
                        Target = Upstream if Client is Conn else Conn
                        if Self.server.Shape:
                            # 每条主控隧道双向独立串行化，传播时延不按 recv 次数叠加。
                            Done = max(time.monotonic(), Finish.get(Target, 0)) + len(Part) * 8 / 2_000_000
                            Finish[Target] = Done
                            Pending += len(Part)
                            Serial += 1
                            heapq.heappush(Queue, (Done + .025, Serial, Target, Part))
                            continue
                        Target.sendall(Part)
                        if Self.server.Socks:
                            with Self.server.Lock:
                                Self.server.Samples.append((time.time_ns() // 1_000_000, len(Part)))
        except (OSError, EOFError, ValueError):
            return


def Proxy(Stack, Destination, Socks, Shape=False):
    Server = Stack.enter_context(socketserver.ThreadingTCPServer(("127.0.0.1", 0), Tunnel))
    Server.daemon_threads = True
    Server.Destination, Server.Socks = Destination, Socks
    Server.Samples = []
    Server.Shape = Shape
    Server.Stop, Server.Lock, Server.Tunnels = threading.Event(), threading.Lock(), 0
    Thread = threading.Thread(target=Server.serve_forever, kwargs={"poll_interval": .1}, daemon=True)
    Thread.start()
    Stack.callback(Thread.join, 2)
    Stack.callback(Server.shutdown)
    Stack.callback(Server.Stop.set)
    return Server


def PcpFixture(Sock, Stop, Requests):
    Sock.settimeout(.2)
    while not Stop.is_set():
        try:
            Request, Sender = Sock.recvfrom(256)
        except TimeoutError:
            continue
        if len(Request) != 60 or Request[:2] != b"\x02\x01" or Request[36] != 17:
            continue
        Lifetime, = struct.unpack_from("!I", Request, 4)
        Requests.append((Lifetime, Request[24:36]))
        if not Lifetime:
            continue
        Reply = bytearray(Request)
        Reply[1] = 0x81
        Reply[8:24] = bytes(16)
        struct.pack_into("!H", Reply, 42, 52418)
        Reply[44:60] = bytes(10) + b"\xff\xff" + socket.inet_aton("45.70.10.25")
        Sock.sendto(Reply, Sender)


def Unpack(Archive, Folder):
    Digest = hashlib.sha256(Archive.read_bytes()).hexdigest()
    assert Digest == Archive.with_suffix(Archive.suffix + ".sha256").read_text().split()[0]
    with ZipFile(Archive) as Container:
        assert Container.testzip() is None
        Container.extractall(Folder)
    Children = list(Folder.iterdir())
    return Children[0] if len(Children) == 1 and Children[0].is_dir() else Folder


def FreePort(Kind=socket.SOCK_STREAM):
    with socket.socket(type=Kind) as Bound:
        Bound.bind(("127.0.0.1", 0))
        return Bound.getsockname()[1]


def Spawn(Stack, Exe, Config):
    Process = subprocess.Popen([Exe, "--config", Config], stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, creationflags=subprocess.CREATE_NO_WINDOW)

    def Stop():
        if Process.poll() is None:
            Process.terminate()
        Process.wait(timeout=10)

    Stack.callback(Stop)
    return Process


def Verify(Args, Root):
    App = Unpack(Args.app.resolve(), Root / "app")
    Server = Unpack(Args.server.resolve(), Root / "server")
    Config = Root / "config"
    Test = Root / "test"
    Test.mkdir()
    HubPort, TcpPort, UdpPort = FreePort(), FreePort(), FreePort(socket.SOCK_DGRAM)
    Shell = shutil.which("pwsh.exe") or shutil.which("powershell.exe")
    subprocess.run([
        Shell, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", Server / "New-ServerConfig.ps1",
        "-Directory", Config, "-CertificateName", "127.0.0.1",
        "-HubPort", str(HubPort), "-TurnTcpPort", str(TcpPort), "-UdpPort", str(UdpPort),
        "-Accounts", "-GuestAdmission", "open",
        "-MinPort", "58200", "-MaxPort", "58299",
    ], check=True, stdout=subprocess.DEVNULL)
    Certificate = (Config / "identity/server-pin.sha256").read_text().strip()
    Hub, Turn = Server / "bin/lanremote-hub.exe", Server / "bin/lanremote-turn.exe"
    Invite = subprocess.check_output([Hub, "--config", Config / "hub.conf", "--admin", "invite-account"],
                                     text=True).strip()
    with ExitStack() as Stack:
        OwnedTurn = Spawn(Stack, Turn, Config / "turn.conf")
        OwnedHub = Spawn(Stack, Hub, Config / "hub.conf")
        Destination = ("127.0.0.1", HubPort)
        for _ in range(60):
            try:
                with socket.create_connection(Destination, .5):
                    break
            except OSError:
                if OwnedHub.poll() is not None or OwnedTurn.poll() is not None:
                    raise RuntimeError("packaged Hub or TURN failed at startup")
                time.sleep(.05)
        else:
            raise RuntimeError("packaged Hub did not listen")
        Http = Proxy(Stack, Destination, False)
        Socks = Proxy(Stack, Destination, True, Args.wan)
        if Args.wan:
            print('Test network: 25 ms each way, 2 Mbps per direction per viewer tunnel', flush=True)
        Gateway = Stack.enter_context(socket.socket(type=socket.SOCK_DGRAM))
        Gateway.bind(("127.0.0.1", 0))
        Event, Requests = threading.Event(), []
        Thread = threading.Thread(target=PcpFixture, args=(Gateway, Event, Requests), daemon=True)
        Thread.start()
        Stack.callback(Thread.join, 2)
        Stack.callback(Event.set)
        (Test / "parameters").write_text(
            f"{HubPort} {Http.server_address[1]} {Socks.server_address[1]} {Gateway.getsockname()[1]} "
            f"0 {Certificate} {Invite}\n", encoding="ascii",
        )
        Probe = App / "lr_workspace_hub_probe.exe"
        shutil.copy2(Args.probe, Probe)
        System = Path(os.environ["SystemRoot"])
        Env = {**os.environ,
               "PATH": os.pathsep.join(map(str, [App, System / "System32", System])),
               "GST_PLUGIN_SYSTEM_PATH_1_0": str(App / "gstreamer" / "lib" / "gstreamer-1.0"),
               "GST_PLUGIN_PATH_1_0": "", "GST_REGISTRY_FORK": "no",
               "GST_REGISTRY": str(Test / "registry.bin")}
        Command = [Probe, Test]
        if Args.split:
            Command.append("--split")
        subprocess.run(Command, cwd=App, env=Env, timeout=190, check=True)
        Samples = Test / 'samples.txt'
        if Samples.is_file():
            with Socks.Lock:
                Traffic = tuple(Socks.Samples)
            Report = {}
            for Line in Samples.read_text(encoding='ascii').splitlines():
                Mode, Scene, Start, End = map(int, Line.split())
                Total = sum(N for T, N in Traffic if Start <= T < End)
                print(f'TURN viewer tunnel saver={Mode} scene={Scene} duration={End-Start}ms duplex={Total} bytes')
                assert Total > 0 and 2900 <= End - Start <= 4000
                Report[Mode, Scene] = Total
            assert len(Report) == 6
            for Scene in (0, 1):
                assert Report[1, Scene] < Report[0, Scene], 'no TURN savings for idle or partial updates'
        assert len(Requests) >= 2 and Requests[0][0] == 120 and Requests[1] == (0, Requests[0][1])
        assert Http.Tunnels >= 8 and Socks.Tunnels >= 8
        print(f"PASS packaged service, HTTP CONNECT {Http.Tunnels} tunnels, SOCKS5 {Socks.Tunnels} tunnels, PCP lease release")


if __name__ == "__main__":
    P = argparse.ArgumentParser(description=__doc__)
    P.add_argument("--app", type=Path, required=True)
    P.add_argument("--server", type=Path, required=True)
    P.add_argument("--probe", type=Path, required=True)
    P.add_argument("--split", action="store_true", help="Exercise LAN direct with a proxied Hub")
    P.add_argument("--wan", action="store_true", help="Shape each local viewer proxy tunnel to 2 Mbps and 50 ms RTT")
    with tempfile.TemporaryDirectory(prefix="lanremote-package-probe-") as Temp:
        Verify(P.parse_args(), Path(Temp))
