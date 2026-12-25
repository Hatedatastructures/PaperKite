#!/usr/bin/env python3
"""自动从仓库源码、版本清单与验收证据目录生成 PaperKite 状态摘要报告。"""

from __future__ import annotations

import json
import re
from datetime import datetime, timezone
from pathlib import Path


def main() -> int:
    repo = Path(__file__).resolve().parents[2]
    pubspec = (repo / "pubspec.yaml").read_text(encoding="utf-8")
    ver_match = re.search(r"^version:\s*(\S+)", pubspec, re.M)
    version = ver_match.group(1) if ver_match else "unknown"

    evidence_root = repo / "docs" / "Evidence" / "0.6.65-checklist"
    evidence_root.mkdir(parents=True, exist_ok=True)

    caps_file = repo / "cpp" / "include" / "base" / "Capabilities.hpp"
    caps_text = caps_file.read_text(encoding="utf-8") if caps_file.exists() else ""
    uses_strict_builder = "BuildHostCapabilities" in caps_text

    inbound_text = (
        repo / "cpp" / "src" / "platform" / "windows" / "runtime" / "InboundTools.cpp"
    ).read_text(encoding="utf-8")
    fakes_wol = "Cap::WakeOnLan" in inbound_text

    ctest_log = evidence_root / "ctest-summary.txt"
    ctest_text = ctest_log.read_text(encoding="utf-8-sig") if ctest_log.exists() else "未运行"

    gate_file = evidence_root / "latency-gate" / "summary.json"
    gate_data = json.loads(gate_file.read_text(encoding="utf-8-sig")) if gate_file.exists() else {}

    lan_file = evidence_root / "lan-ab" / "lan-ab-summary.json"
    lan_data = json.loads(lan_file.read_text(encoding="utf-8-sig")) if lan_file.exists() else {}

    lines = [
        f"# PaperKite 状态自动摘要（{version}）",
        "",
        f"生成时间（UTC）：{datetime.now(timezone.utc).strftime('%Y-%m-%d %H:%M:%SZ')}",
        "",
        "## 关键自检",
        "",
        f"- 严格能力位构建器 `BuildHostCapabilities`: {'✅ 已启用' if uses_strict_builder else '❌ 未启用'}",
        f"- `InboundTools.cpp` 虚报 `WakeOnLan`: {'❌ 存在' if fakes_wol else '✅ 已移除'}",
        f"- Sigstore 构建来源证明 (`release.yml`): {'✅ 已接入' if 'attest-build-provenance' in (repo / '.github' / 'workflows' / 'release.yml').read_text(encoding='utf-8') else '❌ 未接入'}",
        f"- 设备能力缓存与降级规则表 (`packaging/Windows/codec_quirks.json`): {'✅ 已就绪' if (repo / 'packaging' / 'Windows' / 'codec_quirks.json').exists() else '❌ 缺失'}",
        f"- 可脚本化 CLI (`cpp/src/cli/Main.cpp`): {'✅ 已实现' if (repo / 'cpp' / 'src' / 'cli' / 'Main.cpp').exists() else '❌ 缺失'}",
        "",
        "## CTest 摘要",
        "",
        "```text",
        ctest_text.strip(),
        "```",
        "",
        "## LatencyLab 回环门禁",
        "",
    ]
    if gate_data:
        lines.append("| 模式 | 首帧 ms | 样本数 | 输入 P50 ms | 输入 P95 ms |")
        lines.append("| --- | ---: | ---: | ---: | ---: |")
        for mode, stats in gate_data.items():
            lines.append(
                f"| `{mode}` | {stats.get('firstFrameMs', '-')} | {stats.get('samples', '-')} | "
                f"{stats.get('inputP50Ms', '-')} | {stats.get('inputP95Ms', '-')} |"
            )
    else:
        lines.append("_尚无本轮 `latency-gate/summary.json` 数据。_")

    lines += ["", "## 双机局域网实测与 UU 对照状态", ""]
    if lan_data:
        rtts = lan_data.get("networkRttMs", [])
        if rtts:
            rtts_sorted = sorted(rtts)
            p50 = rtts_sorted[len(rtts_sorted) // 2]
            lines.append(f"- 局域网 ICMP RTT ({lan_data.get('localHost')} → {lan_data.get('remoteHost')}): n={len(rtts)}, P50={p50} ms, max={max(rtts_sorted)} ms")
        uu = lan_data.get("uuBaseline", {})
        lines.append(f"- UU 对照臂 ({uu.get('installedVersion', 'unknown')}): `{uu.get('status', 'pending')}` — {uu.get('reason', '')}")
    else:
        lines.append("_尚无本轮 `lan-ab/lan-ab-summary.json` 数据。_")

    lines += [
        "",
        "## 未验/延后项（诚实口径）",
        "",
        "- 局域网唤醒 WOL：按本次任务指令跳过，能力位已明确置为 false。",
        "- UU 远程 4.52.0.7792 同条件光学 `t10`（高速摄像/光电二极管）A/B：需外部硬件测量。",
        "- 真实 macOS / iOS / Linux 被控端：尚未交付。",
        "",
    ]

    out_path = evidence_root / "status-report.md"
    out_path.write_text("\n".join(lines), encoding="utf-8")
    print(f"Wrote {out_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
