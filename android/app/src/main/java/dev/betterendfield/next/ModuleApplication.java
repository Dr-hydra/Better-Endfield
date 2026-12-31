package dev.betterendfield.next;

import android.app.Application;

public final class ModuleApplication extends Application {
    @Override protected void attachBaseContext(android.content.Context base) {
        super.attachBaseContext(AppLanguage.wrap(base));
    }

    @Override public void onCreate() {
        super.onCreate();
        AndroidLogging.start(this, FrameworkSettings.open(this), false);
        try { GameResourceStore.ensureBundledCore(this); }
        catch (Exception failure) {
            AppLog.e("BetterEndfieldNext.Resources", "Offline core resource installation failed", failure);
        }
        OverlaySettingsDiagnostics.record(this, "owner=start");
        try { ModuleSettings.migrateConfigurations(this); }
        catch (RuntimeException invalid) {
            AppLog.e("BetterEndfieldNext.Settings", "Configuration migration deferred", invalid);
        }
        FrameworkSettings.initialize(this);
    }
}
