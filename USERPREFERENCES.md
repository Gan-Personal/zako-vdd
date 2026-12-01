# USERPREFERENCES

- 目标适配系统：Windows 10 2021（LTSC 2021 / Build 19044）。
- 背景痛点：在 Win10 2021 运行 Sunshine 时，由于共享帧元数据太旧被判无效，主机按 `vdd_producer_discovery_window = 8s`（100ms 重试）空转到超时再回退 DDX，导致加载极慢；用户希望自行修改代码使 ZakoVDD 适配 Win10 2021。
- 当前 Windows 用户具有管理员权限且 UAC 弹窗会自动通过：需要管理员权限的操作（如安装证书、`pnputil`、抓 ETW 日志、启停设备等）可直接编写脚本并以 `Start-Process -Verb RunAs -Wait` 自动执行，无需让用户手动双击运行。
