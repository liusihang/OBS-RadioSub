# 安装 OBS RadioSub

在 GitHub 仓库的 **Actions → Build OBS RadioSub** 中打开一个成功的运行，从
**Artifacts** 下载合适的 ZIP。每个 ZIP 都带有插件、安装脚本和本地识别程序。
安装机器不需要另装 Python。

| OBS 运行环境 | ZIP 文件名后缀 |
| --- | --- |
| Windows x64 | `windows-x64.zip` |
| Apple Silicon 原生 OBS | `macos-arm64.zip` |
| Intel Mac，或通过 Rosetta 运行的 Intel OBS | `macos-x86_64.zip` |

插件以 OBS Studio 31.1.1 的 SDK 构建。使用 OBS Studio 31.1.1 或更新版本，
macOS 还需要 14 或更新版本。实际的插件架构必须和 OBS 进程一致。

## Windows

1. 退出 OBS Studio，完整解压 ZIP。
2. 在解压目录打开 PowerShell，执行：

   ```powershell
   .\install_windows.ps1
   ```

   脚本把插件装到 `%ProgramData%\obs-studio\plugins\obs-radiosub`。如果提示无权
   写入该目录，以管理员身份打开 PowerShell 后重试。若当前 PowerShell 策略不允许
   执行脚本，可手动把整棵 `obs-radiosub` 目录放到上述插件目录中。

   OBS 33 及更新版本可用 `-ModernLayout` 把 DLL 放在插件目录根层，新版 OBS
   会按新格式加载。OBS 33 及更新版本的便携版示例：

   ```powershell
   .\install_windows.ps1 -ModernLayout -PluginRoot 'D:\OBS-Portable\plugins'
   ```

3. 重新打开 OBS Studio。

## macOS

1. 退出 OBS Studio，在 Finder 中解压 ZIP。
2. 在解压目录的终端运行：

   ```bash
   bash ./install_macos.sh
   ```

   脚本将 `obs-radiosub.plugin` 复制到
   `~/Library/Application Support/obs-studio/plugins`。也可用 Finder 将完整的
   `.plugin` 包拖入该目录。

3. 重新打开 OBS Studio。

macOS CI 构建使用 ad-hoc 签名，未经过 Apple 公证。只有 macOS 明确拦截加载、且
你已确认包来自可信的 Actions 运行时，才对这个已安装的插件移除下载隔离标记，
然后重启 OBS：

```bash
xattr -dr com.apple.quarantine "$HOME/Library/Application Support/obs-studio/plugins/obs-radiosub.plugin"
```

## 在 OBS 中使用

1. 先把采集卡、桌面音频或其他节目音频加入场景，确认 OBS 混音器里有电平。
2. 在同一场景添加 **电台/播客字幕**（Radio / Podcast Subtitles）源。在
   **游戏音频来源**中选择上述音源，再用**字幕数据库（文件或目录）**选择
   本机 GameSub 的 `library.sqlite`、`Radio_library_CHS.sqlite` 或
   `Radio_library_CHT.sqlite`，也可选择包含这些文件的目录。安装包不包含
   游戏音频、字幕或指纹数据库。把数据库存放在插件目录之外。
3. 把字幕源放在视频源之上，保持全画布大小。在来源属性中选择上部、官方字幕
   上方或官方字幕下方；默认沿用 Veyra 的下方避让布局。播放该字幕库覆盖的
   节目后，字幕会在识别锁定时显示。

如果源列表里没有电台/播客字幕，检查 **帮助 → 日志文件 → 查看当前日志**
（Help → Log Files → View Current Log），查找 `obs-radiosub`，并核对插件架构
及安装路径。如果源存在但一直没有字幕，先确认配置的音源有电平、数据库文件
存在，以及播放内容属于这个库。

更新时，安装脚本会把旧插件移到插件扫描目录之外的 `obs-radiosub-backups`，
并显示备份路径。要恢复或卸载，请先退出 OBS，只移动相应的插件文件夹或
`.plugin` 包。外部字幕库保留在原位置。
