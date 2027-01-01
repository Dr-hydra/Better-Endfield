using System.Text.Json;
using BetterEndfieldNext.Core.Serialization;
using BetterEndfieldNext.Core.Models;
using BetterEndfieldNext.Core.Services;

namespace BetterEndfieldNext.Core.Schema;

/// <summary>
/// Builds HUD page schemas faithfully aligned with MainWindow.xaml SectionTitleStyle hierarchy.
/// </summary>
internal static class BePageSchemaBuilder
{
    private static JsonElement J(bool v) => JsonSerializer.SerializeToElement(v, BeJsonContext.Default.Boolean);
    private static JsonElement J(double v) => JsonSerializer.SerializeToElement(v, BeJsonContext.Default.Double);
    private static JsonElement J(string? v) => JsonSerializer.SerializeToElement(v ?? "", BeJsonContext.Default.String);

    public static List<OverviewJumpCardDto> BuildActiveFeatureCards(
        AppSettings app, ModConfiguration mod, DisplayConfiguration display)
    {
        var list = new List<OverviewJumpCardDto>();
        void Add(string id, string title, bool enabled, string summary, string? pill = null)
        {
            if (enabled) list.Add(new OverviewJumpCardDto { ModuleId = id, Title = title, Enabled = true, Summary = summary, Pill = pill });
        }

        Add("camera", "相机增强",
            mod.DisableDitherEnabled || mod.FreeCameraEnabled || mod.PauseGameInFreeCamera || mod.FreeCameraExtras.RequiresCameraModule,
            BuildCameraSummary(mod), "实时");
        Add("display", "显示增强", display.Enabled, $"后端: {display.Backend}", "需重启");
        Add("ui", "界面增强", mod.MobileUiEnabled || mod.HideUidEnabled || mod.HideHudEnabled,
            $"{(mod.MobileUiEnabled ? "移动端UI " : "")}{(mod.HideUidEnabled ? "隐藏UID " : "")}{(mod.HideHudEnabled ? "隐藏HUD" : "")}".Trim(), "实时");
        Add("voice", "配音语言", mod.VoiceRouterEnabled || mod.VoiceCustomReplacementsEnabled,
            !mod.VoiceRouterEnabled ? "自定义语音包" : mod.ReplaceNarrativeVoice ? "含剧情配音路由" : "角色配音路由", "需重启");
        Add("music", "音乐集成", mod.MusicReplacementEnabled, "OmniMix 音频替换已启用", "需重启");
        Add("combat", "战斗数据", mod.CombatStatsEnabled || mod.HideDamageNumbers,
            !mod.CombatStatsEnabled ? "隐藏伤害数字" : mod.CombatOverlayEnabled ? "记录 + 悬浮窗" : "仅后台记录", "实时");
        Add("actions", "动作模块",
            mod.ContinuousSpecialDashAglinaEnabled || mod.ContinuousSpecialDashLiinoEnabled || mod.ContinuousSpecialDashJsspsiEnabled,
            "冲刺持续增强已激活", "实时");
        Add("model", "开屏", mod.ModelReplacementEnabled || mod.LogoThemeEnabled,
            !mod.ModelReplacementEnabled ? "主题色增强" : mod.OriginalTitleGender switch
            {
                1 => "原版 · 男管理员",
                2 => "原版 · 女管理员",
                0 => "原版 · 未选择性别",
                _ => $"角色: {mod.Character}"
            }, "需重启");
        Add("gacha", "寻访查询", app.GachaEnabled, "寻访管道监听已启用", "实时");
        Add("media-screen", "媒体屏", mod.MediaScreen.Enabled, "会客室媒体屏已启用", "实时");
        Add("weapon-appearance", "管理员外观", mod.WeaponAppearance.Enabled, "外观替换已启用", "实时");
        return list;
    }

    private static string BuildCameraSummary(ModConfiguration mod)
    {
        var parts = new List<string>();
        if (mod.DisableDitherEnabled) parts.Add("反虚化");
        if (mod.FreeCameraExtras.CharacterOutlineEnabled) parts.Add("描边");
        if (mod.FreeCameraEnabled) parts.Add("自由视角");
        if (mod.PauseGameInFreeCamera) parts.Add("暂停世界");
        if (mod.FreeCameraExtras.GlobalFovEnabled) parts.Add("全局视野");
        if (mod.FreeCameraExtras.MmdEnabled) parts.Add("MMD");
        return parts.Count > 0 ? string.Join(" · ", parts) : "未激活子项";
    }

    public static HudPageSchema BuildPage(
        string moduleId, AppSettings app, ModConfiguration mod, DisplayConfiguration display, int outlineSlot = 0)
    {
        return moduleId.ToLowerInvariant() switch
        {
            "camera" => BuildCameraPage(mod, outlineSlot),
            "display" => BuildDisplayPage(display),
            "ui" => BuildUiPage(mod),
            "voice" => BuildVoicePage(mod),
            "music" => BuildMusicPage(mod),
            "actions" => BuildActionsPage(mod),
            "model" => BuildModelPage(mod),
            "settings" => BuildSettingsPage(app),
            "media-screen" => BuildMediaScreenPage(mod),
            "weapon-appearance" => BuildWeaponAppearancePage(mod),
            "gacha" => BuildGachaPage(app),
            "combat" => BuildCombatPage(mod),
            "workshop" => BuildWorkshopPage(),
            "custom-model" => BuildCustomModelPage(),
            "about" => BuildAboutPage(app),
            _ => throw new ArgumentException($"未知模块：{moduleId}")
        };
    }

