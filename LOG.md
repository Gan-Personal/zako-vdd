# LOG

## [2026-11-30] ingest | 初始化项目文档
创建并初始化 MMD 文档集（LOG.md、CODE.md、THEORY.md、REFERENCES.md、USERPREFERENCES.md、USERGUIDE.md、ARCHITECTURE.md、HOW_TO_TEST.md），开始调研 ZakoVDD 适配 Windows 10 2021 (LTSC 2021 / Build 19044) 方案。

## [2026-11-30] update | 完成 Windows 10 2021 (IddCx 1.5) 核心代码适配与单元测试验证
- 检查本机 `C:\Program Files\Sunshine\config\sunshine.log` 与已安装的 `C:\Windows\System32\drivers\UMDF\ZakoVDD.dll`（2026-09-22 旧版，不含 Sealed Frame Channel），确认 8 秒空转由旧版驱动不支持 Sealed Frame Channel 且回退旧 `Meta_*` 通道失败导致。
- 在 `ZakoVDD/Device/MonitorLifecycle.cpp` 为 `UpdateTargetModesWithinDescription` 与 `RefreshMonitorModes` 补充 IddCx 1.5 的 `IddCxMonitorUpdateModes` (v1) 回退路径，并在 `tools/mode_refresh_test/mode_refresh_test.cpp` 增加 `win10_iddcx15_v1_update_modes_fallback` 用例（10/10 通过）。
- 在 `ZakoVDD/Rendering/SharedFrameExporter.h` / `.cpp` 与 `ZakoVDD/Rendering/SwapChainProcessor.cpp` 增加静态桌面 500ms 元数据保活心跳（`RefreshMetadataHeartbeat`）、`OpenFrameChannel` 首次连接时间戳刷新与事件唤醒、以及 IddCx 1.5 v1 `PresentDisplayQPCTime` 异常偏差（>1s）钳制回退。
- 本机已安装 VS 2022 Community + Windows SDK 10.0.22621.0，尚未安装 WDK；`mode_refresh_test`（10/10）与 `edid_test` 均已通过。

## [2026-11-30] update | 配置 Fork 仓库与 GitHub Actions 自动自签名编译
- 修改 `.github/workflows/compile.yml`：未配置 `SIGNING_CERT_PFX` 时自动生成临时自签名代码签名证书，对 `ZakoVDD.dll` 与 `inf2cat` 重建后的 `zakovdd.cat` 签名并导出 `ZakoVDD.cer`。
- 将 `origin` 切换为 `https://github.com/Gan-Personal/zako-vdd.git`（保留 `upstream` 为 `https://github.com/qiin2333/zako-vdd.git`），提交并推送 Win10 2021 适配改动以触发云端编译。

## [2026-11-30] update | Fork 仓库配置测试签名 Secrets 并完成首次云端编译
- 在 Fork 仓库 `Gan-Personal/zako-vdd` 的 Repository secrets 中新增 `SIGNING_CERT_PASSWORD`（测试证书口令）与 `SIGNING_CERT_PFX`（本地 `ZakoVDD_TestSign.pfx` 的 3488 字符单行 Base64），两项名称与 `.github/workflows/compile.yml` 中 `secrets.SIGNING_CERT_*` 一致。
- 启用 Fork 仓库 Actions（"I understand my workflows, go ahead and enable them"），手动触发工作流 `Virtual Display Driver Building`（branch `main`，commit `190dbbd`）。
- Run `46455093434` 结论 success：Build 驱动、内置 EDID 测试、模式刷新恢复测试、Vulkan HDR 诊断、版本戳、证书签名、产物上传全部通过。
- 产物 `Built-Driver-Release-x64.zip`（484,291 字节）下载至 `C:\Users\GanGan\Downloads\Built-Driver-Release-x64.zip`；包内 `ZakoVDD.cer` 与本地测试证书 SHA256 完全一致（subject `CN=ZakoVDD Win10 Test Signing`，thumbprint `7E8EC3279DECB73A5DF3E3938D676A87746F3DE3`），确认云端用的是上传的测试证书而非临时自签名证书。

## [2026-12-01] update | 修复 Win10 19044 上 IddCxAdapterInitAsync 永久卡在 STATUS_OPERATION_IN_PROGRESS (0xC0000476)
- 通过 ETW 追踪 `ZakoTech.VDD` 定位到：`IddCxAdapterInitAsync` 返回 `0x0` 但 `EvtIddCxAdapterInitFinished` 永不触发，导致 `IddCxMonitorCreate` 报 `-1073740682`（`0xC0000476` = `STATUS_OPERATION_IN_PROGRESS`）。
- 对比本机其余可正常工作的虚拟显示器（Parsec/Todesk/MuMu）发现：`ZakoVDD.inf` 的 `[MyDevice_DeviceSecurity]` 设置为 `D:P(A;;GA;;;SY)(A;;GA;;;BA)`，缺少 `(A;;GA;;;UD)`（`USER_MODE_DRIVERS`），在 Win10 19044 上阻断了 UMDF/IddCx 完成适配器初始化。
- 将 `ZakoVDD/ZakoVDD.inf` 的 `Security` 更新为 `D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;UD)`，在保持限制普通用户进程访问的前提下恢复 Win10 UMDF 适配器初始化。

