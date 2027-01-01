# 工作区配置

[文档导航](../INDEX.md) · [构建](BUILDING.md) · [测试](TESTING.md) · [目录与资料管理](WORKSPACE_POLICY.md)

开发脚本使用 [workspace.defaults.json](../../config/workspace.defaults.json)。这些设置决定工具、输入和输出位置。玩家在应用内保存的设置见[运行时架构](../architecture/RUNTIME.md)。

## 本机覆盖

默认从仓库根目录的 `config/workspace.local.json` 加载本机差异。可复制 [示例](../../config/workspace.local.example.json) 后只保留需要修改的项。相对路径以工作区根目录为基准，独立工作区可以各用一份本机配置。

```json
{
  "paths": { "build": "build", "temp": "temp" },
  "tools": { "android_sdk": "toolchains/android/sdk" }
}
```

支持工作区配置参数的脚本按以下顺序选取**一份**覆盖文件，再与默认配置合并。

1. 命令行指定的 `--workspace-config` 或 PowerShell 的 `-WorkspaceConfig`。
2. 环境变量 `BE_WORKSPACE_CONFIG`。
3. 默认的 `config/workspace.local.json`。

`game.install_dir` 可指定游戏路径，未指定时按[发现规则](../../config/game-discovery.json)尝试自动查找。`test.be_install_dir` 和 `test.android_serial` 只在需要访问实际安装或设备的测试中填写。签名配置、凭据和个人路径留在本机。

## 在仓库根目录检查

```powershell
python -B scripts/workspace_doctor.py
python -B scripts/run_workspace_tests.py --list
python -B scripts/run_workspace_tests.py --module workspace --plan
./scripts/UpdateResourceManifests.ps1 -Plan
./scripts/Clean-Workspace.ps1
```

诊断默认检查完整工作区。可用 `python -B scripts/workspace_doctor.py --platform windows` 只检查桌面端，其他可选目标为 `android`、`creator` 和 `resources`。查看结果里的 `missing` 可定位当前目标的缺项。清理路径异常会另列为 `cleanup_warning`，仍可执行单项诊断与只读文档检查。

上述资源更新和清理命令只展示计划。执行 `./scripts/Clean-Workspace.ps1 -Apply` 前核对计划中的目录。脚本保护受版本控制的文件、源码、安装目录和路径链接。若自定义清理目录位于默认的 `build`、`temp`、`cache` 之外且非空，只有确认全部内容都可重新生成时，才在该目录内放置空文件 `.be-workspace-output` 标明用途。普通构建无需该文件。
