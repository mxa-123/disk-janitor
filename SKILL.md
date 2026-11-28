---
name: disk-janitor
description: 安全清理 Windows C 盘的通用 Agent 技能：白名单目录 + 排除表 + 默认干跑 + JSON 报告，可配置、可定时。用于清理 C 盘、释放空间、清临时/缓存/崩溃转储/浏览器缓存/回收站，或配置定期自动清理。绝不删除系统核心文件、用户文档或运行中的程序数据。适用于 WorkBuddy、Claude Code、Cursor、Codex、OpenClaw 等任何能执行 PowerShell 的 Agent。
agent_created: true
---

# disk-janitor（C 盘清理）

给 AI Agent 用的 Windows 磁盘清理技能。核心不是"删得更多"，而是**删得可证明安全**。

## 安全模型（五条铁律）

1. **白名单**：只有 `config/targets.json` 里列出的临时/缓存目录会被处理；路径必须落在 `TEMP / Windows Temp / Prefetch / SoftwareDistribution / LocalAppData / RoamingAppData / ProgramData` 这几个根之下。桌面、文档、下载、用户目录根、Windows 根、Program Files 一律拒绝。
2. **默认干跑**：不带 `-Apply` 时**一个文件都不删**，只统计并写 JSON 报告。要真正删除必须显式加 `-Apply`。
3. **排除表**：`excludeDirs` / `excludeFiles` 保护正在运行的 Agent 状态（如 `%TEMP%\workbuddy-*` 与 `acc-product-config-*.json`），避免删掉后下一次自动化任务启动失败。
4. **不碰占用中的文件**：大目录用 `robocopy /MIR /XJ /R:0 /W:0` 清空，被锁定的文件自动跳过；不用 `Remove-Item -Recurse` 批量硬删。
5. **只报告不删除的残留扫描**：大体积 Roaming/Local 残留目录只列清单，人工确认后再处理。

## 快速开始

```powershell
# 1. 干跑：不写 -Apply 就是干跑，看会清什么（不删任何东西）
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\clean-drive.ps1

# 2. 确认无误后真正清理
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\clean-drive.ps1 -Apply

# 3. 自定义配置 / 报告位置
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\clean-drive.ps1 `
  -Apply -ConfigPath .\config\targets.json -ReportPath .\report.json
```

每次运行会写 `scripts/clean.log`（追加）和 `scripts/report.json`（覆盖）。报告中 `mode` 为 `dryrun` 或 `apply`，`targets[]` 含每个目标的命中文件数与字节数，`residualReportOnly[]` 是**仅报告**的残留目录，`errors[]` 是异常。

## 配置

`config/targets.json` 是唯一白名单。字段：

| 字段 | 含义 |
|---|---|
| `targets[].kind` | `mirror` = 清空整个目录；`files` = 只删匹配 `pattern` 的文件 |
| `targets[].path` | 支持 `%TEMP%` / `%LOCALAPPDATA%` / `%WINDIR%` 等环境变量 |
| `targets[].services` | 清理前停止、清理后必定重启的服务（如 `wuauserv`、`bits`） |
| `excludeDirs` / `excludeFiles` | 通配符排除，作用于所有目标 |
| `recycleBin` | `-Apply` 时是否清空回收站（`-NoRecycleBin` 可临时关闭） |
| `residualScan` | 只扫描并列出大于 `minGB` 的目录，永不删除（`-SkipResidualScan` 可关闭） |

新增清理目标时：先确认它位于允许的根目录下，先干跑，再 `-Apply`。**不要**把个人文档目录写进配置。

## 定时任务

Agent 自动化（推荐）的 prompt 示例：

> 运行 `powershell.exe -NoProfile -ExecutionPolicy Bypass -File <技能目录>\scripts\clean-drive.ps1 -Apply`，然后读取 `scripts/report.json`，用不超过 8 行汇报：清理前后 C 盘可用空间、释放量、命中目标数、残留待人工确认目录前 3 条、错误信息。只报告，不做任何额外删除。

Windows 任务计划程序：程序 `powershell.exe`，参数 `-NoProfile -ExecutionPolicy Bypass -File "<技能目录>\scripts\clean-drive.ps1" -Apply -Quiet`，勾选"不管用户是否登录都要运行"，不需要最高权限。

## 跨 Agent 安装

- **WorkBuddy**：把本目录复制到 `~/.workbuddy/skills/disk-janitor/`，重启会话后说"清理 C 盘"。
- **Claude Code**：把 `SKILL.md` 放到 `~/.claude/skills/disk-janitor/SKILL.md`，或在项目里放 `.claude/skills/disk-janitor/`。
- **Cursor / Codex / 其他**：在 agent 指令里引用本仓库，让它执行 `scripts/clean-drive.ps1`；脚本本身不依赖任何 Agent API。

## 测试与边界

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests\selftest.ps1
```

自检在 `%TEMP%` 建临时样本：验证干跑不删文件、排除目录被保留、`-Apply` 只删白名单命中项，最后自动清理样本。

已知边界：`.ps1` 必须保持 ASCII 编码（PowerShell 5.1 + GBK 代码页会解析中文失败）；被占用文件会残留，属正常现象；"释放空间"以 C 盘可用空间前后差值准，临时文件统计仅为估算。
