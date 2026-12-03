## 通用内容

| 常量 | 值 | 含义 |
| ---- | --- | ---- |
| `SharedFrameSlotCount` | `3` | 共享帧环形槽位数量 |
| `kIdleHeartbeatIntervalMs` | `500` | `SwapChainProcessor` 静态桌面等待超时保活间隔（ms） |
| `sizeof(SharedFrameMetadata)` | `128` | 与 Sunshine 约定的共享帧元数据 ABI 固定大小（字节） |

## C++

### `IndirectDeviceContext::UpdateTargetModesWithinDescription` & `RefreshMonitorModes`
- 路径：`ZakoVDD/Device/MonitorLifecycle.cpp`
- 逻辑：优先通过 `IDD_IS_FUNCTION_AVAILABLE(IddCxMonitorUpdateModes2)` 使用 IddCx 1.10+ 原地更新目标模式；在 Win10 2021（IddCx 1.5）上自动回退至 IddCx 1.0+ 的 `IddCxMonitorUpdateModes`（配合 `CreateTargetMode` 构造 `IDDCX_TARGET_MODE`），避免 `SETMODES` 每次被迫卸载重建显示器。

### `SharedFrameExporter::SanitizePresentQpc`, `RefreshMetadataHeartbeat` & `CloseChannel`
- 路径：`ZakoVDD/Rendering/SharedFrameExporter.h`、`ZakoVDD/Rendering/SharedFrameExporter.cpp`
- 逻辑：
  - `SanitizePresentQpc`：当 `presentDisplayQpc` 为 0 或与当前 `publishQpc` 偏差超过 1 秒（`qpcFrequency`）时回退为 `publishQpc`，避免 IddCx 1.5 v1 时间戳滞后导致消费者误判过期。
  - `RefreshMetadataHeartbeat(bool signalEvent)`：在通道已就绪且至少推送过 1 帧时，持锁通过 `MetadataWriteScope` 刷新 `LastPublishQpc` 与过旧的 `LastPresentQpc`；在 `OpenFrameChannel` 成功返回前以 `signalEvent = true` 调用，确保静态桌面下新接入的 Sunshine 立即拿到新鲜元数据和事件唤醒。
  - `CloseChannel()`：持 `m_ExportMutex` 锁执行幂等通道销毁；解映射前先 `BumpChannelGeneration()` 并在 `MetadataWriteScope` 内 `ClearMetadataPayload` 清零元数据（含 `Magic`），再触发 `SetEvent(m_FrameReadyEvent)` 唤醒仍持有无名复制句柄的消费者，最后释放纹理与内核句柄。

### `SwapChainProcessor::Run` & `RunCore`
- 路径：`ZakoVDD/Rendering/SwapChainProcessor.cpp`
- 逻辑：`E_PENDING` 等待改为 500ms 超时；超时返回 `WAIT_TIMEOUT` 时调用 `m_Exporter->RefreshMetadataHeartbeat(false)` 刷新元数据活性时间戳（不重复触发 `m_FrameReadyEvent`）。`RunCore()` 退出后立即调用 `m_Exporter->CloseChannel()` 通知消费者旧通道已失效；退出 `Run()` 时对 `AvTaskHandle` 做空指针保护后再调用 `AvRevertMmThreadCharacteristics`。

### `InitializeCommandWorkItem`, `ScheduleQueuedCommandWorkItem` & `VirtualDisplayDriverIoDeviceControl`
- 路径：`ZakoVDD/Control/ControlTransport.h`、`ZakoVDD/Control/ControlTransport.cpp`、`ZakoVDD/Device/WdfDeviceLifecycle.cpp`
- 逻辑：`VirtualDisplayDriverDeviceAdd` 创建单个持久化 `WDFWORKITEM`（`ParentObject = Device`、`AutomaticSerialization = FALSE`，不显式设置 `ExecutionLevel`）。收到 `IOCTL_VDD_COMMAND` 时先将命令拷入 FIFO 队列并立即调用 `WdfRequestCompleteWithInformation` 完成 IddCx 持有的 IOCTL 请求，再调度工作项在 `Sleep(10)` 后按 FIFO 顺序消费；若队首为显示器生命周期命令且 `IsAdapterReady()` 尚未就绪，则暂停出队等待 `FinishInit()` 唤醒。

### `IndirectDeviceContext::InitAdapter` & `FinishInit`
- 路径：`ZakoVDD/Device/IndirectDeviceContext.h`、`ZakoVDD/Device/IndirectDeviceContext.cpp`
- 逻辑：`InitAdapter` 在 `m_Adapter != nullptr` 时直接返回，确保 Win10 D3→D0 唤醒不重复调用 `IddCxAdapterInitAsync`；否则将 `m_AdapterReady` 置 `false` 后发起异步初始化。`FinishInit` 应用适配器配置后将 `m_AdapterReady` 置 `true` 并调用 `ScheduleQueuedCommandWorkItem()` 唤醒积压命令。
