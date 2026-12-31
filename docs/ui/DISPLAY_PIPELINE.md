# Windows 显示增强

[模块导航](../modules/INDEX.md) · [显示选项](../../ui/BetterEndfieldNext.Wpf/Pages/Features/FeatureDisplayPage.xaml.vb) · [部署服务](../../ui/BetterEndfieldNext.Core/Services/OptiScalerDeploymentService.cs)

Windows 管理器负责获取、配置、部署和卸载 OptiScaler。显示组件与游戏内 Host 各自加载，启用 XInput、切换内置注入器或停用游戏内功能都不会自动卸载已部署的显示组件。Android 使用独立的[渲染分辨率模块](../../android/app/src/main/cpp/modules/display/display_module.cpp)。

## 使用与恢复

1. 关闭游戏，确认管理器选择的客户端目录。打开显示增强，查看已有文件和冲突提示。
2. 选择超分后端和需要的选项，部署后重新启动游戏。建议先单独验证超分，再逐项调整帧生成和锐化。可选项取决于组件、图形接口和显卡。
3. 画面异常时先恢复已知可用的选项并重启。需要完整撤销时，在游戏关闭状态下使用管理器的显示组件卸载入口。若提示文件已改变，先核对归属，再处理保留下来的文件。

## 配置与文件归属

- [组件锁定文件](../../manifests/shared/optiscaler.lock.json)记录版本、来源、许可和目标文件。先检查已有的组件副本，缺失时使用锁定的来源。组件更新时核对清单及配置模板。
- 主代理默认名称为 `dxgi.dll`，XInput 加载代理为 `xinput1_4.dll`。显示组件支持的其他文件名和冲突检查由部署服务定义。其他工具占用同名文件时，先检查游戏目录和安装清单。
- 由 `BetterEndfieldNext.display.install.json` 记录部署文件和既有文件。部署过程中目标发生变化会中止。卸载时保留被改动的文件及必要的归属信息。缺失或不可验证的安装清单不能作为删除未知文件的依据。
- [OptiScalerConfigurationService](../../ui/BetterEndfieldNext.Core/Services/OptiScalerConfigurationService.cs)处理 `OptiScaler.ini`。更新组件后先对照模板确认受管键、后端标识和可用值。

## 后端建议

[DisplayConfiguration](../../ui/BetterEndfieldNext.Core/Models/DisplayConfiguration.cs) 中的初始建议如下。它们用于解释软件的默认选择，无法预测一台具体设备的帧率。

| 识别到的架构 | 初始建议 |
| --- | --- |
| AMD RDNA4 | FSR 4 FP8 |
| AMD RDNA3 | FSR 4 INT8 |
| AMD RDNA2 | FSR 3.1 |
| Intel Arc | XeSS |
| NVIDIA 或未识别 | 默认不启用替代后端 |

验证时记录显卡、驱动、游戏渲染接口、输入分辨率和输出分辨率。保持场景与帧率限制一致，分别比较原生渲染和目标后端。组件安装成功不代表游戏已经采用该后端。
