# WorkBuddy 定时任务示例

在 WorkBuddy 里新建"每日 C 盘清理"自动化：

- 名称：`每日 C 盘清理（disk-janitor）`
- 重复：`FREQ=DAILY;BYHOUR=10;BYMINUTE=0`（选电脑通常开着的时段）
- 工作目录：本仓库目录

**任务 prompt：**

> 运行 `powershell.exe -NoProfile -ExecutionPolicy Bypass -File "<仓库目录>\scripts\clean-drive.ps1" -Apply`。
> 然后读取 `<仓库目录>\scripts\report.json`，用不超过 8 行汇报：
> 1. 清理前后 C 盘可用空间（GB）与实际释放量；
> 2. 命中的清理目标数量与估算释放量；
> 3. `residualReportOnly` 里最大的 3 个残留目录（标注"仅提示，未删除"）；
> 4. `errors` 里的异常（若有）。
> 除了脚本白名单内的临时/缓存目录，不要删除任何文件；残留目录只报告，不处理。

**为什么用 Agent 自动化而不是 Windows 任务计划程序：** Agent 会读报告并用自然语言汇总，异常也能被看到；任务计划程序只负责按点触发，适合不需要汇报的场景。

**首次启用建议：** 先不带 `-Apply` 跑一次干跑，确认 `report.json` 里的目标列表符合预期，再加 `-Apply` 开启定时清理。
