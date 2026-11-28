# Windows 任务计划程序（无需 Agent）

适合"只管定时跑，不需要自然语言汇报"的场景。

1. `Win + R` → `taskschd.msc` → 右侧「创建基本任务」。
2. 名称填 `disk-janitor`，触发器选「每天」，设置时间（例如 10:00）。
3. 操作选「启动程序」：
   - 程序：`powershell.exe`
   - 参数：`-NoProfile -ExecutionPolicy Bypass -File "C:\path\to\disk-janitor\scripts\clean-drive.ps1" -Apply -Quiet`
   - 起始位置：`C:\path\to\disk-janitor`
4. 勾选「不管用户是否登录都要运行」；**不必**勾选"使用最高权限运行"（脚本只清用户级与系统临时目录，服务重启按需尝试）。
5. 完成后右键任务 →「运行」测试一次，查看 `scripts/clean.log` 与 `scripts/report.json`。

**注意：**

- 路径含空格时必须整体加双引号。
- 想先验证再启用，把参数里的 `-Apply` 去掉，任务就只做干跑。
- 公司/学校托管设备可能禁止计划任务，此时改用 WorkBuddy 自动化或手动执行。
