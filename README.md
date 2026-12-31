# disk-janitor

> 双击就能用的 Windows C 盘清理小工具。**C 语言 + Win32 原生界面，单文件 exe，不依赖 Python / .NET / 任何运行时。**
>
> 仓库地址：https://github.com/mxa-123/disk-janitor

![界面截图](docs/screenshot.png)

C 盘又红了，手动删文件是在赌运气：删错系统目录、删掉占用中的文件、每次重新找路径。
`disk-janitor` 把"清 C 盘"做成一个**先扫描、再确认、才清理**的小应用。

## 直接使用

1. 下载仓库里的 `DiskJanitor.exe`，双击运行（或下载整个仓库后双击 `启动.bat`）。
2. 点 **「① 扫描」**：只统计能清多少，不删除任何文件。
3. 看清单确认没问题，点 **「② 清理…」**：会弹出确认框，确认后才真正删除。
4. 想改清理范围：点「打开配置」编辑 `config\targets.json`；报告和日志在 `%LOCALAPPDATA%\disk-janitor`。

不需要 Python，不需要管理员权限，不需要安装。报告与日志目录：
`%LOCALAPPDATA%\disk-janitor\`（`report.json`、`clean.log`、`summary.txt`）。

**命令行版**：双击 `命令行版.bat`（扫描 / 清理 / 打开报告），或直接：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\clean-drive.ps1            # 干跑（不删）
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\clean-drive.ps1 -Apply     # 真正清理
```

## 清理范围

用户临时目录、系统 Temp、Prefetch、崩溃转储、Windows 错误报告、IE/Edge/Chrome 缓存与着色器缓存、NVIDIA 缓存、缩略图/图标缓存、Windows Update 下载缓存、传递优化缓存；「同时清空回收站」为可选项（默认关闭）。

**不碰**：桌面、文档、下载、图片、用户目录根、Windows 根目录、Program Files、任何非临时目录。大体积 Roaming/Local 残留目录**只列清单，不删除**。

## 安全设计

| 机制 | 做法 |
|---|---|
| 白名单 | 只处理 `config/targets.json` 里列出的目录，路径必须落在允许的根目录下，其他一律跳过 |
| 先扫描再清理 | 扫描只统计不删；清理前必须二次确认，确认框写明预计释放量与是否清空回收站 |
| 排除表 | 保护正在运行的程序状态（如 `%TEMP%\workbuddy-*`），避免误删后应用异常 |
| 不碰占用文件 | 大目录用 `robocopy /MIR /XJ /R:0 /W:0` 清空，被锁定的文件自动跳过 |
| 可追溯 | 每次运行写 `report.json` 与 `clean.log`；残留扫描只提示，永不删除 |

## 配置

白名单在 `config/targets.json`，支持环境变量与中文显示名：

```json
{ "name": "UserTemp", "label": "用户临时文件", "kind": "mirror", "path": "%TEMP%" },
{ "name": "ExplorerThumbnails", "label": "缩略图缓存", "kind": "files",
  "path": "%LOCALAPPDATA%\\Microsoft\\Windows\\Explorer", "pattern": "thumbcache_*.db" },
{ "name": "WindowsUpdateDownload", "label": "Windows 更新缓存", "kind": "mirror",
  "path": "%WINDIR%\\SoftwareDistribution\\Download", "services": ["wuauserv", "bits"] }
```

`kind=mirror` 清空整个目录；`kind=files` 只删匹配通配符的文件；`services` 会在清理前停止、清理后**必定重启**。允许的目录根：`TEMP`、`Windows\Temp`、`Windows\Prefetch`、`Windows\SoftwareDistribution`、`LocalAppData`、`AppData\Roaming`、`ProgramData`。写别的路径会被跳过并记入日志。

## 自己编译

需要 MinGW-w64 的 `gcc` 与 `windres`（已验证 MSYS2 UCRT64 / gcc 16.1）：

```bat
app\build.bat
```

脚本用 `windres` 把清理引擎、默认配置、manifest 编进资源，再静态链接出单文件 `DiskJanitor.exe`（约 60 KB）。

```
app/disk_janitor.c         Win32 GUI（tkinter 版已删除，纯 C 实现）
app/app.rc                 资源：内嵌引擎脚本 / 默认配置 / manifest / 版本信息
app/app.manifest           Common Controls v6 + DPI 感知 + asInvoker
app/build.bat              一键编译
scripts/clean-drive.ps1    清理引擎（ASCII-only，被 exe 内嵌并在运行时释放）
config/targets.json        白名单配置（可编辑）
docs/screenshot.png        界面截图
video/                     纯代码生成的 B 站介绍视频
```

## 定时清理

见 [`examples/task-scheduler.md`](examples/task-scheduler.md)（Windows 任务计划程序，直接调用 PowerShell 引擎）。

## 自检

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests\selftest.ps1
```

在 `%TEMP%` 建临时样本，验证：干跑不删除、排除目录保留、`-Apply` 只删命中项，最后自动清理样本。

## 路线图：欢迎继续补充

我看了网上许多 C 盘清理教程，综合之后最终确定上面这几类文件夹该清。这不可能是终点：

- **如果你知道还能安全清理其他目录，欢迎提 Issue / PR**，一起改进白名单。
- **也可以让自己的 AI Agent 去探索**：哪些文件夹可以删、哪些只是软件卸载残留、哪些绝对不能碰。流程：先扫描 → 看命中文件数和大小 → 查清用途 → 再决定要不要加进白名单。
- **系统自带的清理方法也值得对比**：存储感知（Storage Sense）、磁盘清理 `cleanmgr`、DISM 组件清理 `DISM /Online /Cleanup-Image /StartComponentCleanup` 等。

任何新增目录都必须先扫描、再加白名单、最后才清理；不要直接把用户文档目录写进配置。

## 介绍视频

`video/out/disk-janitor-bilibili.mp4`（78 秒 / 1080p / 中文配音 + 合成背景音），画面全部由代码生成（Pillow 逐帧 + ffmpeg），运行 `python video/make_video.py` 可重新生成；分镜与发布文案见 [`video/视频文案.md`](video/视频文案.md)、[`video/简介.md`](video/简介.md)。

## License

MIT — 随便用，但删错东西请自己先看报告。
