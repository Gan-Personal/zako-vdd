# HOW_TO_TEST

## 1. 单元测试（无需 WDK，仅需 VS 2022）
在仓库根目录执行：
```cmd
call tools\mode_refresh_test\build_consumer.bat
call tools\edid_test\build_consumer.bat
```
- 预期：`mode_refresh_test` 全部 10 项 PASS（含 `win10_iddcx15_v1_update_modes_fallback`），`edid_test` 全部 PASS。

## 2. 驱动编译（需安装 WDK for Windows 11 / 10.0.22621+）
在 VS 2022 开发者命令行或 MSBuild 中执行：
```powershell
msbuild ZakoVDD.sln /p:Configuration=Release /p:Platform=x64
```
- 预期：生成 `x64\Release\ZakoVDD\ZakoVDD.dll`、`ZakoVDD.inf`、`zakovdd.cat`、`ZakoVDD.cer`。

## 3. Win10 2021 真机与 Sunshine 端到端验证
1. 安装新编译的驱动证书与 `ZakoVDD.inf`（覆盖旧版 `2026/9/22` 驱动）。
2. 启动 Sunshine 串流，观察 `C:\Program Files\Sunshine\config\sunshine.log`：
   - 不再出现 `sealed producer discovery was unavailable` 或 `no valid VDD producer found (no Meta_* mappings)`；
   - 不再出现 8 秒空转回退 DDX，首帧时间降至 ~1~2 秒以内；
   - 桌面完全静止超过 10 秒后重新发起串流，仍能立即命中 VDD 直采。
3. 切换分辨率/刷新率（触发 `SETMODES`），确认虚拟显示器原地更新且无反复拔插。
