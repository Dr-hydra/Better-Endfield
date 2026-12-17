# Better Endfield Next 4.3.6

Windows 和 Android 软件版本升至 4.3.6。BEM Tools 和 DSH 插件保持 **1.7.5**，本次不重新发布工具包与资源包。

- **BEM 1.6 武器握持偏移。** 运行时会改写原生骨骼时自动识别 `wep_R`、`wep_L` 及左右手下对应的 `wpn_R_slot_*`、`wpn_L_slot_*` 挂点，在下一帧脚本更新前记录上一帧重定向后的挂点位置，恢复原生骨骼后再把位置差换算到挂点局部空间叠加平移，改善调整骨骼比例后大世界中武器偏离手掌的问题。现有模型包无需重新打包，仍可叠加作者设置的握持偏移；仅平移不修改旋转，快速动作可能有一帧滞后。人物详情页暂未生效。
- **Android LOD 对照表刷新。** 按 adb 连接的 1.7.2 设备 prefab 重新解析角色数据，UI LOD0 → world LOD1 映射表由 370 行扩展至 425 行，补齐 `chr_0034_typhoea`、`chr_0037_minghe`、`chr_0039_mimino`、`chr_0040_sweetpie` 四个新角色及 `chr_0023_antal` 的 `face_02`；原有 31 个角色的映射全部被 prefab 证据确认，无删除。`chr_0037_minghe` 的 `cloth_07` 在 prefab 中没有对应 lod1 渲染器，按规则不再生成映射行。

| 文件 | 用途 |
| --- | --- |
| `BetterEndfieldNext-4.3.6-Setup.exe` | Windows x64 安装包 |
| `BetterEndfieldNext-4.3.6-Android-arm64.apk` | Android arm64 安装包 |
| `BEM-Tools-1.7.5-win-x64.zip` | Windows 创作者工具（未变更） |
| `BEM-Tools-1.7.5-android-arm64.tar.gz` | Android CLI（未变更） |
| `dsh-bem-creator-1.7.5.tgz` | DSH 插件（未变更） |
