#!/usr/bin/env python3
"""Repeatable PaperKite Terminal V2 throughput, SHA-256 integrity, and RSS benchmark."""
import hashlib
import json
import pathlib
import subprocess
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent


def RunBench(Lines: int) -> dict:
    Payload = "".join(
        f"line {I:06d} hello paperkite terminal benchmark 0123456789abcdef\r\n"
        for I in range(1, Lines + 1)
    )
    Data = Payload.encode("utf-8")
    ExpectedSha = hashlib.sha256(Data).hexdigest()
    Js = r"""
const crypto = require('crypto');
const fs = require('fs');
const path = require('path');
const { StreamOscScanner, ParseOsc633, CommandStore } = require(path.resolve('assets/terminal/shellIntegration.js'));
const raw = fs.readFileSync(0);
const text = raw.toString('utf8');
const hash = crypto.createHash('sha256');
const store = new CommandStore(200);
const t0 = performance.now();
let firstChunkMs = -1;
let peakRss = process.memoryUsage().rss;
const scanner = new StreamOscScanner((num, body) => {
  if (num === 633) store.handleEvent(ParseOsc633(body, ''), 0, null, Date.now());
});
let chunks = 0;
for (let i = 0; i < raw.length; i += 32768) {
  const slice = raw.subarray(i, Math.min(i + 32768, raw.length));
  hash.update(slice);
  scanner.feed(slice.toString('utf8'));
  chunks++;
  if (firstChunkMs < 0) firstChunkMs = performance.now() - t0;
  if (chunks % 16 === 0) {
    const rss = process.memoryUsage().rss;
    if (rss > peakRss) peakRss = rss;
  }
}
const dt = performance.now() - t0;
const rssEnd = process.memoryUsage().rss;
if (rssEnd > peakRss) peakRss = rssEnd;
console.log(JSON.stringify({
  bytes: raw.length,
  chunks32k: chunks,
  firstChunkMs: Number(firstChunkMs.toFixed(3)),
  elapsedMs: Number(dt.toFixed(3)),
  throughputMiBPerSec: Number(((raw.length / (1024 * 1024)) / (dt / 1000)).toFixed(2)),
  peakRssMiB: Number((peakRss / (1024 * 1024)).toFixed(2)),
  sha256: hash.digest('hex'),
  droppedBytes: raw.length - Buffer.byteLength(text, 'utf8'),
}));
"""
    T0 = time.perf_counter()
    Proc = subprocess.run(
        ["node", "-e", Js], input=Data, capture_output=True, cwd=str(ROOT), check=True
    )
    WallMs = (time.perf_counter() - T0) * 1000.0
    Result = json.loads(Proc.stdout.decode("utf-8").strip())
    Result["lines"] = Lines
    Result["sha256Match"] = Result["sha256"] == ExpectedSha
    Result["totalWallMs"] = round(WallMs, 3)
    return Result


def main() -> None:
    Report = {
        "node": subprocess.check_output(["node", "-v"], text=True).strip(),
        "runs": [RunBench(20000), RunBench(100000)],
    }
    print(json.dumps(Report, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