    /// <summary>
    /// Faithfully mirrors MainWindow.xaml CameraPageScrollViewer's 5 SectionTitleStyle groups:
    /// 1. 镜头画面(反虚化)  2. 角色描边  3. 自由视角  4. 运镜与镜头导入  5. MMD 播放与作品库(含子折叠: MMD快捷键 & 作品库)
    /// </summary>
    /// <summary>
    /// 相机增强。分区层级与字段标签逐项对齐 WinUI3 版 <c>CameraPageScrollViewer</c>：
    /// 镜头画面 / 角色描边 / 自由视角 / 运镜与镜头导入 / MMD 播放与作品库（子折叠：MMD 快捷键、作品库）。
    /// 不再套多余的 Tab 层，也不再自造 WinUI3 里不存在的子分区。
    /// </summary>
    private static HudPageSchema BuildCameraPage(ModConfiguration mod, int outlineSlot)
    {
        FreeCameraExtras ex = mod.FreeCameraExtras;
        CharacterOutlineSlot slot = ex.CharacterOutlineSlots[outlineSlot];
        return new HudPageSchema
        {
            ModuleId = "camera",
            ModuleCode = "BE-CAM",
            Title = "相机增强",
            Breadcrumb = "// BE / CAMERA",
            Tabs =
            [
                new HudTabSchema
                {
                    Id = "camera",
                    Title = "相机增强",
                    Sections =
                    [
                        new HudSectionSchema
                        {
                            Id = "visual",
                            Title = "镜头画面",
                            Fields =
                            [
                                new HudFieldSchema { Key = "mod.DisableDitherEnabled", Label = "移除角色近距离虚化", Type = "toggle", Value = J(mod.DisableDitherEnabled), Pills = ["实时"] }
                            ]
                        },
                        new HudSectionSchema
                        {
                            Id = "outline",
                            Title = "角色描边",
                            Fields =
                            [
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.CharacterOutlineEnabled", Label = "启用角色描边", Type = "toggle", Value = J(ex.CharacterOutlineEnabled), Pills = ["实时"] },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.CharacterOutlineHotkey", Label = "显示 / 隐藏快捷键（默认：、）", Type = "keycap", Value = J(ex.CharacterOutlineHotkey) },
                                new HudFieldSchema
                                {
                                    Key = "ui.OutlineActiveSlot",
                                    Label = "队伍槽位",
                                    Type = "segmented",
                                    Value = J(outlineSlot.ToString()),
                                    Options =
                                    [
                                        new HudOptionSchema { Value = "0", Label = "1 号位" },
                                        new HudOptionSchema { Value = "1", Label = "2 号位" },
                                        new HudOptionSchema { Value = "2", Label = "3 号位" },
                                        new HudOptionSchema { Value = "3", Label = "4 号位" }
                                    ]
                                },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.CharacterOutlineSlots[active].Enabled", Label = "此位置描边", Type = "toggle", Value = J(slot.Enabled) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.CharacterOutlineSlots[active].Color", Label = "颜色（RRGGBB）", Type = "text", Value = J(slot.Color) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.CharacterOutlineSlots[active].Width", Label = "描边粗细", Type = "slider", Value = J(slot.Width), Min = 0, Max = 1, Step = 0.01 },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.CharacterOutlineSlots[active].Intensity", Label = "亮度", Type = "slider", Value = J(slot.Intensity), Min = 1, Max = 100, Step = 0.5 },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.CharacterOutlineSlots[active].Opacity", Label = "不透明度（%）", Type = "slider", Value = J(slot.Opacity), Min = 0, Max = 100, Step = 5, Unit = "ratio-percent" }
                            ]
                        },
                        new HudSectionSchema
                        {
                            Id = "freecam",
                            Title = "自由视角",
                            Fields =
                            [
                                new HudFieldSchema { Key = "mod.FreeCameraEnabled", Label = "启用自由视角功能", Type = "toggle", Value = J(mod.FreeCameraEnabled), Pills = ["实时"] },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.FollowCharacter", Label = "自由镜头跟随人物移动", Type = "toggle", Value = J(ex.FollowCharacter) },
                                new HudFieldSchema { Key = "mod.PauseGameInFreeCamera", Label = "启用时间冻结功能", Type = "toggle", Value = J(mod.PauseGameInFreeCamera) },
                                new HudFieldSchema { Key = "mod.WorldPauseToggleHotkey", Label = "时间冻结热键", Type = "keycap", Value = J(mod.WorldPauseToggleHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraMovementSpeed", Label = "移动速度", Type = "slider", Value = J(mod.FreeCameraMovementSpeed), Min = 0.1, Max = 100, Step = 0.5 },
                                new HudFieldSchema { Key = "mod.FreeCameraToggleHotkey", Label = "自由视角热键", Type = "keycap", Value = J(mod.FreeCameraToggleHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraFieldOfView", Label = "视野（FOV）", Type = "slider", Value = J(mod.FreeCameraFieldOfView), Min = 20, Max = 120, Step = 1, Unit = "°" },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.GlobalFovEnabled", Label = "修改全局视野", Type = "toggle", Value = J(ex.GlobalFovEnabled) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.GlobalFieldOfView", Label = "全局视野（FOV）", Type = "slider", Value = J(ex.GlobalFieldOfView), Min = 5.0, Max = 150.0, Step = 1.0, Unit = "°" }
                            ]
                        },
                        new HudSectionSchema
                        {
                            Id = "motion",
                            Title = "运镜与镜头导入",
                            Fields =
                            [
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MouseLook", Label = "鼠标转向", Type = "toggle", Value = J(ex.MouseLook) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MouseInvertY", Label = "反转鼠标上下", Type = "toggle", Value = J(ex.MouseInvertY) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MouseSensitivity", Label = "鼠标灵敏度（度/像素）", Type = "slider", Value = J(ex.MouseSensitivity), Min = 0.01, Max = 2, Step = 0.01 },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.Smoothing", Label = "镜头平滑（%，0 为关闭）", Type = "slider", Value = J(ex.Smoothing), Min = 0, Max = 95, Step = 5, Unit = "ratio-percent" },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MotionPreset", Label = "运镜类型", Type = "dropdown", Value = J(ex.MotionPreset), Options = [new HudOptionSchema { Value = "orbit", Label = "环绕角色" }, new HudOptionSchema { Value = "dolly_zoom", Label = "推拉变焦" }, new HudOptionSchema { Value = "crane", Label = "升降" }, new HudOptionSchema { Value = "truck", Label = "横向平移" }] },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MotionSpeed", Label = "推拉/升降/平移速度（米/秒，可为负）", Type = "slider", Value = J(ex.MotionSpeed), Min = -20, Max = 20, Step = 0.1 },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.OrbitSpeed", Label = "环绕速度（度/秒，负数反向）", Type = "slider", Value = J(ex.OrbitSpeed), Min = -180.0, Max = 180.0, Step = 5.0, Unit = "°/s" },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MotionDuration", Label = "运镜时长（秒，0 为不限）", Type = "slider", Value = J(ex.MotionDuration), Min = 0, Max = 600, Step = 1, Unit = "s" },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MotionTargetHeight", Label = "注视点高度（米，相对角色脚底）", Type = "slider", Value = J(ex.MotionTargetHeight), Min = -5, Max = 5, Step = 0.1 },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.KeyframeSegmentSeconds", Label = "关键帧间隔（秒）", Type = "slider", Value = J(ex.KeyframeSegmentSeconds), Min = 0.2, Max = 60, Step = 0.5, Unit = "s" },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.KeyframeLoop", Label = "关键帧循环播放", Type = "toggle", Value = J(ex.KeyframeLoop) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdCameraFile", Label = "VMD 镜头文件", Type = "path", Value = J(ex.VmdCameraFile) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdCameraScale", Label = "VMD 缩放（米/MMD 单位）", Type = "slider", Value = J(ex.VmdCameraScale), Min = 0.001, Max = 10.0, Step = 0.005 },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdCameraFovBias", Label = "VMD 视野修正（度）", Type = "slider", Value = J(ex.VmdCameraFovBias), Min = -60.0, Max = 60.0, Step = 1.0, Unit = "°" },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdCameraLoop", Label = "VMD 镜头循环播放", Type = "toggle", Value = J(ex.VmdCameraLoop) }
                            ]
                        },
                        new HudSectionSchema
                        {
                            Id = "mmd",
                            Title = "MMD 播放与作品库",
                            Fields =
                            [
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MmdEnabled", Label = "启用 MMD 播放", Type = "toggle", Value = J(ex.MmdEnabled), Pills = ["实时"] },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdBodyEnabled", Label = "身体动作", Type = "toggle", Value = J(ex.VmdBodyEnabled) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdTerrainEnabled", Label = "地形贴合（实验）", Type = "toggle", Value = J(ex.VmdTerrainEnabled), Pills = ["实验"] },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdFaceEnabled", Label = "表情", Type = "toggle", Value = J(ex.VmdFaceEnabled) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MmdMusicEnabled", Label = "音乐", Type = "toggle", Value = J(ex.MmdMusicEnabled) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MmdOverlayEnabled", Label = "悬浮窗", Type = "toggle", Value = J(ex.MmdOverlayEnabled) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MmdOverlayVisible", Label = "进入游戏时显示悬浮窗", Type = "toggle", Value = J(ex.MmdOverlayVisible) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdMotionLoop", Label = "循环播放", Type = "toggle", Value = J(ex.VmdMotionLoop) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MmdLoop", Label = "作品循环", Type = "toggle", Value = J(ex.MmdLoop) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdSquadFollow", Label = "队友跟跳", Type = "toggle", Value = J(ex.VmdSquadFollow) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdSceneCast", Label = "人群跟跳", Type = "toggle", Value = J(ex.VmdSceneCast) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdPlacement", Label = "站位方式", Type = "dropdown", Value = J(ex.VmdPlacement),
                                    Options = [new HudOptionSchema { Value = "formation", Label = "作品站位" }, new HudOptionSchema { Value = "individual", Label = "各自原地" }, new HudOptionSchema { Value = "moving", Label = "允许移动" }] }
                            ]
                        },
                        new HudSectionSchema
                        {
                            Id = "mmd-hotkeys",
                            Title = "MMD 快捷键",
                            Collapsible = true,
                            CollapsedByDefault = true,
                            Fields =
                            [
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MmdPlayHotkey", Label = "播放/暂停", Type = "keycap", Value = J(ex.MmdPlayHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MmdStopHotkey", Label = "停止", Type = "keycap", Value = J(ex.MmdStopHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MmdCameraModeHotkey", Label = "镜头模式", Type = "keycap", Value = J(ex.MmdCameraModeHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MmdSeekBackHotkey", Label = "后退", Type = "keycap", Value = J(ex.MmdSeekBackHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MmdSeekForwardHotkey", Label = "前进", Type = "keycap", Value = J(ex.MmdSeekForwardHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MmdOverlayHotkey", Label = "悬浮窗", Type = "keycap", Value = J(ex.MmdOverlayHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MotionHotkey", Label = "运镜", Type = "keycap", Value = J(ex.MotionHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.RollLeftHotkey", Label = "左滚转", Type = "keycap", Value = J(ex.RollLeftHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.RollRightHotkey", Label = "右滚转", Type = "keycap", Value = J(ex.RollRightHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.FovWideHotkey", Label = "放大视野", Type = "keycap", Value = J(ex.FovWideHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.FovNarrowHotkey", Label = "缩小视野", Type = "keycap", Value = J(ex.FovNarrowHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.ViewResetHotkey", Label = "视野复位", Type = "keycap", Value = J(ex.ViewResetHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.KeyframeAddHotkey", Label = "记录机位", Type = "keycap", Value = J(ex.KeyframeAddHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.KeyframePlayHotkey", Label = "播放机位", Type = "keycap", Value = J(ex.KeyframePlayHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.KeyframeClearHotkey", Label = "清空机位", Type = "keycap", Value = J(ex.KeyframeClearHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdPlayHotkey", Label = "VMD 镜头", Type = "keycap", Value = J(ex.VmdPlayHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdMotionHotkey", Label = "身体动作", Type = "keycap", Value = J(ex.VmdMotionHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdMotionPauseHotkey", Label = "动作暂停", Type = "keycap", Value = J(ex.VmdMotionPauseHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdMotionStopHotkey", Label = "动作停止", Type = "keycap", Value = J(ex.VmdMotionStopHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.KeyframeSaveHotkey", Label = "保存机位", Type = "keycap", Value = J(ex.KeyframeSaveHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.KeyframeLoadHotkey", Label = "读取机位", Type = "keycap", Value = J(ex.KeyframeLoadHotkey) },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdClothMode", Label = "衣物物理", Type = "dropdown", Value = J(ex.VmdClothMode), Options = [new HudOptionSchema { Value = "stable", Label = "稳定" }, new HudOptionSchema { Value = "game", Label = "游戏原样" }, new HudOptionSchema { Value = "freeze", Label = "冻结" }] },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.VmdMotionScale", Label = "位移幅度（%）", Type = "slider", Value = J(ex.VmdMotionScale), Min = 0, Max = 500, Step = 5, Unit = "ratio-percent" },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MmdMusicGain", Label = "音乐音量（%）", Type = "slider", Value = J(ex.MmdMusicGain), Min = 0, Max = 200, Step = 5, Unit = "ratio-percent" },
                                new HudFieldSchema { Key = "mod.FreeCameraExtras.MmdSeekSeconds", Label = "快进/快退（秒）", Type = "slider", Value = J(ex.MmdSeekSeconds), Min = 0.5, Max = 60, Step = 1, Unit = "s" }
                            ]
                        },
                        new HudSectionSchema
                        {
                            Id = "mmd-library",
                            Title = "作品库",
                            Fields =
                            [
                                new HudFieldSchema { Key = "action.mmd.import", Label = "导入作品", Type = "button", Value = J(""), ActionId = "mmd.import" },
                                new HudFieldSchema { Key = "action.mmd.openFolder", Label = "打开文件夹", Type = "button", Value = J(""), ActionId = "mmd.openFolder" },
                                new HudFieldSchema { Key = "action.mmd.refresh", Label = "刷新", Type = "button", Value = J(""), ActionId = "mmd.refresh" }
                            ]
                        }
                    ]
                }
            ]
        };
    }

    /// <summary>显示增强。分区与 WinUI3 一致：显示适配器 / 组件部署；「使用须知」由 GuideSteps 承担。</summary>
    private static HudPageSchema BuildDisplayPage(DisplayConfiguration display) => new()
    {
        ModuleId = "display",
        ModuleCode = "BE-DSP",
        Title = "显示增强",
        Breadcrumb = "// BE / DISPLAY",
        GuideTitle = "使用须知",
        GuideSteps =
        [
            "OptiScaler 覆盖层由 Insert 键呼出，与战斗数据 F11/F12 不冲突。",
            "非 NVIDIA 显卡请开启欺骗并在游戏内选择 NVIDIA DLSS，由 OptiScaler 接管。",
            "请自行将 GPL-3.0 开源组件放入软件目录下的 payloads/optiscaler。"
        ],
        Tabs =
        [
            new HudTabSchema
            {
                Id = "display",
                Title = "显示增强",
                Sections =
                [
                    new HudSectionSchema
                    {
                        Id = "display-adapter",
                        Title = "显示适配器",
                        Fields =
                        [
                            new HudFieldSchema { Key = "display.Enabled", Label = "启用显示增强", Type = "toggle", Value = J(display.Enabled), Pills = ["需重启"] },
                            new HudFieldSchema
                            {
                                Key = "display.Backend",
                                Label = "超分后端",
                                Type = "dropdown",
                                Value = J(display.Backend.ToString()),
                                // 按当前 GPU 架构过滤（WinUI3 的 BuildBackendOptions）：N 卡只留「不启用」，
                                // 未知架构给全部。schema 在 Core，可以直接用 DisplayConfiguration。
                                Options = DisplayConfiguration.BackendsFor(GpuDetectionService.Detect().Architecture).
                                    Select(backend => new HudOptionSchema { Value = backend.ToString(), Label = DisplayConfiguration.DescribeBackend(backend) }).
                                    ToList()
                            },
                            new HudFieldSchema { Key = "display.GpuSpoofing", Label = "GPU 欺骗", Type = "toggle", Value = J(display.GpuSpoofing) },
                            new HudFieldSchema { Key = "display.Diagnostics", Label = "诊断日志", Type = "toggle", Value = J(display.Diagnostics) }
                        ]
                    },
                    new HudSectionSchema
                    {
                        Id = "display-deploy",
                        Title = "组件部署",
                        Fields =
                        [
                            new HudFieldSchema { Key = "action.display.install", Label = "安装 / 更新 OptiScaler", Type = "button", Value = J(""), ActionId = "display.install" },
                            new HudFieldSchema { Key = "action.display.apply", Label = "应用配置", Type = "button", ActionId = "display.apply" },
                            new HudFieldSchema { Key = "action.display.uninstall", Label = "卸载组件", Type = "button", Value = J(""), ActionId = "display.uninstall" }
                        ]
                    }
                ]
            }
        ]
    };

    /// <summary>界面增强。三个分区与 WinUI3 一致：移动端 UI 模式 / UID 水印 / HUD 显示。</summary>
    private static HudPageSchema BuildUiPage(ModConfiguration mod) => new()
    {
        ModuleId = "ui",
        ModuleCode = "BE-UI",
        Title = "界面增强",
        Breadcrumb = "// BE / UI",
        Tabs =
        [
            new HudTabSchema
            {
                Id = "ui",
                Title = "界面增强",
                Sections =
                [
                    new HudSectionSchema { Id = "mobile-ui", Title = "移动端 UI 模式", Fields = [ new HudFieldSchema { Key = "mod.MobileUiEnabled", Label = "使用手机版 UI", Type = "toggle", Value = J(mod.MobileUiEnabled), Pills = ["实时"] } ] },
                    new HudSectionSchema { Id = "uid", Title = "UID 水印", Fields = [ new HudFieldSchema { Key = "mod.HideUidEnabled", Label = "隐藏 UID 水印", Type = "toggle", Value = J(mod.HideUidEnabled), Pills = ["实时"] } ] },
                    new HudSectionSchema
                    {
                        Id = "hud",
                        Title = "HUD 显示",
                        Fields =
                        [
                            new HudFieldSchema { Key = "mod.HideHudEnabled", Label = "启用隐藏全部 HUD 热键", Type = "toggle", Value = J(mod.HideHudEnabled), Pills = ["实时"] },
                            new HudFieldSchema { Key = "mod.HideHudToggleHotkey", Label = "HUD 显示切换热键", Type = "keycap", Value = J(mod.HideHudToggleHotkey) }
                        ]
                    }
                ]
            }
        ]
    };

    /// <summary>配音语言。两个总开关在 WinUI3 里位于「设置角色语言」分区之上，不属于任何分区。</summary>
    private static HudPageSchema BuildVoicePage(ModConfiguration mod) => new()
    {
        ModuleId = "voice",
        ModuleCode = "BE-VOX",
        Title = "配音语言",
        Breadcrumb = "// BE / VOICE",
        Tabs =
        [
            new HudTabSchema
            {
                Id = "voice",
                Title = "配音语言",
                Sections =
                [
                    new HudSectionSchema
                    {
                        // WinUI3 的 VoiceRuleSectionTitle：两个 toggle 与角色/语言选择同属「设置角色语言」，
                        // 角色下拉 + 语言 RadioButtons + 添加规则按钮由 GUI 的 SchemaPage.Voice 面板补。
                        Id = "voice-rule",
                        Title = "设置角色语言",
                        Fields =
                        [
                            new HudFieldSchema { Key = "mod.VoiceRouterEnabled", Label = "启用按角色配音", Type = "toggle", Value = J(mod.VoiceRouterEnabled), Pills = ["需重启"] },
                            new HudFieldSchema { Key = "mod.ReplaceNarrativeVoice", Label = "替换剧情语音与口型", Type = "toggle", Value = J(mod.ReplaceNarrativeVoice) }
                        ]
                    }
                    // 「已配置角色」分区（VoiceConfiguredSectionTitle）是规则列表，
                    // 由 SchemaPage.AddVoiceRulesAsync 渲染，不走 schema。
                ]
            }
        ]
    };

    /// <summary>音乐集成。分区与 WinUI3 一致：OmniMix 后端 / 替换范围 / 缓冲与回退。</summary>
    private static HudPageSchema BuildMusicPage(ModConfiguration mod) => new()
    {
        ModuleId = "music",
        ModuleCode = "BE-BGM",
        Title = "OmniMix 音乐集成",
        Breadcrumb = "// BE / MUSIC",
        Tabs =
        [
            new HudTabSchema
            {
                Id = "music",
                Title = "音乐集成",
                Sections =
                [
                    new HudSectionSchema
                    {
                        Id = "music-master",
                        Title = "音乐替换",
                        Fields =
                        [
                            new HudFieldSchema { Key = "mod.MusicReplacementEnabled", Label = "启用音乐替换", Type = "toggle", Value = J(mod.MusicReplacementEnabled), Pills = ["需重启"] }
                        ]
                    },
                    new HudSectionSchema
                    {
                        Id = "music-backend",
                        Title = "OmniMix 后端",
                        Fields =
                        [
                            new HudFieldSchema { Key = "mod.OmniMixBackendExe", Label = "OmniMixPlayer.Backend.exe", Type = "path", Value = J(mod.OmniMixBackendExe) },
                            // WinUI3 的 UnregisterOmniMixButton：清注册并把「启用音乐替换」关掉。
                            new HudFieldSchema { Key = "action.omnimix.unregister", Label = "解除注册", Type = "button", Value = J(""), ActionId = "omnimix.unregister" }
                        ]
                    },
                    new HudSectionSchema
                    {
                        Id = "music-scope",
                        Title = "替换范围",
                        Fields =
                        [
                            new HudFieldSchema { Key = "mod.ReplaceLoginMusic", Label = "登录场景", Type = "toggle", Value = J(mod.ReplaceLoginMusic) },
                            new HudFieldSchema { Key = "mod.ReplaceMetaMusic", Label = "主界面与基地", Type = "toggle", Value = J(mod.ReplaceMetaMusic) },
                            new HudFieldSchema { Key = "mod.ReplaceGameplayMusic", Label = "游戏内场景", Type = "toggle", Value = J(mod.ReplaceGameplayMusic) }
                        ]
                    },
                    new HudSectionSchema
                    {
                        Id = "music-buffer",
                        Title = "缓冲与回退",
                        Fields =
                        [
                            new HudFieldSchema { Key = "mod.MusicTargetLatency", Label = "OmniMix 目标延迟 (秒)", Type = "slider", Value = J(mod.MusicTargetLatency), Min = 0.1, Max = 2, Step = 0.05, Unit = "s" },
                            new HudFieldSchema { Key = "mod.MusicPrebufferMilliseconds", Label = "本地预缓冲 (毫秒)", Type = "slider", Value = J(mod.MusicPrebufferMilliseconds), Min = 50, Max = 1000, Step = 25, Unit = "ms" },
                            new HudFieldSchema { Key = "mod.FallbackToNativeMusic", Label = "故障时恢复原游戏音乐", Type = "toggle", Value = J(mod.FallbackToNativeMusic) },
                        ]
                    }
                ]
            }
        ]
    };

    /// <summary>动作模块。WinUI3 是单个「冲刺持续」页，五个开关直接挂在页面上。</summary>
    private static HudPageSchema BuildActionsPage(ModConfiguration mod) => new()
    {
        ModuleId = "actions",
        ModuleCode = "BE-ACT",
        Title = "动作模块",
        Breadcrumb = "// BE / ACTIONS",
        Tabs =
        [
            new HudTabSchema
            {
                Id = "actions",
                Title = "冲刺持续",
                Sections =
                [
                    new HudSectionSchema
                    {
                        Id = "dash",
                        Title = "冲刺持续",
                        Fields =
                        [
                            new HudFieldSchema { Key = "mod.ContinuousSpecialDashAglinaEnabled", Label = "洁尔佩塔", Type = "toggle", Value = J(mod.ContinuousSpecialDashAglinaEnabled), Pills = ["实时"] },
                            new HudFieldSchema { Key = "mod.ContinuousSpecialDashLiinoEnabled", Label = "梨诺", Type = "toggle", Value = J(mod.ContinuousSpecialDashLiinoEnabled), Pills = ["实时"] },
                            new HudFieldSchema { Key = "mod.LiinoCleanDashEnabled", Label = "隐藏机甲与光效", Type = "toggle", Value = J(mod.LiinoCleanDashEnabled) },
                            new HudFieldSchema { Key = "mod.ContinuousSpecialDashJsspsiEnabled", Label = "祀", Type = "toggle", Value = J(mod.ContinuousSpecialDashJsspsiEnabled), Pills = ["实时"] },
                            new HudFieldSchema { Key = "mod.JsspsiQualityEnabled", Label = "高质量过渡", Type = "toggle", Value = J(mod.JsspsiQualityEnabled) }
                        ]
                    }
                ]
            }
        ]
    };

    /// <summary>开屏。四个分区与 WinUI3 一致：界面视觉 / 角色与动作 / 播放速度 / 连续循环。</summary>
    private static HudPageSchema BuildModelPage(ModConfiguration mod) => new()
    {
        ModuleId = "model",
        ModuleCode = "BE-TTL",
        Title = "开屏",
        Breadcrumb = "// BE / TITLE",
        Tabs =
        [
            new HudTabSchema
            {
                Id = "model",
                Title = "开屏",
                Sections =
                [
                    new HudSectionSchema
                    {
                        Id = "title-visual",
                        Title = "界面视觉",
                        Fields =
                        [
                            new HudFieldSchema { Key = "mod.LogoThemeEnabled", Label = "自定义 Logo 与色带主题色", Type = "toggle", Value = J(mod.LogoThemeEnabled) },
                            new HudFieldSchema { Key = "mod.LogoThemeColor", Label = "主题颜色", Type = "color", Value = J(mod.LogoThemeColor) },
                            new HudFieldSchema { Key = "mod.ModelReplacementEnabled", Label = "启用角色替换", Type = "toggle", Value = J(mod.ModelReplacementEnabled), Pills = ["需重启"] }
                        ]
                    },
                    new HudSectionSchema
                    {
                        Id = "title-character",
                        Title = "角色与动作",
                        Fields =
                        [
                            // WinUI3 是 CharacterComboBox / FinalActionComboBox（选项来自 PresetOptions），
                            // 不是自由文本；这里给全量选项，GUI 走 dropdown。
                            new HudFieldSchema
                            {
                                Key = "mod.Character",
                                Label = "角色模型",
                                Type = "dropdown",
                                Value = J(mod.Character),
                                Options = PresetOptions.Characters.
                                    Select(character => new HudOptionSchema { Value = character.Id, Label = character.DisplayName }).
                                    ToList()
                            },
                            // 最后动作的选项跟随「角色模型」联动（WinUI3 的 RefreshActionOptions：
                            // character.Actions），schema 的静态 Options 表达不了，
                            // 所以这里只给当前角色那一组，由 GUI 在角色变化时重填。
                            new HudFieldSchema
                            {
                                Key = "mod.FinalAction",
                                Label = "最后动作",
                                Type = "dropdown",
                                Value = J(mod.FinalAction),
                                Options = (PresetOptions.Characters.
                                    FirstOrDefault(character => character.Id.Equals(mod.Character, StringComparison.OrdinalIgnoreCase))?.
                                    Actions ?? []).
                                    Select(action => new HudOptionSchema { Value = action.Id, Label = action.DisplayName }).
                                    ToList()
                            },
                            new HudFieldSchema { Key = "mod.StartYaw", Label = "起始角度 (°)", Type = "slider", Value = J(mod.StartYaw), Min = -360, Max = 360, Step = 1, Unit = "°" },
                            new HudFieldSchema { Key = "mod.TurnDuration", Label = "转正时长 (秒)", Type = "slider", Value = J(mod.TurnDuration), Min = 0.1, Max = 15, Step = 0.1, Unit = "s" },
                            new HudFieldSchema { Key = "mod.Scale", Label = "模型缩放", Type = "slider", Value = J(mod.Scale), Min = 0.05, Max = 10.0, Step = 0.05 },
                            new HudFieldSchema { Key = "mod.ForwardLeanSample", Label = "前倾采样 (秒)", Type = "slider", Value = J(mod.ForwardLeanSample), Min = 0, Max = 5, Step = 0.1, Unit = "s" }
                        ]
                    },
                    new HudSectionSchema
                    {
                        Id = "title-speed",
                        Title = "播放速度",
                        Fields =
                        [
                            new HudFieldSchema { Key = "mod.SitLoopSpeed", Label = "坐姿循环", Type = "slider", Value = J(mod.SitLoopSpeed), Min = 0.05, Max = 10.0, Step = 0.05 },
                            new HudFieldSchema { Key = "mod.SitSpecialSpeed", Label = "坐姿小动作", Type = "slider", Value = J(mod.SitSpecialSpeed), Min = 0.05, Max = 10.0, Step = 0.05 },
                            new HudFieldSchema { Key = "mod.SitToWalkSpeed", Label = "起身过渡", Type = "slider", Value = J(mod.SitToWalkSpeed), Min = 0.05, Max = 10.0, Step = 0.05 },
                            new HudFieldSchema { Key = "mod.FinalSpeed", Label = "最后动作", Type = "slider", Value = J(mod.FinalSpeed), Min = 0.05, Max = 10.0, Step = 0.05 }
                        ]
                    },
                    new HudSectionSchema
                    {
                        Id = "title-loop",
                        Title = "连续循环",
                        Fields =
                        [
                            new HudFieldSchema { Key = "mod.FinalLoop", Label = "原生循环", Type = "toggle", Value = J(mod.FinalLoop) },
                            new HudFieldSchema { Key = "mod.ForceLoop", Label = "强制循环", Type = "toggle", Value = J(mod.ForceLoop) },
                            new HudFieldSchema { Key = "mod.UseCrossfade", Label = "双 Playable 交叉混合", Type = "toggle", Value = J(mod.UseCrossfade) },
                            new HudFieldSchema { Key = "mod.LoopStart", Label = "循环起点 (秒)", Type = "slider", Value = J(mod.LoopStart), Min = 0, Max = 30, Step = 0.05, Unit = "s" },
                            new HudFieldSchema { Key = "mod.LoopEnd", Label = "循环终点 (秒)", Type = "slider", Value = J(mod.LoopEnd), Min = 0.05, Max = 60, Step = 0.05, Unit = "s" },
                            new HudFieldSchema { Key = "mod.CrossfadeDuration", Label = "混合时长 (秒)", Type = "slider", Value = J(mod.CrossfadeDuration), Min = 0.01, Max = 30, Step = 0.05, Unit = "s" }
                        ]
                    }
                ]
            }
        ]
    };

    private static HudPageSchema BuildSettingsPage(AppSettings app) => new()
    {
        ModuleId = "settings",
        ModuleCode = "BE-SYS",
        Title = "设置",
        Breadcrumb = "// BE / SETTINGS",
        Tabs =
        [
            new HudTabSchema
            {
                Id = "paths",
                Title = "运行路径",
                Sections =
                [
                    new HudSectionSchema
                    {
                        Id = "paths",
                        Title = "运行路径",
                        Fields =
                        [
                            new HudFieldSchema { Key = "app.GameExecutablePath", Label = "游戏程序", Type = "path", Value = J(app.GameExecutablePath) },
                            new HudFieldSchema { Key = "app.OfficialLauncherPath", Label = "官方启动器", Type = "path", Value = J(app.OfficialLauncherPath) },
                            new HudFieldSchema { Key = "app.BypassOfficialLauncher", Label = "Steam 原生版 / 直启", Type = "toggle", Value = J(app.BypassOfficialLauncher) },
                            new HudFieldSchema { Key = "app.GameLaunchArguments", Label = "游戏启动参数（可选）", Type = "text", Value = J(app.GameLaunchArguments) },
                            new HudFieldSchema { Key = "action.paths.scan", Label = "重新扫描", Type = "button", Value = J(""), ActionId = "paths.scan" },
                            // WinUI3 的「配置目录」「运行日志」按钮：路径由 paths.info 给出，GUI 面板渲染。
                            new HudFieldSchema { Key = "action.paths.configFolder", Label = "配置目录", Type = "button", Value = J(""), ActionId = "paths.configFolder" },
                            new HudFieldSchema { Key = "action.paths.log", Label = "运行日志", Type = "button", Value = J(""), ActionId = "paths.log" }
                        ]
                    }
                ]
            },
            new HudTabSchema
            {
                Id = "loader",
                Title = "加载方式",
                Sections =
                [
                    new HudSectionSchema
                    {
                        Id = "loader",
                        Title = "加载方式",
                        Fields =
                        [
                            new HudFieldSchema
                            {
                                Key = "app.LoaderMode",
                                Label = "注入 / 加载模式",
                                Type = "segmented",
                                Value = J(app.LoaderMode),
                                Options =
                                [
                                    new HudOptionSchema { Value = "none", Label = "不注入" },
                                    new HudOptionSchema { Value = "injector", Label = "内置注入器" },
                                    new HudOptionSchema { Value = "xinput", Label = "XInput 自启动" }
                                ]
                            },
                            new HudFieldSchema { Key = "action.xinput.install", Label = "安装或更新 XInput", Type = "button", Value = J(""), ActionId = "xinput.install" },
                            new HudFieldSchema { Key = "action.xinput.uninstall", Label = "从游戏目录卸载 XInput", Type = "button", Value = J(""), ActionId = "xinput.uninstall" },
                            // Steam 启动入口放在设置页，不必先进「Steam 集成」二级页。
                            new HudFieldSchema { Key = "action.steam.launch", Label = "从 Steam 启动国服", Type = "button", Value = J(""), ActionId = "steam.launch" }
                        ]
                    }
                ]
            },
            new HudTabSchema
            {
                Id = "steam",
                Title = "Steam 集成",
                Sections =
                [
                    new HudSectionSchema
                    {
                        Id = "steam-actions",
                        Title = "Steam 非 Steam 游戏与元数据",
                        Fields =
                        [
                            new HudFieldSchema { Key = "action.steam.inspect", Label = "检测 Steam 环境", Type = "button", Value = J(""), ActionId = "steam.inspect" }
                        ]
                    }
                ]
            },
            new HudTabSchema
            {
                Id = "appearance",
                Title = "外观与语言",
                Sections =
                [
                    new HudSectionSchema
                    {
                        Id = "appearance",
                        Title = "外观与语言",
                        Fields =
                        [
                            new HudFieldSchema
                            {
                                Key = "app.Language",
                                Label = "界面语言",
                                Type = "dropdown",
                                Value = J(app.Language),
                                Options =
                                [
                                    new HudOptionSchema { Value = "System", Label = "跟随系统" },
                                    new HudOptionSchema { Value = "zh-CN", Label = "简体中文" },
                                    new HudOptionSchema { Value = "en-US", Label = "English" }
                                ]
                            },
                            new HudFieldSchema
                            {
                                Key = "app.Theme",
                                Label = "应用主题",
                                Type = "dropdown",
                                Value = J(app.Theme),
                                Options =
                                [
                                    new HudOptionSchema { Value = "Default", Label = "跟随系统" },
                                    new HudOptionSchema { Value = "Light", Label = "浅色" },
                                    new HudOptionSchema { Value = "Dark", Label = "深色" }
                                ]
                            }
                        ]
                    }
                ]
            },
            new HudTabSchema
            {
                Id = "shortcuts",
                Title = "桌面快捷方式",
                Sections =
                [
                    new HudSectionSchema
                    {
                        Id = "shortcuts",
                        Title = "桌面快捷方式",
                        Fields =
                        [
                            new HudFieldSchema { Key = "action.shortcut.app", Label = "创建 Better Endfield Next 快捷方式", Type = "button", Value = J(""), ActionId = "shortcut.app" },
                            new HudFieldSchema { Key = "action.shortcut.game", Label = "创建一键启动终末地快捷方式", Type = "button", Value = J(""), ActionId = "shortcut.game" }
                        ]
                    }
                ]
            }
        ]
    };

    private static HudPageSchema BuildMediaScreenPage(ModConfiguration mod)
    {
        MediaScreenConfiguration ms = mod.MediaScreen;
        return new HudPageSchema
        {
            ModuleId = "media-screen",
            ModuleCode = "BE-MED",
            Title = "会客室媒体屏",
            Breadcrumb = "// BE / MEDIA SCREEN",
            Tabs =
            [
                new HudTabSchema
                {
                    Id = "main",
                    Title = "媒体屏配置",
                    Sections =
                    [
                        new HudSectionSchema
                        {
                            Id = "media-source",
                            Title = "播放源与屏幕开关",
                            Fields =
                            [
                                new HudFieldSchema { Key = "mod.MediaScreen.Enabled", Label = "启用会客室媒体屏", Type = "toggle", Value = J(ms.Enabled), Pills = ["实时"] },
                                new HudFieldSchema { Key = "mod.MediaScreen.WallScreenEnabled", Label = "启用墙面大屏", Type = "toggle", Value = J(ms.WallScreenEnabled) },
                                new HudFieldSchema { Key = "mod.MediaScreen.DeskScreenEnabled", Label = "启用桌面副屏", Type = "toggle", Value = J(ms.DeskScreenEnabled) },
                                new HudFieldSchema
                                {
                                    Key = "mod.MediaScreen.DeskFitMode",
                                    Label = "小屏画面适配",
                                    Type = "dropdown",
                                    Value = J(ms.DeskFitMode),
                                    Options =
                                    [
                                        new HudOptionSchema { Value = "fit", Label = "等比缩放" },
                                        new HudOptionSchema { Value = "crop", Label = "裁剪铺满" },
                                        new HudOptionSchema { Value = "stretch", Label = "拉伸铺满" }
                                    ]
                                },
                                new HudFieldSchema
                                {
                                    Key = "mod.MediaScreen.Source",
                                    Label = "来源",
                                    Type = "segmented",
                                    Value = J(ms.Source),
                                    Options =
                                    [
                                        new HudOptionSchema { Value = "image", Label = "图片" },
                                        new HudOptionSchema { Value = "slideshow", Label = "图片轮播" },
                                        new HudOptionSchema { Value = "video", Label = "视频文件" },
                                        new HudOptionSchema { Value = "window", Label = "本地窗口" }
                                    ]
                                },
                                new HudFieldSchema { Key = "mod.MediaScreen.SourcePath", Label = "文件路径", Type = "path", Value = J(ms.SourcePath) },
                                // 轮播图片是「每行一个路径」的多行文本，path 类型表达不了，用 text。
                                new HudFieldSchema { Key = "mod.MediaScreen.ImagePaths", Label = "轮播图片（每行一个路径）", Type = "text", Value = J(ms.ImagePaths) },
                                // 窗口选择依赖运行期枚举，由 GUI 的媒体屏面板调 mediaScreen.listWindows 渲染。
                                new HudFieldSchema { Key = "mod.MediaScreen.TargetObject", Label = "屏幕对象路径", Type = "text", Value = J(ms.TargetObject) }
                            ]
                        },
                        new HudSectionSchema
                        {
                            Id = "media-playback",
                            Title = "音频、画面与热键",
                            Fields =
                            [
                                new HudFieldSchema { Key = "mod.MediaScreen.AudioEnabled", Label = "启用视频音频", Type = "toggle", Value = J(ms.AudioEnabled) },
                                new HudFieldSchema { Key = "mod.MediaScreen.PauseWindowBgm", Label = "窗口捕获时暂停游戏 BGM", Type = "toggle", Value = J(ms.PauseWindowBgm) },
                                new HudFieldSchema { Key = "mod.MediaScreen.Loop", Label = "循环播放", Type = "toggle", Value = J(ms.Loop) },
                                new HudFieldSchema { Key = "mod.MediaScreen.Gain", Label = "音量", Type = "slider", Value = J(ms.Gain), Min = 0.0, Max = MediaScreenConfiguration.MaxGain, Step = 0.05 },
                                new HudFieldSchema { Key = "mod.MediaScreen.SlideInterval", Label = "轮播间隔（秒）", Type = "slider", Value = J(ms.SlideInterval), Min = 1.0, Max = MediaScreenConfiguration.MaxInterval, Step = 1.0, Unit = "s" },
                                // 画布宽高：WinUI3 是自定义分辨率输入框，上限受 MaxDimension / MaxPixels 约束。
                                new HudFieldSchema { Key = "mod.MediaScreen.Width", Label = "画布宽度", Type = "slider", Value = J((double)ms.Width), Min = MediaScreenConfiguration.MinDimension, Max = MediaScreenConfiguration.MaxDimension, Step = 16.0, Unit = "px" },
                                new HudFieldSchema { Key = "mod.MediaScreen.Height", Label = "画布高度", Type = "slider", Value = J((double)ms.Height), Min = MediaScreenConfiguration.MinDimension, Max = MediaScreenConfiguration.MaxDimension, Step = 16.0, Unit = "px" },
                                new HudFieldSchema { Key = "mod.MediaScreen.Fps", Label = "窗口捕获帧率", Type = "slider", Value = J((double)ms.Fps), Min = 1.0, Max = MediaScreenConfiguration.MaxFps, Step = 1.0, Unit = "fps" },
                                new HudFieldSchema { Key = "mod.MediaScreen.Hotkey", Label = "启停快捷键", Type = "keycap", Value = J(ms.Hotkey) },
                                new HudFieldSchema { Key = "mod.MediaScreen.PauseHotkey", Label = "暂停热键", Type = "keycap", Value = J(ms.PauseHotkey) },
                                new HudFieldSchema { Key = "mod.MediaScreen.ControlHotkey", Label = "控制热键", Type = "keycap", Value = J(ms.ControlHotkey) }
                            ]
                        }
                    ]
                }
            ]
        };
    }

    private static HudPageSchema BuildWeaponAppearancePage(ModConfiguration mod)
    {
        WeaponAppearanceConfiguration wa = mod.WeaponAppearance;
        return new HudPageSchema
        {
            ModuleId = "weapon-appearance",
            ModuleCode = "BE-WPN",
            Title = "管理员外观",
            Breadcrumb = "// BE / ADMIN GEAR",
            Tabs =
            [
                new HudTabSchema
                {
                    Id = "main",
                    Title = "外观替换",
                    Sections =
                    [
                        new HudSectionSchema
                        {
                            Id = "wa-master",
                            Title = "管理员外观总控",
                            Fields =
                            [
                                new HudFieldSchema { Key = "mod.WeaponAppearance.Enabled", Label = "启用管理员外观替换", Type = "toggle", Value = J(wa.Enabled), Pills = ["实时"] },
                                new HudFieldSchema { Key = "mod.WeaponAppearance.ReplaceWeapon", Label = "替换武器外观", Type = "toggle", Value = J(wa.ReplaceWeapon) },
                                // WinUI3 是 WeaponModeCombo / CharacterModeCombo（有固定预设），不是自由文本。
                                new HudFieldSchema
                                {
                                    Key = "mod.WeaponAppearance.WeaponMode",
                                    Label = "武器风格预设",
                                    Type = "dropdown",
                                    Value = J(wa.WeaponMode),
                                    Options =
                                    [
                                        new HudOptionSchema { Value = "ink", Label = "宏愿 · 剧情水墨流光" },
                                        new HudOptionSchema { Value = "default", Label = "原版默认外观" }
                                    ]
                                },
                                new HudFieldSchema { Key = "mod.WeaponAppearance.ReplaceCharacter", Label = "替换角色外观", Type = "toggle", Value = J(wa.ReplaceCharacter) },
                                new HudFieldSchema
                                {
                                    Key = "mod.WeaponAppearance.CharacterMode",
                                    Label = "角色风格预设",
                                    Type = "dropdown",
                                    Value = J(wa.CharacterMode),
                                    Options =
                                    [
                                        new HudOptionSchema { Value = "ink", Label = "剧情水墨专属服装" },
                                        new HudOptionSchema { Value = "unmasked", Label = "剧情摘面具形态" },
                                        new HudOptionSchema { Value = "default", Label = "原版默认形态" }
                                    ]
                                },
                                new HudFieldSchema { Key = "mod.WeaponAppearance.ReplaceEffects", Label = "替换特效外观", Type = "toggle", Value = J(wa.ReplaceEffects) }
                                // EffectsMode 在 WinUI3 里没有独立控件：它由 ReplaceEffects 派生
                                // （开启写 "ink"，关闭写 "default"），所以不暴露成字段。
                            ]
                        }
                    ]
                }
            ]
        };
    }

    private static HudPageSchema BuildGachaPage(AppSettings app) => new()
    {
        ModuleId = "gacha",
        ModuleCode = "BE-GCH",
        Title = "寻访查询",
        Breadcrumb = "// BE / HEADHUNTING",
        GuideTitle = "寻访记录获取说明",
        GuideSteps =
        [
            "确保已开启“启用寻访管道监听”，并启动游戏进入寻访历史记录页面。",
            "点击“立即同步寻访记录”，后端会通过游戏内命名管道自动获取会话令牌并拉取记录。",
            "拉取结果会自动去重并保存在本地，可随时导出或分享快照。"
        ],
        Tabs =
        [
            new HudTabSchema
            {
                Id = "main",
                Title = "寻访记录",
                Sections =
                [
                    new HudSectionSchema
                    {
                        Id = "gacha-sync",
                        Title = "同步与管道",
                        Fields =
                        [
                            new HudFieldSchema { Key = "app.GachaEnabled", Label = "启用寻访管道监听", Type = "toggle", Value = J(app.GachaEnabled), Pills = ["实时"] },
                            new HudFieldSchema { Key = "action.gacha.sync", Label = "立即同步寻访记录", Type = "button", Value = J(""), ActionId = "gacha.sync" },
                            new HudFieldSchema { Key = "action.gacha.export", Label = "导出本地寻访记录", Type = "button", Value = J(""), ActionId = "gacha.export" }
                        ]
                    }
                ]
            }
        ]
    };

    /// <summary>战斗数据。分区与 WinUI3 一致：显示与快捷键 / 记录方式；历史统计与记录明细是动态面板。</summary>
    private static HudPageSchema BuildCombatPage(ModConfiguration mod) => new()
    {
        ModuleId = "combat",
        ModuleCode = "BE-CMB",
        Title = "战斗数据",
        Breadcrumb = "// BE / COMBAT",
        Tabs =
        [
            new HudTabSchema
            {
                Id = "combat",
                Title = "战斗数据",
                Sections =
                [
                    new HudSectionSchema
                    {
                        Id = "combat-master",
                        Title = "战斗数据统计",
                        Fields =
                        [
                            new HudFieldSchema { Key = "mod.CombatStatsEnabled", Label = "启用战斗数据统计", Type = "toggle", Value = J(mod.CombatStatsEnabled), Pills = ["实时"] }
                        ]
                    },
                    new HudSectionSchema
                    {
                        Id = "combat-display",
                        Title = "显示与快捷键",
                        Fields =
                        [
                            new HudFieldSchema { Key = "mod.HideDamageNumbers", Label = "隐藏伤害数字", Type = "toggle", Value = J(mod.HideDamageNumbers) },
                            new HudFieldSchema { Key = "mod.CombatOverlayEnabled", Label = "显示战斗悬浮窗", Type = "toggle", Value = J(mod.CombatOverlayEnabled) },
                            new HudFieldSchema { Key = "mod.CombatOverlayVisible", Label = "悬浮窗初始可见性", Type = "toggle", Value = J(mod.CombatOverlayVisible) },
                            new HudFieldSchema { Key = "mod.CombatRdpsDisplay", Label = "悬浮窗与本地排行口径", Type = "toggle", Value = J(mod.CombatRdpsDisplay) },
                            new HudFieldSchema { Key = "mod.CombatToggleHotkey", Label = "开始/停止记录快捷键", Type = "keycap", Value = J(mod.CombatToggleHotkey) },
                            new HudFieldSchema { Key = "mod.CombatOverlayHotkey", Label = "显示/隐藏悬浮窗快捷键", Type = "keycap", Value = J(mod.CombatOverlayHotkey) }
                        ]
                    },
                    new HudSectionSchema
                    {
                        Id = "combat-record",
                        Title = "记录方式",
                        Fields =
                        [
                            new HudFieldSchema { Key = "mod.AutoDungeonSession", Label = "自动记录", Type = "toggle", Value = J(mod.AutoDungeonSession) }
                        ]
                    }
                ]
            }
        ]
    };

    private static HudPageSchema BuildWorkshopPage() => new()
    {
        ModuleId = "workshop",
        ModuleCode = "BE-WKS",
        Title = "创意工坊",
        Breadcrumb = "// BE / WORKSHOP",
        Tabs =
        [
            new HudTabSchema
            {
                Id = "main",
                Title = "Mod 资源库",
                Sections =
                [
                    new HudSectionSchema
                    {
                        Id = "workshop-actions",
                        Title = "工坊入口",
                        Fields =
                        [
                            new HudFieldSchema { Key = "action.workshop.refresh", Label = "刷新创意工坊列表", Type = "button", Value = J(""), ActionId = "workshop.refresh" }
                        ]
                    }
                ]
            }
        ]
    };

    private static HudPageSchema BuildCustomModelPage() => new()
    {
        ModuleId = "custom-model",
        ModuleCode = "BE-BEM",
        Title = "角色外观",
        Breadcrumb = "// BE / CHARACTERS",
        Tabs =
        [
            new HudTabSchema
            {
                Id = "main",
                Title = "BEM 自定义外观",
                Sections =
                [
                    new HudSectionSchema
                    {
                        Id = "bem-library",
                        Title = "外观包管理",
                        Fields =
                        [
                            new HudFieldSchema { Key = "action.mods.refresh", Label = "扫描已安装 .bem 外观包", Type = "button", Value = J(""), ActionId = "mods.refresh" },
                            new HudFieldSchema { Key = "action.mods.import", Label = "导入 .bem 外观包", Type = "button", Value = J(""), ActionId = "mods.import" },
                            new HudFieldSchema { Key = "action.mods.openFolder", Label = "打开外观包目录", Type = "button", Value = J(""), ActionId = "mods.openFolder" }
                        ]
                    }
                ]
            }
        ]
    };

    private static HudPageSchema BuildAboutPage(AppSettings app) => new()
    {
        ModuleId = "about",
        ModuleCode = "BE-ABT",
        Title = "关于与赞助",
        Breadcrumb = "// BE / ABOUT",
        Tabs =
        [
            new HudTabSchema
            {
                Id = "main",
                Title = "关于",
                Sections =
                [
                    new HudSectionSchema
                    {
                        Id = "about-updates",
                        Title = "版本与资源更新",
                        Fields =
                        [
                            new HudFieldSchema { Key = "app.AutoCheckUpdates", Label = "启动时自动检查更新", Type = "toggle", Value = J(app.AutoCheckUpdates) },
                            new HudFieldSchema { Key = "action.about.checkUpdates", Label = "检查软件更新", Type = "button", Value = J(""), ActionId = "about.checkUpdates" },
                            new HudFieldSchema { Key = "action.about.updateResources", Label = "更新本地资源包", Type = "button", Value = J(""), ActionId = "about.updateResources" },
                            new HudFieldSchema { Key = "action.about.viewDisclaimer", Label = "查看免责声明", Type = "button", Value = J(""), ActionId = "about.viewDisclaimer" }
                        ]
                    },
                    new HudSectionSchema
                    {
                        Id = "about-sponsor",
                        Title = "给作者充一点 Token（赞助）",
                        InfoTooltip = "感谢支持 Better Endfield Next 的持续维护与开源开发。",
                        Fields =
                        [
                            new HudFieldSchema { Key = "action.about.sponsor", Label = "查看赞助方式", Type = "button", Value = J(""), ActionId = "about.sponsor" },
                            new HudFieldSchema { Key = "action.about.copyQqGroup", Label = "复制交流群号", Type = "button", Value = J(""), ActionId = "about.copyQqGroup" }
                        ]
                    }
                ]
            }
        ]
    };
}
