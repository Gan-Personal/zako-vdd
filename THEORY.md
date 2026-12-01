# THEORY

## Windows 10 2021 (Build 19044) 与 IddCx 1.5 机制
- **是什么**：Windows 10 2004 ~ 22H2（含 LTSC 2021 / Build 19044）共享 19041 内核基线，系统内置 IddCx 版本为 **1.5（`0x1500`）**，不支持 Win11 22H2+ 引入的 IddCx 1.10 接口（如 `IddCxSwapChainReleaseAndAcquireBuffer2`、`IddCxMonitorUpdateModes2`、`EvtIddCxAdapterCommitModes2` 及 FP16 HDR 管线）。
- **为什么需要适配**：
  1. 驱动编译时虽可针对 IddCx 1.10 头文件构建（`IDDCX_MINIMUM_VERSION_REQUIRED=3`），但在 Win10 运行时必须通过 `IDD_IS_FUNCTION_AVAILABLE` / `IDD_IS_FIELD_AVAILABLE` 回退到 v1 接口（`IddCxSwapChainReleaseAndAcquireBuffer`、`IddCxMonitorUpdateModes` 等）。
  2. 在 IddCx 1.5 下，虚拟显示器仅工作在 SDR（8-bit）路径；若 `SETMODES` 缺少 v1 模式更新回退，每次刷新模式都会触发显示器卸载/重插，造成画面闪烁与通道重建空窗。

## Sunshine VDD 直采发现与元数据新鲜度机制
- **是什么**：新版 Foundation Sunshine 优先通过 `IOCTL_VDD_QUERY_FRAME_CHANNEL_CAPS` 与 `IOCTL_VDD_OPEN_FRAME_CHANNEL` 打开无名句柄的 Sealed Frame Channel，读取 128 字节 `SharedFrameMetadata`（含 `LastPublishQpc`、`LastPresentQpc`、`MetadataSequence` 等字段）；若驱动不支持则回退到旧版 `Global\ZakoVDD_Meta_*` 并在 `vdd_producer_discovery_window`（8s，100ms 轮询）内重试，超时后回退 DDX。
- **为什么需要静态保活**：DWM 在桌面静止时不会持续提交新帧，导致 `SwapChainProcessor` 阻塞在事件等待上、元数据时间戳停滞。通过低频心跳刷新 `LastPublishQpc` 并在 `OpenFrameChannel` 接入时主动刷新与唤醒，可在几乎零额外拷贝开销下保证消费者即时通过新鲜度校验并获取当前帧。

## Windows 10 IddCx 1.5.1 运行时约束（DriverVer、IOCTL 生命周期与 D3 幂等）
- **`DriverVer` 约束**：在 Windows 10 21H2/22H2 上，INF 中 `DriverVer` 主版本号为 `99.x` 或 `100.x` 会导致 IddCx 运行时永不触发 `EvtIddCxAdapterInitFinished`，后续 `IddCxMonitorCreate` 返回 `STATUS_OPERATION_IN_PROGRESS` (`0xC0000476`)；使用低版本段（如 `15.1.x.x`）即可正常完成适配器启动。
- **IOCTL 生命周期约束**：Win10 IddCx 1.5.1 不允许在 `EvtIddCxDeviceIoControl` 回调栈内或该 IOCTL 仍处于挂起态时调用 `IddCxMonitorCreate` 等显示器 DDI，否则返回 `0xC0000476`。必须先将命令转存 FIFO 并完成 IOCTL 请求，再由持久化被动工作项在适配器就绪后执行；且不可在 UMDF `WDFWORKITEM` 上显式设置 `ExecutionLevel`（Win10 返回 `STATUS_WDF_EXECUTION_LEVEL_INVALID` / `0xC0200211`）。
- **D3→D0 幂等约束**：IddCx 适配器注册在设备进入 D3 后仍保持有效，D0 唤醒时重复调用 `IddCxAdapterInitAsync` 会在 Win10 上返回 `STATUS_ALREADY_REGISTERED` (`0xC0000718`)，因此适配器初始化必须对设备生命周期幂等。
