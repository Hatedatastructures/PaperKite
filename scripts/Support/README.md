# PaperKite 精简故障上报接收器

`ReceiveDiagnostics.py` 是可选的自建接收端，只用 Python 3.10 或更高版本的标准库。它固定监听
`127.0.0.1`，接收客户端主动上报的脱敏会话统计，不访问其他用户数据，也不向外发请求。

## 启动

```powershell
python scripts/Support/ReceiveDiagnostics.py --data-dir D:\PaperKiteDiagnostics
```

默认端口 8787，用 `--port 0` 可让系统选空闲端口。`--data-dir` 省略时使用
`%LOCALAPPDATA%\PaperKiteDiagnostics`（非 Windows 为 `~/.paperkite-diagnostics`）。
按 Ctrl+C 停止。同一个数据目录只应由一个接收进程使用。

## 接口

`POST /v1/diagnostics`，`Content-Type: application/json`（可带 `charset=utf-8`），
UTF-8 请求体不超过 16384 字节。请求顶层只接受三个键，`sessions` 的每一项都必须有且只有九个数字字段。

```json
{"schema":1,"version":"0.6.62","sessions":[{"network":1,"duration":320,"stalls":2,"recoveries":1,"lost":3,"dropped":4,"rtt":321,"jitter":10,"issue":3}]}
```

| 字段 | 约束 |
| --- | --- |
| `schema` | 整数，必须为 1 |
| `version` | 只含数字和点的字符串，如 `0.6.62` |
| `sessions` | 数组，1 到 12 项 |
| `network` | 按位组合，1 局域网、2 公网直连、4 TURN UDP、8 TURN TLS、16 异地组网。0 表示尚未建立连接 |
| `issue` | 最近的异常类别，0 无、1 卡顿、2 恢复、3 丢包、4 高延迟、5 媒体或输入、6 网络、7 未授权、8 不可用、9 其他、10 文件 |
| `duration` | 会话有效时长，单位为秒 |
| `stalls` `recoveries` `lost` `dropped` | 依次为卡顿次数、恢复次数、丢包数和丢帧数 |
| `rtt` `jitter` | 峰值往返时间与峰值抖动，单位为毫秒 |

会话字段必须是 0 至 4294967295 的 JSON 整数，其中 `network` 最大为 31，`issue` 最大为 10。
重复键、多余键、缺键、尾随数据或非法 UTF-8 都返回 400。超过 16 KiB 返回 413。
内容类型不匹配或带非 identity 的 `Content-Encoding` 返回 415。其他方法返回 405，其他路径返回 404。
缺少 `Content-Length` 返回 411，使用 `Transfer-Encoding` 或长度重复、非法返回 400。成功返回 `204 No Content`。
错误响应为 `{"error":"...稳定代码..."}`，不回显请求内容。被拒绝的请求不写任何记录。

## 保存和限额

每接受一个会话就追加一行紧凑 JSONL。

```text
{"version":"0.6.62","network":1,"duration":320,"stalls":2,"recoveries":1,"lost":3,"dropped":4,"rtt":321,"jitter":10,"issue":3}
```

只写通过校验的版本和九个数值字段。接收器不写 IP、URL、查询串、请求头、Cookie、时间戳或
原始请求体，也关闭了 HTTP 访问日志。数据目录中 `diagnostics.jsonl` 是当前文件，
`diagnostics.jsonl.1` 是最近一次轮换，依此类推。默认每段最多 2,000,000 字节、
最多 5 段（当前加 4 个轮换），所以所有现存文件合计严格不超过 10,000,000 字节。
写满时先删除最旧段再轮换，不截断 JSON 行。`--max-bytes` 和 `--segment-bytes` 主要
供限额测试使用。`--max-bytes` 只能调低，不能超过 10,000,000。

## TLS 部署

接收器只提供回环上的明文 HTTP，不要直接把 8787 暴露到公网。需要跨主机收集时，在
同一台主机前放置 TLS 终止反向代理（如 Caddy 或 nginx），只转发
`/v1/diagnostics` 到 `127.0.0.1:8787`，并在代理层限制请求体、频率和来源。下面的 Caddy 示例只演示请求体限制与路径转发。

```text
collector.example.com {
    request_body {
        max_size 16KB
    }
    handle /v1/diagnostics {
        reverse_proxy 127.0.0.1:8787
    }
}
```

客户端在「设置 → 本机与诊断」打开「允许上传错误摘要」，再从「本地与卡顿日志」中打开预览，核对内容并填写部署地址。上例对应 `https://collector.example.com/v1/diagnostics`，仅本机联调可使用 `http://127.0.0.1:8787`。本服务不含认证，外部访问控制和 TLS 由反向代理负责。反向代理可能记录来源 IP，请单独配置日志策略。

## 验证

```powershell
python scripts/Support/TestDiagnostics.py --log-file dist/windows/PaperKite-0.6.62/evidence/collector.log
```

测试覆盖成功、边界值、全部契约错误、方法/内容类型/长度错误、限额轮换和不记录敏感
输入等隐私约束。最近一次输出见 `dist/windows/PaperKite-0.6.62/evidence/collector.log`。
