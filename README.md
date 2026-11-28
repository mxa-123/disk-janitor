# disk-janitor

> 给 AI Agent 用的 Windows C 盘清理技能：**白名单 + 干跑 + 排除表 + 可审计报告**。
> 适用于 WorkBuddy / Claude Code / Cursor / Codex / OpenClaw 等任何能执行 PowerShell 的 Agent。

C 盘又红了，手动删文件是在赌运气：删错系统目录、删掉占用中的文件、每次重新找路径。
`disk-janitor` 把"清 C 盘"变成一件可预测、可定时、可回滚审计的事。

## 它解决什么

| 痛点 | 做法 |
|---|---|
| 怕误删文档 / 系统文件 | 只对 `config/targets.json` 白名单动手，路径必须在允许的根目录下 |
| 怕删掉正在用的东西 | 全局排除表保护 Agent 运行状态；`robocopy /MIR /XJ /R:0 /W:0` 自动跳过被锁文件 |
| 怕一键脚本不可逆 | **默认干跑**，不写 `-Apply` 一个文件都不删 |
| 清完不知道发生了什么 | 每次输出 `report.json`：前后可用空间、命中文件数/字节、残留清单、错误 |
| 每天都要手动清 | 提供 Agent 自动化 prompt 和 Windows 任务计划程序配置 |

## 清理范围

用户临时目录、系统 Temp、Prefetch、崩溃转储、Windows 错误报告、IE/Edge/Chrome 缓存与着色器缓存、NVIDIA 缓存、缩略图/图标缓存、Windows Update 下载缓存、传递优化缓存、回收站。

**不碰**：桌面、文档、下载、图片、用户目录根、Windows 根目录、Program Files、任何非临时目录。大体积 Roaming/Local 残留目录**只列清单，不删除**。

## 安装

```powershell
git clone https://github.com/mxa-123/disk-janitor.git
cd disk-janitor
```

- **WorkBuddy**：整个目录复制到 `~/.workbuddy/skills/disk-janitor/`，重启会话后直接说"清理 C 盘"。
- **Claude Code**：`SKILL.md` 放到 `~/.claude/skills/disk-janitor/SKILL.md`。
- **其他 Agent**：在指令里引用 `scripts/clean-drive.ps1` 即可，脚本不依赖任何 Agent API。

## 使用

```powershell
# 干跑（默认，不删）
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\clean-drive.ps1

# 真正清理
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\clean-drive.ps1 -Apply

# 自定义配置 / 报告路径 / 跳过回收站与残留扫描
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\clean-drive.ps1 `
  -Apply -ConfigPath .\config\targets.json -ReportPath .\my-report.json -NoRecycleBin -SkipResidualScan
```

产物：

- `scripts/clean.log` — 追加式运行日志
- `scripts/report.json` — 本次运行报告（覆盖）

报告示例：

```json
{
  "mode": "apply",
  "freeGBBefore": 42.1,
  "freeGBAfter": 58.6,
  "freedGB": 16.5,
  "estimatedMB": 17230.4,
  "targets": [
    { "name": "UserTemp", "kind": "mirror", "files": 18234, "bytes": 9876543210 }
  ],
  "residualReportOnly": [
    { "gb": 3.4, "path": "C:\\Users\\you\\AppData\\Local\\SomeApp" }
  ],
  "errors": []
}
```

## 配置

白名单在 `config/targets.json`，支持环境变量：

```json
{ "name": "UserTemp", "kind": "mirror", "path": "%TEMP%" },
{ "name": "ExplorerThumbnails", "kind": "files",
  "path": "%LOCALAPPDATA%\\Microsoft\\Windows\\Explorer", "pattern": "thumbcache_*.db" },
{ "name": "WindowsUpdateDownload", "kind": "mirror",
  "path": "%WINDIR%\\SoftwareDistribution\\Download", "services": ["wuauserv", "bits"] }
```

`kind=mirror` 清空整个目录；`kind=files` 只删匹配通配符的文件；`services` 会在清理前停止、清理后**必定重启**。

允许的目录根：`TEMP`、`Windows\Temp`、`Windows\Prefetch`、`Windows\SoftwareDistribution`、`LocalAppData`、`AppData\Roaming`、`ProgramData`。配置里写别的路径会被跳过并记入日志。

## 路线图：欢迎继续补充

我看了网上许多 C 盘清理教程，综合之后才最终确定上面这几类文件夹该清。这不可能是终点：

- **如果你知道还能安全清理其他目录，欢迎提 Issue / PR**，一起改进白名单。
- **也可以让自己的 AI Agent 去探索**：哪些文件夹可以删、哪些只是软件卸载残留、哪些绝对不能碰。推荐流程是：先干跑扫描 → 看命中文件数和字节数 → 查清用途 → 再决定要不要加进白名单。
- **系统自带的清理方法也值得对比**：存储感知（Storage Sense）、磁盘清理 `cleanmgr`、DISM 组件清理 `DISM /Online /Cleanup-Image /StartComponentCleanup` 等。它们清理的范围与本工具不同，可以互补。

任何新增目录都必须先干跑、再加白名单、最后才 `-Apply`；不要直接把用户文档目录写进配置。

## 定时清理

见 [`examples/workbuddy-automation.md`](examples/workbuddy-automation.md)（Agent 自动化 prompt）与
[`examples/task-scheduler.md`](examples/task-scheduler.md)（Windows 任务计划程序）。

## 自检

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests\selftest.ps1
```

在 `%TEMP%` 建临时样本，验证：干跑不删除、排除目录保留、`-Apply` 只删命中项，最后自动清理样本。

## 设计约定

- `.ps1` 文件**保持 ASCII**：PowerShell 5.1 在 GBK 代码页下会解析中文失败。
- 大目录用 `robocopy /MIR`，不用 `Remove-Item -Recurse` 硬删几万个文件。
- 被占用文件残留是正常现象，不视为失败。
- 释放空间以 C 盘可用空间前后差值为准，文件字节统计只是估算。

## 介绍视频

`video/` 下有纯代码生成的 B 站介绍视频（Pillow 逐帧绘制 + pyttsx3 中文配音 + 数学合成背景音 + ffmpeg 编码）与封面，运行 `python video/make_video.py` 可重新生成，不使用任何模板类视频技能。分镜、旁白与发布文案见 [`video/视频文案.md`](video/视频文案.md)。

生成依赖：`pip install pillow pyttsx3`，以及 PATH 上的 ffmpeg（或设置 `FFMPEG` 环境变量）。配音优先使用百度在线中文语音（更自然）；离线或请求失败时回退本机 SAPI 语音 Microsoft Huihui；两者都不可用时该段静音。

## License

MIT — 随便用，但删错东西请自己先看报告。
