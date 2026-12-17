# 遥控器日志采集

## A8 Mini 的 4G 链路切换与 Android 硬解

在 Ubuntu 脚本目录打开终端，准备好 ADB 和 Python 3。遥控器预留至少 1 GiB，安装本版 QGC。**在地面停机状态测试，启动采集会重启 QGC。**

**1. 接 USB，授权调试后启动。**

```bash
adb devices
bash ./rouke-diagnostics-capture.sh fpv-start
```

**2. 确认增强诊断已启用后拔掉 USB。** 看到“采集已启动并通过独立 ADB 会话检查”后拔线。如果提示“未看到 FPV 增强诊断标记”，先用 `finish` 导出，核对是否已安装本版 APK。设备保持供电，QGC 保持前台。等通信恢复，将 A8 Mini 视频放到主视图。

| 顺序 | 操作 | 记录画面 |
|---|---|---|
| 1 | 选择 local，等 30 秒 | 第一路能否连续播放 |
| 2 | 切到 4G，保持 90 秒 | 飞控是否连接，视频是黑屏、停在上一帧还是正常播放 |
| 3 | 切回 local，等 30 秒 | 第一路是否恢复 |

**3. 接回 USB，导出日志。** 采集默认持续 20 分钟，导出时自动停止。直接提供终端打印的 `rouke-diagnostics-*.tar.gz` 和三个阶段的画面情况。

```bash
bash ./rouke-diagnostics-capture.sh finish
```

| 文件 | 内容 |
|---|---|
| `fpv-summary.txt` | 核对 `latencyMs` 是否按 25 → 200 → 25 变化。逐次对照 RTP 入流、压缩帧、关键帧、解码器输出、显示端首帧及错误 |
| `fpv-stats.tsv` | 表格记录 RTP 收包、判丢、迟到、重复、抖动、编码规格、参数集与关键帧的采样序列。持续有数据时约每 2 秒采样 |
| `fpv-timeline.txt` | USB 状态、链路切换、TCP 连接、飞控心跳、第一路地址和管线启动 |
| `fpv-rtsp.txt`、`fpv-decoder.txt` | RTSP 协商、RTP 接收、解包、MediaCodec 和 GL 渲染日志，含两路视频 |
| `device/` | 原始 logcat、采集时间线、路由、套接字队列、网络计数器及系统编解码器快照 |

测试后正常退出并重开 QGC，恢复日常日志量。

## Rouke 校时诊断

同时采集 QGC 和远端设备，核对“请求是否发出、设备是否收到、系统时间是否实际改变”。**无载荷和有载荷各做一组，分别导出，所有包一起提交。**

## 准备

- Ubuntu 安装 ADB、SSH，遥控器开启 USB 调试并授权，剩余空间至少 1 GiB。QGC APK 需带 `schema=5`、`reservePolicy=ignored` 诊断标记。
- 电脑通过独立网络访问机载电脑；拔掉遥控器 USB 后，SSH 路径仍须可用，不能仅靠 USB 联网。提前确认 SSH 账号、地址或已有 SSH 配置别名。
- 记录本机时间和时区、Rouke 控制 IP/UDP 端口及 `payload_addr`。**先关闭 QGC 或断开其控制连接，启动远端采集后再让 QGC 连接**，避免首次自动校时发生在采集之前。
- SSH 采集在远端后台运行，断开 SSH 后继续；设备掉电或重启会中断。脚本不发送校时命令，不修改设备时间、网络或远端服务，不自动提权。
- 远端有 `tcpdump` 且账号具备抓包权限时才抓取 UDP 8888、TCP 5000/6000/30002/10086；抓包约 32 MB 轮转，过长测试可能覆盖早期数据。`journal`、进程和网络信息按可用权限采集，缺项写入状态记录。

在脚本所在目录打开终端，将下面账号和地址替换为实际值；也可填写 SSH 配置别名：

```bash
osdk_host='user@机载电脑IP'
psdk_host='user@载荷IP'
adb devices
```

`osdk`、`psdk` 只是本次采集的设备标签，不会改变任何协议目标或设备角色。

确认 ADB 授权后先拔掉 USB。**在 USB 拔出、SSH 可达时启动远端采集，再接 USB 启动 QGC 采集**；远端采集已在后台运行，随后 USB 插拔造成的断链不会依赖 SSH 会话继续维持。

## 第一组：载荷不接入

保持机载电脑、无人机运行，载荷整机不接入；记录载荷是未上电还是断线，不能用“关闭视频”代替。

**1. 先采机载电脑，再采遥控器。**

```bash
bash ./rouke-diagnostics-capture.sh ssh-start osdk "$osdk_host"
# 远端启动成功后，接上遥控器 USB，再执行下一条。
bash ./rouke-diagnostics-capture.sh start
```

`start` 会重启 QGC。看到“采集已启动并通过独立 ADB 会话检查”后，拔掉 USB；若启动检查失败，保持连接，先执行 `finish` 导出日志。

**2. 等通信恢复，观察自动校时，再手动一次。**

保持 QGC 前台，记录机载电脑自动校时的结果和时刻；打开设备校时页，对机载电脑手动点击一次“同步时间”，记录等待、回执或超时。首次超时后可再手动重试一次，并记录次数及结果。不要在组内重启 QGC，也不要把载荷接入。

