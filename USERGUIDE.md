# USERGUIDE

## 在 Windows 10 2021 (LTSC 2021 / 19044) 编译与安装 ZakoVDD

### 1. 安装 WDK（若本机尚未安装）
本机已安装 Visual Studio 2022 Community 与 Windows SDK `10.0.22621.0`，编译驱动还需安装对应版本的 WDK（或使用仓库中的 GitHub Actions `.github/workflows/compile.yml` 自动构建）：
1. 下载并安装 **Windows Driver Kit (WDK) for Windows 11, version 22H2 (10.0.22621)**（与 `.github/workflows/compile.yml` 一致：`https://go.microsoft.com/fwlink/?linkid=2272234`）。
2. 安装过程中勾选安装 **WDK Visual Studio Extension (WDK.vsix)** 以集成到 VS 2022。

### 2. 编译驱动
在仓库根目录打开 **x64 Native Tools Command Prompt for VS 2022**，运行：
```cmd
msbuild ZakoVDD.sln /p:Configuration=Release /p:Platform=x64
```
产物位于 `x64\Release\ZakoVDD\`。

### 2.1 云端编译（GitHub Actions）
Fork 仓库 `https://github.com/Gan-Personal/zako-vdd` 已配置两个 Repository secrets：`SIGNING_CERT_PFX`（测试证书 `ZakoVDD_TestSign.pfx` 的单行 Base64）与 `SIGNING_CERT_PASSWORD`（证书口令）。
在 Actions 页选择工作流 **Virtual Display Driver Building** → Run workflow（branch `main`），运行完成后在 Run 详情页底部 Artifacts 下载 `Built-Driver-Release-x64.zip`。
压缩包内容：`x64/Release/ZakoVDD/{ZakoVDD.dll, ZakoVDD.inf, zakovdd.cat, vdd_settings.xml}`、`x64/Release/ZakoVDD.cer`、以及 `tools/vulkan_hdr_*` 诊断工具。其中 `ZakoVDD.cer` 与本地测试证书完全一致（`CN=ZakoVDD Win10 Test Signing`），可直接用于下面的证书导入步骤。

### 3. 安装测试证书并更新驱动
> 若使用自签名测试证书，需先以管理员权限开启测试模式：`bcdedit /set testsigning on` 并重启一次系统。
1. 将 `x64\Release\ZakoVDD\ZakoVDD.cer` 导入到 **本地计算机 → 受信任的根证书颁发机构** 和 **受信任的发布者**。
2. 以管理员权限用 `pnputil /add-driver x64\Release\ZakoVDD\ZakoVDD.inf /install` 或在设备管理器中对 **Zako Display Adapter** 执行“更新驱动程序 → 从磁盘安装”指向新的 `ZakoVDD.inf`。
3. 同步替换 `C:\Program Files\Sunshine\tools\vdd\` 下的驱动包（避免 Sunshine 后续自动回滚到旧版 `2026/9/22` 驱动）。

### 4. Win10 2021 推荐配置
在 `C:\Program Files\Sunshine\config\vdd_settings.xml` 中：
- 保持 SDR 模式（不开启 `HDRPlus` / `SDR10bit`，Win10 IddCx 1.5 不支持虚拟显示器 HDR）；
- 保持 `<HardwareCursor>true</HardwareCursor>`。

### 5. 未来更新 Sunshine 后如何恢复本驱动
更新官方/基地版 Sunshine 时，安装程序通常会覆盖 `C:\Program Files\Sunshine\tools\vdd\`，并可能重新向系统写入官方 `ZakoVDD` 驱动包（例如旧版 `15.0.15.x` 不支持 Sealed Frame Channel，或新版 `99.x/100.x` 在 Win10 上会触发适配器无法启动）。

#### 情况 A：普通 Sunshine 更新（最常见，ABI 未变）
直接双击运行仓库内的一键恢复脚本（或在 PowerShell 中运行）：
```powershell
G:\myPrj\ZakoVDD_win10\scripts\reinstall_zakovdd_win10.bat
```
脚本会自动以管理员权限执行以下操作：
1. 校验并确保测试证书已导入 `LocalMachine\Root` 与 `LocalMachine\TrustedPublisher`；
2. 卸载系统中所有旧版/官方 `zakovdd.inf` OEM 驱动包（防止 `99.x/100.x` 版本号压制 `15.1.x`）；
3. 重新安装本地保留的 `dist\ZakoVDD_15_1\x64\Release\ZakoVDD\ZakoVDD.inf`（`15.1.1130.1720`）；
4. 同步覆盖 `C:\Program Files\Sunshine\tools\vdd\`，防止 Sunshine 再次自动修复覆盖；
5. 重启 `Zako Display Adapter` 并打印当前生效版本号与状态。

#### 情况 B：Sunshine 大版本更新了 Sealed Frame Channel 协议（`sunshine.log` 提示版本不兼容）
1. 在仓库根目录拉取上游最新代码并合并到 `main`：
   ```powershell
   git fetch upstream
   git merge upstream/main
   git push origin main
   ```
   （注意保留 `.github/workflows/compile.yml` 中的 `15.1.MMdd.HHmm` 版本号规则以及 Win10 的 IOCTL FIFO / 幂等 `InitAdapter` / v1 模式更新回退逻辑。）
2. 打开 `https://github.com/Gan-Personal/zako-vdd/actions`，等待最新一次构建成功后下载 `Built-Driver-Release-x64.zip`。
3. 将压缩包解压覆盖到 `G:\myPrj\ZakoVDD_win10\dist\ZakoVDD_15_1\`，然后运行 `scripts\reinstall_zakovdd_win10.bat`。
