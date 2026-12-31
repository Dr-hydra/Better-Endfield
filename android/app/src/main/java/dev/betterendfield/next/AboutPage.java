package dev.betterendfield.next;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.widget.Toast;

import androidx.compose.ui.platform.ComposeView;

import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

import dev.betterendfield.next.ui.BemAction;
import dev.betterendfield.next.ui.BemActionItem;
import dev.betterendfield.next.ui.BemActions;
import dev.betterendfield.next.ui.BemBrand;
import dev.betterendfield.next.ui.BemCaption;
import dev.betterendfield.next.ui.BemChoice;
import dev.betterendfield.next.ui.BemRow;
import dev.betterendfield.next.ui.BemSettings;
import dev.betterendfield.next.ui.BemSettingsState;
import dev.betterendfield.next.ui.BemText;
import dev.betterendfield.next.ui.BemToggle;

/** Desktop About content, with manual update checks for Android APK releases. */
final class AboutPage {
    private static final String REPOSITORY = "https://github.com/Dr-hydra/Better-Endfield";
    private static final String RELEASES = REPOSITORY + "/releases";
    private static final String QQ_GROUP = "851586605";
    private static final String DISCORD_COMMUNITY = "https://discord.gg/F49akXaxy8";
    private static final String[] LANGUAGE_VALUES = {"system", "zh-CN", "en"};
    private static final String[] LANGUAGE_LABELS = {"跟随系统 / System", "简体中文", "English"};
    private static final int IMPORT_RESOURCE_PACK = 7412;

    private static String disclaimer() { return
            Text.of("本软件会将本机代码注入游戏进程，并在运行时修改模型、动画和语音资源选择。\n\n")
            + Text.of("可能的风险包括游戏崩溃、存档或配置异常、更新后失效，以及被游戏安全或反作弊系统识别。使用在线账号可能产生账号限制风险。\n\n")
            + Text.of("本项目为非官方实验工具，与鹰角网络、峘形山工作室及 GRYPHLINE 无关，也不提供任何形式的担保。请自行备份重要数据，遵守游戏服务条款，并自行承担使用后果。\n\n")
            + Text.of("本软件不负责停用或绕过反作弊组件；游戏更新后如签名不匹配，相关 Hook 应停止使用，等待适配。");
    }

    private final Activity activity;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final BemSettingsState state = new BemSettingsState();
    private volatile boolean closed;
    private String releaseUrl = RELEASES;
    private boolean checking;
    private String updateResult = "";
    private boolean exportRunning;
    private String exportResult = "";
    private String resourceStatus = "";
    private boolean resourceBusy;

    AboutPage(Activity activity, ComposeView view) {
        this.activity = activity;
        BemSettings.bind(view, Text.of("关于"), "", () -> {}, state, false);
        render();
    }