**3. 先导出远端，再接回 USB 导出 QGC。**

```bash
bash ./rouke-diagnostics-capture.sh ssh-finish osdk "$osdk_host"
# 查看输出的远端结束时间快照，再接回同一遥控器的 USB。
bash ./rouke-diagnostics-capture.sh finish
```

首次设备真实时间见 `clock-samples.txt` 开头，结束时间见 `snapshot-finish.txt`。QGC 显示成功与设备系统时间实际改变分开记录。

## 第二组：载荷接入

第一组全部导出后，重新关闭 QGC 或断开其控制连接，接入载荷，开始新一组采集。机载电脑仍须采集；能通过独立网络 SSH 到载荷时，再同时采载荷：

```bash
bash ./rouke-diagnostics-capture.sh ssh-start osdk "$osdk_host"
bash ./rouke-diagnostics-capture.sh ssh-start psdk "$psdk_host"  # 可选
bash ./rouke-diagnostics-capture.sh start
```

按第一组顺序拔 USB、等通信恢复，记录自动校时及机载电脑手动校时一次的结果。额外操作载荷校时时，注明目标与时刻。结束后分别执行已启动目标的 `ssh-finish`，再接 USB 执行 `finish`；不要与第一组共用同一次采集。

## 导出、状态与选项

默认导出到 Ubuntu 用户主目录，SSH 包与 QGC 包独立保存，不会自动合并：

- QGC：`rouke-diagnostics-*.tar.gz` 及同名原始目录。
- 远端：`rouke-ssh-osdk-*.tar.gz`、可选 `rouke-ssh-psdk-*.tar.gz`；远端原始目录保留。

填写 QGC 输出目录的 `observation.txt`，标明组别、各包名称、USB 拔插/通信恢复时间、操作目标与次数、QGC 结果和远端实际时间。修改后重新打包，再提交**两组的全部压缩包**：

```bash
log_dir="$HOME/rouke-diagnostics-实际目录名"
tar -czf "$log_dir.tar.gz" -C "$(dirname "$log_dir")" "$(basename "$log_dir")"
```

| 命令或选项 | 用途 |
|---|---|
| `status` | USB 已连接时查询遥控器采集状态 |
| `ssh-status osdk "$osdk_host"` | 通过 SSH 查询该远端采集；载荷同理使用 `psdk` |
| `ROUKE_CAPTURE_SECONDS` | 默认 1200 秒，允许 180～3600 秒，从各自 `start` 计时 |
| `ROUKE_CAPTURE_OUTPUT_DIR` | 本地导出目录，默认 `$HOME` |
| `ROUKE_SSH_PORT` | 可选 SSH 端口；同一目标的 start/status/finish 使用相同设置 |
| `ANDROID_SERIAL` | 多台 Android 设备时指定遥控器 |
| `ROUKE_CAPTURE_VERBOSE_VIDEO=1` | 视频专项才开启详细日志；校时测试保持默认 |

选项放在命令前，例如 `ROUKE_SSH_PORT=2222 bash ./rouke-diagnostics-capture.sh ssh-start osdk "$osdk_host"`。导出失败时保持目标可连接，再执行相应 `finish`。采集结束后正常退出并重新打开 QGC，恢复日常日志量。

## 文件与时间对齐

| 文件 | 用途 |
|---|---|
| QGC `index-time-sync.txt` | 自动触发、目标、发送、回执 code、请求序号和超时 |
| QGC `index-payload.txt`、`index-53022-raw.txt` | UDP/53022、分片、内层校验及回应；HEX 是应用接收记录，不是网卡 pcap |
| QGC `index-video.txt`、`index-rc.txt`、`index-network.txt` | 原有视频、遥控输入及网络诊断 |
| QGC `device/`、`coverage.txt`、`index-readme.txt` | 原始日志、采集覆盖范围和索引解释，须与索引一起保留 |
| SSH `clock-samples.txt` | 约每秒记录 epoch、带时区的墙钟及 uptime，查看校时前后的真实变化 |
| SSH `snapshot-start.txt`、`snapshot-finish.txt` 及进程/网络快照 | 时间、运行进程及可读执行文件哈希、socket 和路由 |
| SSH `process-log-destinations.txt`、`application-log-tails/` | 控制进程的输出位置；输出到可读普通文件时保留末尾最多 256 KiB，不读取运行中的管道 |
| SSH `control.pcap*`、`journal.txt`、`capture-status.txt` | 限定控制端口的网络包、可用系统日志及权限/工具缺项；缺文件不等于没有通信 |

**校时会让墙钟跳变，先按每台设备自身的 boot 标识、uptime/elapsed 排序，再看 epoch/wall 的变化。** 不同设备的 uptime 起点不同，不能直接互减来算延迟；跨设备结合共同命令、目标、报文内容与各自时间采样关联。pcap 的墙钟时间也可能跳变，不能仅按日期排序判断先后。

排除 USB 插拔期间的通信变化，分别分析无载荷和有载荷的有效区间。抓包和日志只能说明对应节点发生了什么，最终以机载电脑实际系统时间核对校时结果。
