# 在 Android 上运行 BEM 创作者工具

> **动手前请完整读到文末「阅读完毕」。** 在手机上运行转换器和给手机制作模型包是两件事。AI 助手遇到长文截断时，请从最后读到的行继续，读完安装、输入格式和输出检查再开始操作。

本页适用于在 Android 的终端或 adb shell 内运行 `BEM-Tools-<版本>-android-arm64.tar.gz`。如果只是把成品装进游戏，直接看 [Android 导入 BEM 与 ZIP](ANDROID_BEM_ZIP_IMPORT.md)。

## 1. 安装与自检

Android 工具包提供命令行和 Python 源码。准备 Python 3.10 或更新版本。用 Termux 时可先执行 `pkg install python`。将工具放在当前用户有读、写和执行权限的目录中。共享下载目录适合存放作品，通常不能直接执行脚本。

下面使用 Termux 主目录。文件名换成实际下载的版本。若用 adb shell 且有相应权限，可省略 `install.sh` 的目标参数，默认安装到 `/data/local/tmp/bem-cli`。

```sh
tar -xzf BEM-Tools-1.7.5-android-arm64.tar.gz
cd BEM-Tools-1.7.5-android-arm64
sh install.sh "$HOME/bem-cli"
"$HOME/bem-cli/bem-tools" doctor
"$HOME/bem-cli/bem-tools" --version
```

升级时先保留自己的工程和改过的资料。安装脚本会复制新包的 `app/` 等内容到指定位置。若希望隔离版本，指定一个新目录。部署结束后单独运行 `doctor`，查看 `success` 及 `issues`。

| 自检字段 | 建议核对 |
| --- | --- |
| `host.is_android` 和 `python.version` | 正在使用的宿主与解释器 |
| `deps.zstd_backend` | `stdlib` 表示标准库后端，`cext` 表示 `zstandard` 扩展 |
| `python.ext_suffix`、`python.platform_tag` | 预编译扩展与当前 Python 的兼容性 |
| `capabilities.source_formats` | 当前工具可以直接读取的来源格式 |
| `paths.tmpdir` 与 `paths.tmpdir_writable` | 临时文件能否写入，剩余空间是否足够 |

## 2. 选择命令

`bem-tools` 负责设置临时目录、模块搜索路径和 UTF-8 输出。可用 `BEM_PYTHON` 指定解释器，`BEM_TOOLS_TMP` 指定临时目录。未设置自定义路径时，启动器会尝试可写的 `TMPDIR`、`/data/local/tmp`、安装目录下的 `tmp` 和 `HOME`。

以下示例假设当前目录有 `source.zip`。先看检查报告，只有确认标准来源可以自动转换时才执行后两条命令。

```sh
bem="$HOME/bem-cli/bem-tools"
"$bem" inspect source.zip --report inspect.json
"$bem" convert source.zip -o model.bem --report convert.json
"$bem" validate model.bem --report validate.json
```

| 任务 | 用法 |
| --- | --- |
| 准备和重复导出 | `new-project`、`workspace init`、`build` |
| 编辑工程和模型包 | `unpack`、`pack`、`pack-zip`、`extract-assets` |
| 组合多个独立下载文件 | 用 `bundle` 打成合集，用 `inspect` 检查每个成员 |
| 制作武器和大招的目标资料 | `target-profile` 读取已准备好的原生图谱和版本说明 |
| 检查问题源文件 | `"$bem" repair --help`，例如 `"$bem" repair ib-audit body.buf --first 0 --count 300 --stride 2`，按实际绘制数据填数值 |

普通检查、转换和打包命令在标准输出返回 JSON。成功时退出码为 0，失败时通常为 2，查看 `issues[].code` 和 `issues[].message`。参数解析、解释器启动、`--help` 和 `--version` 的输出形式可不同。需要保存报告的命令用单独的 `--report` 路径。完整操作见[创作者指南](BEM_CREATOR_GUIDE.md)和[转换手册](BEM_SOURCE_CONVERSION_PLAYBOOK.md)。

## 3. 工具所在平台与成品目标

- Android 精简包直接读取目录和 ZIP 来源。RAR、7z 先解压。完整 Windows 工具包另有 7-Zip 后端。
- Android 源码包带有 `app/skills/bem-creator/scripts/` 和构建模块。`repair` 转交 `bem_repair.py`，`bem_assemble.py` 需要随包的 Python 模块。只复制技能目录可能缺少依赖。Windows 冻结版仍可运行独立 Python 辅助脚本，但缺少需导入的顶层源码。
- Windows 原生组合器和外部原生资源提取工具不在这套手机 CLI 内。应用里的组合界面与 Windows 的 `compose` 命令是各自独立的入口。
- 传统角色与[显式资源](BEM_V1_4_SPEC.md)按包中实际声明处理。`inspect` 或 `validate` 的 `--platform android-arm64` 只影响显式目标的检查报告，不会自动补充 Android 的骨骼、材质或资源信息。请分别检查场景和详情页。
- 回读成品时，核对版本、目标、选项、贴图和资源含义。不同压缩环境下的文件字节可能不同。

## 4. 依赖和错误

Python 3.14 及以上可用 `compression.zstd`。低版本需可用的 `zstandard` 扩展。有适配当前 Python 和架构的 wheel 时，可用 `"$bem" install-wheel` 或 `"$bem" install-wheel path/to/file.whl`。安装器从 wheel 提取扩展、适配本地扩展后缀并验证导入。安装成功后重新运行 `doctor`。

| 错误 | 处理 |
| --- | --- |
| `Permission denied` | 检查目录执行权限、启动脚本权限和当前用户身份。换到有权限的可执行目录 |
| `PYTHON_TOO_OLD` | 检查或切换 `BEM_PYTHON`，使用 3.10 及以上 |
| `ZSTANDARD_MISSING` | 选择可用的标准库后端或安装匹配的扩展 |
| `WHEEL_NOT_FOUND`、`WHEEL_UNSUPPORTED_PYTHON` | 提供实际存在且 Python 版本匹配的 wheel。维护者可用仓库的 `build_zstandard_wheel.py` 重新构建 |
| `IMPORT_FAILED` | 核对 CPU 架构、解释器版本、扩展后缀和安装位置 |
| `TMPDIR_NOT_WRITABLE` | 将 `BEM_TOOLS_TMP` 设为可写的临时目录，再次自检 |
| `ARCHIVE_BACKEND`、`ARCHIVE_FORMAT` | 检查真实文件格式。RAR 和 7z 解压后使用目录或普通 ZIP |

交付前请检查 `validate` 的实际结果、合集内每个成员和目标机型上的游戏画面。无法实测时请明确标注。

**阅读完毕**
