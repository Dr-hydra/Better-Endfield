package dev.betterendfield.next;

import android.content.Context;
import android.content.SharedPreferences;
import java.util.function.Consumer;
import java.util.function.Supplier;

/** Refresh the model selection and routing flags. Validation and upload policy stay latched at startup. */
final class BemHotSwitchUpdater {
    static volatile boolean running;
    private BemHotSwitchUpdater() {}

    static BemHotSwitchUpdate.Selection selection(SharedPreferences settings) {
        return new BemHotSwitchUpdate.Selection(settings.getString(BemInstaller.INDEX,"[]"),
                settings.getBoolean(BemInstaller.COMPATIBILITY_MODE,false));
    }

    static void start(Context context,Supplier<SharedPreferences> preferences,
            BemInstalledResources.Source source,BemHotSwitchUpdate.Selection initial,
            boolean skipValidation,boolean hotSwitch,boolean fastLoading,boolean cloneSupport,boolean releaseRetiredResources,
            boolean forceApply,Consumer<String> log) {
        if(!hotSwitch) return;
        Thread worker=new Thread(()->{
            BemHotSwitchUpdate transaction=new BemHotSwitchUpdate(initial);
            String lastFailure="";
            while(!Thread.currentThread().isInterrupted()) {
                try {
                    if(RuntimeBootstrap.loaded()) {
                        boolean queued=transaction.update(
                            ()->selection(preferences.get()),
                            selected->BemInstalledResources.prepare(context,selected,source,log,
                                skipValidation,true,fastLoading,false,cloneSupport,releaseRetiredResources,forceApply,
                                BemInstalledResources.probeLevel),
                            configuration->{
                                if(!NativeCommandBridge.updateCustomModelConfig(configuration)) return false;
                                BemInstalledResources.configuration=configuration;
                                return true;
                            });
                        if(queued) log.accept("Experimental BEM selection queued for runtime refresh");
                        lastFailure="";
                    }
                } catch(Exception | LinkageError error) {
                    String failure=error.getClass().getSimpleName()+": "+error.getMessage();
                    if(!failure.equals(lastFailure)) {
                        log.accept("Experimental BEM update failed; previous selection retained: "+failure);
                        lastFailure=failure;
                    }
                }
                try {Thread.sleep(500);} catch(InterruptedException stopped) {
                    Thread.currentThread().interrupt();return;
                }
            }
        },"BetterEndfieldNext-BemHotSwitch");
        worker.setDaemon(true);worker.start();running=true;
    }
}