    /** Rebuilds the page. Long running actions post back here when they finish. */
    private void render() {
        List<BemRow> rows = new ArrayList<>();
        rows.add(new BemBrand("brand", "Better Endfield Next",
                Text.of("终末地登录场景模型与角色配音控制器"),
                Text.of("版本 ") + BuildConfig.VERSION_NAME, R.drawable.gilberta));

        String selectedLanguage = UiLanguagePolicy.normalize(
                FrameworkSettings.open(activity).getString(AppLanguage.KEY, "system"));
        int selectedIndex = Math.max(0, Arrays.asList(LANGUAGE_VALUES).indexOf(selectedLanguage));
        rows.add(new BemCaption("language_caption", "语言 / Language"));
        rows.add(new BemChoice("language", Text.of("界面语言"), LANGUAGE_LABELS[selectedIndex],
                () -> new AlertDialog.Builder(activity)
                        .setTitle("语言 / Language")
                        .setSingleChoiceItems(LANGUAGE_LABELS, selectedIndex, (dialog, which) -> {
                            dialog.dismiss();
                            if (LANGUAGE_VALUES[which].equals(selectedLanguage)) return;
                            AppLanguage.select(activity, LANGUAGE_VALUES[which]);
                            activity.recreate();
                        })
                        .setNegativeButton(Text.of("取消"), null)
                        .show()));

        rows.add(new BemCaption("appearance_caption", Text.of("外观")));
        rows.add(new BemChoice("personalization", activity.getString(R.string.personalization),
                activity.getString(AppTheme.skin(activity).label),
                () -> activity.startActivity(new Intent(activity, PersonalizationActivity.class))));

        android.content.SharedPreferences prefs = FrameworkSettings.open(activity);
        rows.add(new BemCaption("updates_caption", Text.of("软件更新")));
        rows.add(new BemToggle("auto_check", Text.of("启动时自动检查更新"),
                prefs.getBoolean(ModuleSettings.AUTO_CHECK_UPDATES, true), true,
                checked -> {
                    prefs.edit().putBoolean(ModuleSettings.AUTO_CHECK_UPDATES, checked).apply();
                    render();
                }));
        rows.add(new BemActions("update_actions", Arrays.asList(
                new BemActionItem(checking ? Text.of("正在检查…") : Text.of("检查更新"), false,
                        this::checkUpdates),
                new BemActionItem(Text.of("下载页"), false, () -> open(releaseUrl)))));
        if (!updateResult.isEmpty()) rows.add(new BemText("update_result", updateResult));

        rows.add(new BemCaption("resource_caption", Text.of("资源更新")));
        rows.add(new BemText("resource_text",
                Text.of("基础资源包提供登录场景模型和语音规则，更新后需重启应用及游戏生效。")));
        rows.add(new BemActions("resource_pack_actions", Arrays.asList(
                new BemActionItem(Text.of("导入基础资源"), true,
                        () -> activity.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                                .setType("application/zip")
                                .addCategory(Intent.CATEGORY_OPENABLE), IMPORT_RESOURCE_PACK)),
                new BemActionItem(Text.of("更新基础资源"), false, () -> updateResources(false)),
                new BemActionItem(Text.of("恢复自动更新"), false, () -> updateResources(true)))));
        // Cancelling is only meaningful while a download is running.
        if (resourceBusy) rows.add(new BemAction("update_cancel", Text.of("取消下载"), false,
                () -> DistributionUpdater.cancelled.set(true)));
        if (!resourceStatus.isEmpty()) rows.add(new BemText("resource_status", resourceStatus));

        rows.add(new BemCaption("diagnostics_caption", Text.of("日志与诊断")));
        rows.add(new BemChoice("log_level", Text.of("全局日志级别"), levelName(AppLog.settings().level),
                () -> showLogLevel(null)));
        rows.add(new BemChoice("module_log_levels", Text.of("模块日志级别"), Text.of("高级设置"),
                this::showModuleLevels));
        rows.add(new BemText("diagnostics_text",
                Text.of("导出模块与游戏运行日志，用于反馈问题。读取游戏侧日志需要授予 root 权限。")));
        rows.add(new BemActions("diagnostics_actions", Arrays.asList(
                new BemActionItem(exportRunning ? Text.of("正在导出…") : Text.of("导出日志"), false,
                        this::exportDiagnostics),
                new BemActionItem(Text.of("清空日志"), false, this::confirmClear))));
        if (!exportResult.isEmpty()) rows.add(new BemText("export_result", exportResult));

        rows.add(new BemCaption("project_caption", Text.of("项目")));
        rows.add(new BemActions("project_actions", Arrays.asList(
                new BemActionItem(Text.of("GitHub 仓库"), false, () -> open(REPOSITORY)),
                new BemActionItem(Text.of("全部版本"), false, () -> open(RELEASES)),
                new BemActionItem(Text.of("开源许可"), false,
                        () -> open(REPOSITORY + "/blob/main/LICENSE")))));

