# 从源码构建

以下 PowerShell 命令从仓库根目录运行。只使用软件时直接[下载安装包](https://github.com/Dr-hydra/Better-Endfield/releases/latest)。本地工具和输出位置见[工作区配置](CONFIGURATION.md)。本页的构建命令不会上传文件或部署到游戏目录。

## 准备基础资源

干净检出可能缺少生成的角色预设、语音索引和战斗字典。已有匹配的生成输入时跳过这一步。没有完整游戏输入时，可从 [game-resources](https://github.com/Dr-hydra/Better-Endfield/releases/tag/game-resources) 下载目标平台的 `BE-Core-<平台>-<四段版本>.zip`。

Windows 从 [工作区配置](../../config/workspace.defaults.json) 的 `game.version` 读取前三段，Android 从 [资源来源](../../android/resources/resource-source.json) 读取。按 [修订表](../../config/resource-packs.json) 的 `revisions.core` 查对应平台的第四段。构建当前检出时优先照此匹配，历史版本可以有不同的基线。

本文用 `core-windows.zip`、`core-android.zip` 代表本地下载文件。恢复脚本校验包类型、平台、版本及条目长度，再将生成输入写到配置指定位置。若正在更新资源，先保存需要保留的本地修改。维护资源时见[核心包协议](RESOURCE_PACKS.md)。

## Windows

使用 PowerShell 7、Python、Visual Studio 2022 C++ 工具集、CMake 3.25 或更高版本，以及 [global.json](../../global.json) 指定的 .NET 10 SDK。完整安装程序还需要 Inno Setup 6，必要时通过 `tools.iscc` 指定编译器路径。在用于构建的 Python 环境中安装工具依赖。

```powershell
python -m pip install -r tools/CustomModel/requirements-build.txt
```

**使用下载的基础包构建本地未签名安装程序**。下列脚本在本机执行，恢复发布包中的生成输入，并调用桌面和安装程序构建脚本。`-SkipDshPlugin` 可省去独立 DSH 插件打包。

```powershell
./scripts/ci/windows.ps1 -CoreArchive ./core-windows.zip -SkipDshPlugin
```

**使用完整的本地资源输入**。下面的方式会检查生成输入与来源是否一致。只需要应用目录时，执行第一条即可。

```powershell
./scripts/BuildBetterEndfieldNext.ps1 -Configuration Release -SkipSigning -SkipDshPlugin
./scripts/BuildInstaller.ps1 -SkipSigning
```

- 桌面发布目录为 `build/next/windows/win-x64/Release/publish/`。管理器与 RPC Host 需要系统的 .NET 10 桌面运行时 x64。只编译桌面项目可用 `dotnet build BetterEndfieldNext.slnx -c Release`。
- 使用 `-PublishDir` 时可指定新目录、空目录或已有的桌面发布目录。脚本先在同级临时目录中编译和检查，成功后才替换原目录。遇到未知非空目录会先停止。已识别的旧发布目录中如有新版未包含的文件，脚本会保留旧目录并打印备份路径。
- 运行 `./scripts/BuildBemTools.ps1` 可单独构建创作者工具。Windows 工具包使用独立版本，完整解压后运行 `BetterEndfieldNext.BemTools.exe`。
- 仅调试 DSH 插件代码时可用 `python -B scripts/BuildDshPlugin.py --no-cli`。生成的 `.code-only.tgz` 省略平台 CLI，正式分发仍使用完整插件包。
- 本地签名构建需要配置对应签名身份并省略 `-SkipSigning`。应用与安装程序分别签名。项目使用自签名证书，操作系统的信任状态与文件是否带有签名是两个独立检查项。
- Release 发布在本机存在 Obfuscar 时使用混淆规则。可用 `dotnet tool install Obfuscar.GlobalTool --version 2.2.50 --tool-path toolchains/obfuscar` 安装。排查问题时可用 `-SkipObfuscation`。分别保留 WPF 和 Host 同次构建的 `next-obfuscated/Mapping.txt`，映射不放入分发包。

## Android

使用 JDK 17 或更高版本、Android SDK 平台 37、NDK 27.2.12479018、CMake 3.22.1、Python 和 .NET 10 SDK。版本以 [应用 Gradle 配置](../../android/app/build.gradle.kts) 为准。预览提取器的构建也会调用 .NET 工具链。

```powershell
. ./scripts/Workspace.ps1
$ws = Get-BEWorkspace
Set-BEWorkspaceEnvironment $ws
$env:ANDROID_HOME = $ws.tools.android_sdk
$env:ANDROID_SDK_ROOT = $ws.tools.android_sdk
# 使用下载的 Android 基础包时执行下一条
./scripts/ci/fetch-core.ps1 -Platform android -Archive ./core-android.zip
./android/gradlew.bat -p android :app:assembleDebug --no-daemon
```

调试 APK 在 `build/next/android/gradle/app/outputs/apk/debug/`。Gradle 依赖缓存齐全时可加 `--offline`。构建 Release 使用 `:app:assembleRelease`，会执行 R8 并将 APK 复制到版本目录。

未配置发布密钥时，Release 任务可以产出待签名的 APK，不能直接安装。配置 `android_signing.properties_file` 后，构建会在签名前核对密钥和发布证书身份。Debug 构建使用调试签名，覆盖安装时需注意签名一致性。安装和框架作用域见 [Android 指南](../../android/README.md)。

## Web

```powershell
./scripts/BuildWeb.ps1
```

脚本使用工作区指定的 Node.js 和 npm，通过 `npm ci` 恢复锁定依赖，再运行 TypeScript 和 Vite。依赖已就绪时可以传入 `-SkipRestore`。构建完成后脚本打印静态站点输出目录。云函数和创意工坊有各自的[服务与部署说明](../web/WEB_BACKEND_ARCHITECTURE.md)。

## 交付与验证

本地发行文件统一放在 `releases/<软件版本>/`。Windows 安装包后缀为 `-Setup.exe`，Android 安装包后缀为 `-Android-arm64.apk`。本地 Windows 完整目录 ZIP 和独立工具包用途不同。对外分发前核对目标版本、签名、基础资源和[测试结果](TESTING.md)。安装包生成不代表已经完成游戏内验证。正式发布与预发布的区别见[分发说明](DISTRIBUTION.md)。
