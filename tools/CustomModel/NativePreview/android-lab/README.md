# Android BEM 预览实验室

独立调试 APK 的包名为 `dev.betterendfield.nativepreview.lab`。它在手机上调用正式安装器的预览 JNI，加载同一套 WebGL 页面。只读应用自己的测试输入，无需联网、存储权限或游戏进程。它不安装模型，不写入正式管理器配置，也不解析游戏的 VFS 归档。

## 构建

在仓库根目录的 PowerShell 中，指定已经编译好的 ARM64 安装器库。`-SdkRoot` 可选，默认优先使用仓库的本地 SDK。

```powershell
& .\tools\CustomModel\NativePreview\android-lab\Build.ps1 -InstallerSo $installerSo
```

省略 `-InstallerSo` 时，脚本选取本工作区 Android Gradle CXX 目录中最近修改的 arm64-v8a 安装器库，并打印所用路径和时间。修改原生代码后请先重新编译安装器。修改页面后需重新构建实验 APK。

产物位于 `build/native-preview-lab/NativePreviewLab.apk`，通过专用调试密钥签名。APK 仅带预览网页、调试宿主和安装器库。

## 私有输入

将 APK 安装至获授权的测试设备，再通过 `adb shell run-as dev.betterendfield.nativepreview.lab` 对应的私有目录放置以下内容。更换样本时应避免混入上一次的同名资源。

| 路径 | 用途 |
| --- | --- |
| `files/sample.bem` | 本次测试的 BEM。应用根据包内目标和当前资源自动匹配。 |
| `files/game/models/<角色 ID>.glb` | 可选。使用游戏提取器导出的同角色单文件 GLB，包含骨架、网格、贴图和动作。省略时仅测试 BEM 自带的内容。 |

程序在私有缓存中生成会话。页面只能按当前会话的资源 ID 读取内容，无法直接请求私有映射表、源包或任意路径。测试页面中的选项改动只在会话内有效。

## 启动与检查

```powershell
$lab = 'dev.betterendfield.nativepreview.lab'
adb.exe shell am start -S -n "$lab/.MainActivity" --es theme ba --ez smoke true
adb.exe logcat -s BEMNativeLab:I
```

主题可选 `wpf`、`dark`、`ba`、`endfield`、`rhine`。省略 `--ez smoke true` 时可以手动预览，不会自动换动作或截图。

出现 `event=result` 的日志后，可读取私有回执和预览画面。下列二进制重定向示例适用于 PowerShell 7.4 及以上。

```powershell
adb.exe shell run-as $lab cat cache/result.json
adb.exe exec-out run-as $lab cat cache/preview.png > .\build\native-preview-lab\preview.png
```

回执记录设备型号、系统 API 级别、页面主题、样本字节数、JNI 耗时、映射文件数量、组件与顶点、已上传贴图、骨骼与蒙皮、动作轨道、播放帧、切换结果、WebGL 错误及非透明像素采样。`reason=static` 表示静态画面检查通过。核对动作时应同时检查 `advanced`、`clips`、`skins`、`unbound`、`partial`，只有 `switchStatus=observed` 且 `switched=true` 才表示观察到了目标动作。其余状态会区分没有其他动作、无法发起切换和切换失败。截图仅覆盖该应用的 WebView 可见区域。
