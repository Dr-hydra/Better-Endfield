package dev.betterendfield.next;

import android.content.Context;
import android.content.SharedPreferences;
import java.util.function.Consumer;
import java.util.function.Supplier;

/** Experimental selection updates; the validation/experiment modes stay latched at startup. */
final class BemHotSwitchUpdater {
    static volatile boolean running;
    private BemHotSwitchUpdater() {}

    static void start(Context context,Supplier<SharedPreferences> preferences,
            BemInstalledResources.Source source,String initialIndex,BemInstalledResources.Prepared initial,
            boolean skipValidation,boolean hotSwitch,boolean fastLoading,boolean cloneSupport,boolean releaseRetiredResources,
            boolean forceApply,Consumer<String> log) {
        if(!hotSwitch) return;
        Thread worker=new Thread(()->{
            var transaction=new BemHotSwitchUpdate<>(initial.complete()?initialIndex:null,initial);
            String lastFailure="";
            while(!Thread.currentThread().isInterrupted()) {
                int delay=500;
                try {
                    if(RuntimeBootstrap.loaded()) {
                        boolean queued=transaction.update(
                            ()->preferences.get().getString(BemInstaller.INDEX,"[]"),
                            index->BemInstalledResources.prepareSelection(context,index,source,log,
                                skipValidation,true,fastLoading,false,cloneSupport,releaseRetiredResources,forceApply,transaction.queued()),
                            prepared->{
                                if(prepared.configuration().equals(transaction.queued().configuration())) return true;
                                if(!NativeCommandBridge.updateCustomModelConfig(prepared.configuration())) return false;
                                BemInstalledResources.configuration=prepared.configuration();
                                log.accept("Experimental BEM selection queued for runtime refresh");
                                return true;
                            });
                        if(queued && !transaction.queued().complete()) {
                            transaction.retryIncomplete();
                            delay=2000;
                        }
                        lastFailure="";
                    }
                } catch(Exception | LinkageError error) {
                    delay=2000;
                    String failure=error.getClass().getSimpleName()+": "+error.getMessage();
                    if(!failure.equals(lastFailure)) {
                        log.accept("Experimental BEM update failed; previous selection retained: "+failure);
                        lastFailure=failure;
                    }
                }
                try {Thread.sleep(delay);} catch(InterruptedException stopped) {
                    Thread.currentThread().interrupt();return;
                }
            }
        },"BetterEndfieldNext-BemHotSwitch");
        worker.setDaemon(true);worker.start();running=true;
    }
}
