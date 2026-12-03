# OBS RadioSub — 电台/播客字幕

为 **OBS Studio** 提供离线游戏电台、播客字幕。读取指定 OBS 音频来源，以频谱峰值指纹识别录音及播放位置，同步显示预先制作的字幕。**无需 Veyra，无需实时 ASR、网络或 GPU 推理。**

An independent OBS Studio caption source for offline radio/podcast recognition. Uses prepared audio fingerprints and subtitles, with no runtime speech recognition or cloud service.

## 平台与使用

- Windows 10/11 x64，OBS Studio 31.1.1 或更新版本。
- macOS 14 或更新版本，分别提供 Apple Silicon 和 Intel 包。插件与 OBS 的架构必须一致。
- 下载本仓库 Actions 的对应平台构建包，按[安装说明](docs/INSTALL.md)安装。开发版本在 CI 通过后提供，不将源码可编译等同于采集卡实测。

在 OBS 的“来源”添加 **电台/播客字幕**，选择实际带有游戏声音的来源，例如采集卡的音频来源或媒体源。选择数据库文件；也可在路径栏粘贴数据库目录。将字幕来源放在游戏来源上方，保持其全画布大小。无需另加浏览器来源或手动运行后台程序。

插件直接读取所选来源，不读取 OBS 的最终总混音。这样可以避开 OBS 中另加的麦克风和聊天来源；游戏内部已经混合的路人、引擎等声音仍由匹配算法处理。

## 字幕库独立更新

支持现有的三个名称，内部数据库结构与 Veyra RadioSub 相同：

| 选择 | 目录查找顺序 |
| --- | --- |
| 简体中文或其他界面 | Radio_library_CHS.sqlite → library.sqlite → Radio_library_CHT.sqlite |
| 繁體中文 | Radio_library_CHT.sqlite → library.sqlite → Radio_library_CHS.sqlite |

选择具体文件时以该文件为准，不按文件名重新选择。选择目录时按上表加载一份数据库，不合并。只因文件缺失而回退；损坏或不兼容的库会报错。数据库始终只读；不提供自动简繁转换。

更新数据库时，先关闭字幕来源的“启用”，替换所选外部文件，再开启即可，不必更新插件。数据库独立保存在用户选择的位置，不放进插件包。

## 沿用既有字幕设计

- 粉红色 #f38dbd 的“电台:”/“播客:”前缀，繁体库对应“電台:”。正文 #fafafa，黑色描边；英文副行 #e5e5e5。
- 小、中、大三档：1080p 时分别为 **24、27、32 px**，按画布大小缩放。macOS 使用苹方，Windows 使用 Microsoft YaHei UI，可调整字体。
- 上部、官方字幕上方、官方字幕下方三种位置。默认下方位于画面高度 **87.2%–95%**；预留 **76%–86%** 给游戏原生字幕。字幕过长时在所选区域内缩小，避免覆盖预留区。
- 双语、优先中文、原文三种模式。没有译文时显示原文；没有有效字幕时透明。
- 同一句的置信度和时钟更新不会重复重绘。短暂缺证据允许当前句显示到句末，明确暂停、换源或静音会清除旧句。
- 在 OBS“设置 → 快捷键”中绑定“切换电台/播客字幕”。

支持 OBS 所选音频来源的“同步偏移”，只计入一次。字幕微调为 **正值提前、负值延后**，范围 ±5000 ms。OBS 任意视频滤镜、设备内部延迟无法从来源音频回调完整推断，仍可用微调校正。来源同步偏移的识别入口范围当前为 -500 到 +2000 ms；超出时调整 OBS 配置，避免把旧音频用作实时识别。

## 架构与验证

原生 C++ 插件读取指定来源的 PCM，限长队列转交后台进程，使用 libobs 转为 16 kHz 单声道。持久运行的工作进程复用 GameSub 的 audfprint Landmark Hashing、混音验证、连续播放追踪和字幕保持逻辑，常驻加载一份 SQLite 库。插件负责时间戳转换、快捷键与透明渲染。

音频回调不写管道、不查询数据库、不做指纹运算。工作进程随插件打包，用户无须安装 Python。每个字幕来源维护自己的识别会话；一个游戏画面通常只需一个字幕来源。

GitHub Actions 编译 Windows x64、macOS arm64 和 macOS x86_64，并验证：

- 后端单元测试、真实 SQLite 只读加载和混噪合成音频识别；
- 原生库名优先级、音频队列、来源时间戳及像素级字幕配色/避让区；
- 实际动态加载插件，创建 OBS 来源，再将合成音频经 OBS 音频管线送入打包后的工作进程，读回双语字幕和英文回退；
- 打包、安装和打包后独立工作进程回放。

这些检查验证软件链路，不代表真实 PS5/采集卡下的识别准确率或延迟。实机测试应覆盖游戏混音、暂停、换台、断流和音视频同步。

开发构建：先安装 backend/requirements-build.txt，运行 python scripts/build_worker.py --smoke，再通过官方模板 cmake --preset windows-x64 或 cmake --preset macos 构建。默认启用 Qt 和原生测试。日常开发由本仓库 CI 产出安装包。

## 许可

GPL-3.0-only。识别核心来源和运行件许可见 [THIRD_PARTY.md](THIRD_PARTY.md)。本仓库不分发游戏原始音频或字幕数据库。