## [2026-12-01] update | 修复 Win10 IddCx 1.5.1 下 IOCTL 同步调用 IddCxMonitorCreate 报 STATUS_OPERATION_IN_PROGRESS (0xC0000476)
- 根因确认：在 Windows 10 (IddCx 1.5.1) 上，于 `EvtIddCxDeviceIoControl` 回调栈内同步调用 `IddCxMonitorCreate` / `IddCxMonitorDeparture` 会触发重入限制并返回 `STATUS_OPERATION_IN_PROGRESS` (`0xC0000476`)。
- 修改 `ZakoVDD/Control/ControlTransport.cpp`：将 `IOCTL_VDD_COMMAND` 的命令分发改为通过 `WDFWORKITEM`（`VddCommandWorkItemCallback`）在 `EvtIddCxDeviceIoControl` 栈外异步执行，并在命令完成后调用 `WdfRequestCompleteWithInformation` 完成请求。

## [2026-12-01] update | 定位真正根因（DriverVer 99.x/100.x + IOCTL 生命周期 + D3 幂等）并完成 Win10 LTSC 2021 实机直采验证
- 排查 `upstream/win10`（`v0.15.10`）历史提交与 `docs/win10-release-checklist.md`，确认 Win10 上 `EvtIddCxAdapterInitFinished` 永不触发的真正根因是 INF `DriverVer` 使用了 `99.x / 100.x` 版本号段（Win10 IddCx/dxgkrnl 运行时兼容性检查会阻断适配器启动）。
- 在 `ZakoVDD/Control/ControlTransport.h` / `.cpp`、`ZakoVDD/Device/WdfDeviceLifecycle.cpp`、`ZakoVDD/Device/IndirectDeviceContext.h` / `.cpp` 移植并完善三项 Win10 关键修复（commit `823bb41`）：
  1. 设备创建时初始化持久化 `WDFWORKITEM`（不设置 `ExecutionLevel`）与 FIFO 命令队列；`IOCTL_VDD_COMMAND` 先入队并立即 `WdfRequestCompleteWithInformation`，再异步调度工作项消费，彻底避免 IddCx 回调/挂起请求生命周期冲突（`0xC0000476`）。
  2. 为 `CREATEMONITOR`/`DESTROYMONITOR`/`REFRESHMODES`/`SETMODES` 增加 `IsAdapterReady()` 回调驱动门控，待 `FinishInit()` 置位就绪后再自动唤醒队列。
  3. `IndirectDeviceContext::InitAdapter()` 增加 `m_Adapter != nullptr` 幂等判断，避免 Win10 D3->D0 唤醒时重复 `IddCxAdapterInitAsync` 返回 `STATUS_ALREADY_REGISTERED` (`0xC0000718`)。
- 更新 `.github/workflows/compile.yml`（commit `c035e40`）：将非 tag 构建版本号由 `99.MM.dd.HHmm` 改为 `15.1.MMdd.HHmm`，tag 构建前缀由 `100` 改为 `15`。
- 云端构建出 `15.1.1130.1720` 并自动卸载旧版 `ZakoVDD` OEM 包后安装至 `ROOT\DISPLAY\0001` 与 `C:\Program Files\Sunshine\tools\vdd\`：
  - ETW 验证 `EvtIddCxAdapterInitFinished` 正常触发，`CREATEMONITOR` 成功拉起 `DISPLAY\ZAK2333\1&15ECD195&5&UID256`（`Status=OK, Problem=CM_PROB_NONE`）。
  - Moonlight + Foundation Sunshine 实机串流验证通过：`sunshine.log` 在 **10ms** 内打开 Sealed Frame Channel（`channel=sealed selection=sealed_opened access=duplicated_handles producer_slots=3`），附加光标通道，会话创建后 **1014 ms** 发送首帧关键帧，彻底消除 8 秒空转与 DDX 回退。

## [2026-12-01] update | 清理临时诊断产物并新增 Sunshine 更新后一键恢复脚本
- 清理 `dist/` 下所有临时 ETW 追踪与诊断日志（仅保留本地已验证的 `dist/ZakoVDD_15_1/` 驱动包）及 `tmp/` 目录，并在 `.gitignore` 中忽略 `.pi/`、`dist/`、`tmp/`。
- 新增 `scripts/reinstall_zakovdd_win10.ps1` 与 `scripts/reinstall_zakovdd_win10.bat`，支持未来 Sunshine 更新覆盖驱动后一键卸载冲突 OEM 包、重装 `15.1.x` 驱动并同步 `C:\Program Files\Sunshine\tools\vdd\`。
- 更新 `USERGUIDE.md` 补充未来更新 Sunshine 后的两种恢复流程。

## [2026-12-03] update | 修复 Sealed Frame Channel 销毁时未作废旧元数据与未唤醒消费者导致的画面静默卡死隐患
- 在 `ZakoVDD/Rendering/SharedFrameExporter.h` / `.cpp` 新增持锁幂等方法 `CloseChannel()`（替代原无锁 `Teardown()`）：在释放纹理和 `UnmapViewOfFile` 之前，先递增 `m_ChannelGeneration`、在 `MetadataWriteScope` 内 `ClearMetadataPayload(m_MetaView)` 清零 `Magic` 等字段，并调用 `SetEvent(m_FrameReadyEvent)` 主动唤醒仍持有无名复制句柄的消费者，避免 SwapChain 重建后 Sunshine 静默停在旧通道最后一帧。
- 在 `ZakoVDD/Rendering/SwapChainProcessor.cpp` 的 `SwapChainProcessor::Run()` 中，`RunCore()` 退出后立即调用 `m_Exporter->CloseChannel()`，确保交换链异常退出（如 `DXGI_ERROR_ACCESS_LOST`）时消费者第一时间感知并重连新通道。
- 本地单元测试 `mode_refresh_test`（10/10）与 `edid_test` 全部通过。