        rows.add(new BemCaption("author_caption", Text.of("作者与交流")));
        rows.add(new BemActions("author_actions", Arrays.asList(
                new BemActionItem(Text.of("B站主页"), false,
                        () -> open("https://space.bilibili.com/441133155")),
                new BemActionItem(Text.of("小黑盒主页"), false,
                        () -> open("https://www.xiaoheihe.cn/app/user/profile/38080236")))));
        rows.add(new BemText("qq", Text.of("QQ群  ") + QQ_GROUP));
        rows.add(new BemActions("contact_actions", Arrays.asList(
                new BemActionItem(Text.of("复制 QQ 群"), false, () -> {
                    ClipboardManager clipboard =
                            (ClipboardManager) activity.getSystemService(Activity.CLIPBOARD_SERVICE);
                    if (clipboard != null) {
                        clipboard.setPrimaryClip(ClipData.newPlainText(Text.of("QQ群"), QQ_GROUP));
                    }
                }),
                new BemActionItem(Text.of("Discord 社区"), false, () -> open(DISCORD_COMMUNITY)))));

        rows.add(new BemCaption("disclaimer_caption", Text.of("风险与免责声明")));
        rows.add(new BemText("disclaimer_text",
                Text.of("本项目为非官方实验工具，与鹰角网络、峘形山工作室及 GRYPHLINE 无关。注入和运行时修改可能造成游戏崩溃、版本不兼容或账号风险。")));
        rows.add(new BemActions("disclaimer_actions", Collections.singletonList(
                new BemActionItem(Text.of("查看完整说明"), false,
                        () -> new AlertDialog.Builder(activity)
                                .setTitle(Text.of("风险与免责声明")).setMessage(disclaimer())
                                .setPositiveButton(Text.of("关闭"), null).show()))));

        state.submit(rows);
    }

    private void open(String url) {
        try { activity.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url))); }
        catch (RuntimeException unavailable) {
            Toast.makeText(activity, Text.of("无法打开链接"), Toast.LENGTH_SHORT).show();
        }
    }

    private void checkUpdates() {
        if (closed || checking) return;
        checking = true;
        updateResult = "";
        render();
        worker.execute(() -> {
            String message, link = RELEASES;
            try {
                AppUpdateChecker.Result result = AppUpdateChecker.check();
                message = result.message;
                link = result.releaseUrl;
            } catch (Exception failure) {
                message = Text.of("检查更新失败 · ") + failure.getMessage();
            }
            final String result = message, target = link;
            main.post(() -> {
                if (closed || activity.isDestroyed()) return;
                releaseUrl = target;
                updateResult = result;
                checking = false;
                render();
            });
        });
    }

    private static String levelName(int level) {
        return switch (level) {
            case LogSettings.OFF -> Text.of("关闭");
            case LogSettings.ERROR -> Text.of("错误 · Error");
            case LogSettings.WARN -> Text.of("警告 · Warn");
            case LogSettings.INFO -> Text.of("信息 · Info");
            case LogSettings.DEBUG -> Text.of("调试 · Debug");
            case LogSettings.TRACE -> Text.of("追踪 · Trace");
            default -> Text.of("跟随全局");
        };
    }

    private static String moduleName(String module) {
        return switch (module) {
            case "manager" -> Text.of("管理器");
            case "host" -> Text.of("游戏内宿主");
            case "hooks" -> "Hook";
            case "model" -> Text.of("开屏");
            case "custom_model" -> Text.of("第三方模型");
            case "voice" -> Text.of("配音语言");
            case "camera" -> Text.of("相机与 MMD");
            case "media_screen" -> Text.of("会客室媒体屏");
            case "ui" -> Text.of("界面增强");
            case "actions" -> Text.of("持续冲刺");
            case "weapon_appearance" -> Text.of("管理员外观");
            case "display" -> Text.of("显示增强");
            default -> module;
        };
    }

    void showLogLevel(String module) {
        LogSettings settings = AppLog.settings();
        int offset = module == null ? 0 : 1;
        int selected = module == null ? settings.level : settings.modules.getOrDefault(module, -1);
        String[] items = new String[LogSettings.LEVELS.length + offset];
        for (int i = 0; i < items.length; i++) items[i] = levelName(i - offset);
        new AlertDialog.Builder(activity)
                .setTitle(module == null ? Text.of("全局日志级别") : moduleName(module))
                .setSingleChoiceItems(items, selected + offset, (dialog, which) -> {
                    dialog.dismiss();
                    saveLogging(AppLog.settings().change(module, which - offset), false);
                }).setNegativeButton(Text.of("取消"), null).show();
    }

    private void showModuleLevels() {
        LogSettings settings = AppLog.settings();
        String[] items = new String[LogSettings.MODULES.length];
        for (int i = 0; i < items.length; i++) {
            String id = LogSettings.MODULES[i];
            items[i] = moduleName(id) + "    " + levelName(settings.modules.getOrDefault(id, -1));
        }
        new AlertDialog.Builder(activity).setTitle(Text.of("模块日志级别"))
                .setItems(items, (dialog, which) -> showLogLevel(LogSettings.MODULES[which]))
                .setNegativeButton(Text.of("取消"), null).show();
    }

    private void confirmClear() {
        new AlertDialog.Builder(activity).setTitle(Text.of("清空日志？"))
                .setMessage(Text.of("清空本软件保存的运行日志。未运行的游戏会在下次启动时清理，已导出的文件不受影响。"))
                .setNegativeButton(Text.of("取消"), null)
                .setPositiveButton(Text.of("清空日志"), (dialog, which) -> saveLogging(AppLog.settings().cleared(), true))
                .show();
    }

    private void saveLogging(LogSettings value, boolean clear) {
        if (closed) return;
        String encoded = value.encode();
        if (!FrameworkSettings.commit(FrameworkSettings.open(activity), java.util.Map.of(LogSettings.KEY, encoded))) {
            Toast.makeText(activity, Text.of("设置保存失败"), Toast.LENGTH_SHORT).show();
            return;
        }
        boolean ok = AppLog.configure(encoded);
        if (clear) exportResult = Text.of(ok ? "日志清理请求已保存" : "部分日志暂时无法清空");
        render();
    }

    private void exportDiagnostics() {
        if (closed || exportRunning) return;
        exportRunning = true;
        exportResult = Text.of("如弹出 root 授权，请选择允许");
        render();
        worker.execute(() -> {
            File exported = null;
            String message;
            try {
                exported = DiagnosticsExport.export(activity);
                message = Text.of("已生成日志，选择应用发送");
            } catch (Exception failure) {
                String detail = failure.getMessage();
                message = Text.of("导出失败") + (detail == null ? "" : " · " + detail);
            }
            final File file = exported;
            final String result = message;
            main.post(() -> {
                if (closed || activity.isDestroyed()) return;
                exportRunning = false;
                exportResult = result;
                render();
                if (file != null) shareDiagnostics(file);
            });
        });
    }

    private void updateResources(boolean resume) {
        if (closed || resourceBusy) return;
        resourceBusy = true;
        resourceStatus = Text.of("正在下载并校验资源…");
        render();
        worker.execute(() -> {
            String message;
            try {
                message = Text.of("资源检查完成，重启应用及游戏后生效。") + "\n"
                        + DistributionUpdater.update(activity.getApplicationContext(), resume);
            } catch (Exception failure) {
                String detail = failure.getMessage();
                message = Text.of("资源更新失败：") + (detail == null ? "" : detail);
            }
            final String result = message;
            main.post(() -> {
                if (closed || activity.isDestroyed()) return;
                resourceBusy = false;
                resourceStatus = result;
                render();
            });
        });
    }

    private void shareDiagnostics(File file) {
        try {
            Intent send = new Intent(Intent.ACTION_SEND);
            send.setType("text/plain");
            send.putExtra(Intent.EXTRA_STREAM, DiagnosticsExport.shareUri(file));
            send.putExtra(Intent.EXTRA_SUBJECT, file.getName());
            send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            activity.startActivity(Intent.createChooser(send, Text.of("分享诊断日志")));
        } catch (RuntimeException unavailable) {
            exportResult = Text.of("日志已保存到\n") + file.getAbsolutePath();
            render();
        }
    }

    void close() { closed = true; main.removeCallbacksAndMessages(null); worker.shutdownNow(); }
}
