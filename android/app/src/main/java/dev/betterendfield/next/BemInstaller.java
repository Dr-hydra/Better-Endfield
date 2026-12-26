package dev.betterendfield.next;

import android.content.Context;
import android.net.Uri;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.UUID;
import java.util.concurrent.Executors;

/** Installation happens in the module app; the injected runtime never encodes textures. */
final class BemInstaller {
    static final String INDEX = "installed_bem_packages";
    static final String SKIP_VALIDATION = "bem_skip_validation";
    static final String FORCE_APPLY = "bem_force_apply";
    static final String HOT_SWITCH = "bem_hot_switch";
    static final String CLONE_SUPPORT = "bem_clone_support";
    static final String RELEASE_RETIRED_RESOURCES = "bem_release_retired_resources";
    static final String FAST_LOADING = "bem_fast_loading";
    static final String KEEP_LOCAL_COPIES = "bem_keep_local_copies";
    /** Idle hint. The page compares against it instead of matching localized status text. */
    static final String IDLE_STATUS = Text.of("导入 BEM 包；不支持的纹理格式会自动转换。");
    static volatile String status = IDLE_STATUS;
    static volatile boolean busy;
    static volatile boolean removing;
    static volatile int progressPercent=-1;
    static volatile long startedAt;
    private static volatile boolean cancelled;
    private static volatile File compositionCancel;
    private static boolean nativeLoaded;
    private static final java.util.concurrent.ExecutorService worker = Executors.newSingleThreadExecutor();
    static final class PreparedPackage {
        final BemImportArchive.Item item;
        final JSONObject report;
        PreparedPackage(BemImportArchive.Item item, JSONObject report) { this.item=item; this.report=report; }
    }
    static final class PendingBundle {
        final Context app;
        final File directory;
        final boolean zip;
        final java.util.List<PreparedPackage> packages=new java.util.ArrayList<>();
        final java.util.List<String> issues=new java.util.ArrayList<>();
        final java.util.Set<String> deselected=new java.util.HashSet<>();
        PendingBundle(Context app,File directory,boolean zip) {this.app=app;this.directory=directory;this.zip=zip;}
    }
    interface Inspector { JSONObject inspect(File file,boolean skipValidation) throws Exception; }
    static volatile PendingBundle pendingBundle;
    static native String convertNative(String input, String output, String rules, boolean astc) throws IOException;
    static native String repairNormalsNative(String input, String output, boolean astc) throws IOException;
    static native String inspectNativeWithOptions(String input, boolean skipValidation) throws IOException;
    static String inspectNative(String input) throws IOException { return inspectNativeWithOptions(input, false); }
    static native void cancelNative();
    static native void extractAssetNative(String source, String destination, long offset,
            long stored, long decoded) throws IOException;
    static void enqueueAssetCheck(Runnable task) { worker.execute(task); }
    static native String metadataNative(String input) throws IOException;
    static native String baselineForRevisionNative(String revision) throws IOException;
    static native String insertBaselineNative(String input, String output, String windows, String android, int hotfix) throws IOException;
    // Called on the native conversion worker, consumed by the management UI.
    static void conversionProgress(String texture,int current,int total,int mip,int mips,float percent) {
        if(!cancelled) {
            progressPercent=Math.max(0,Math.min(100,Math.round(percent)));
            status=Text.of("正在转换第 ")+current+Text.of(" 张纹理 · mip ")+mip+" / "+mips+"\n"+texture;
        }
    }
    static synchronized void loadCodec() { if (!nativeLoaded) { System.loadLibrary("betterendfieldnext_installer"); nativeLoaded=true; } }
    static synchronized void cancel() {
        if(removing || !busy) return;
        cancelled=true; if(nativeLoaded) cancelNative(); status=Text.of("正在取消，保留原安装版本…");
        File signal=compositionCancel;
        if(signal!=null)try(FileOutputStream out=new FileOutputStream(signal)){out.write(1);}catch(IOException ignored){}
        PendingBundle bundle=pendingBundle;
        if(bundle!=null) {
            pendingBundle=null;
            worker.execute(()->{try {deleteOwned(bundle.directory);status=Text.of("已取消 ZIP 导入，原有模型包已保留。");}finally {busy=false;}});
        }
    }
    static void checkpoint() throws IOException { if(cancelled) throw new IOException(Text.of("已取消安装")); }
    static synchronized boolean installComposition(Context context,BemComposeSession session) {
        if(busy)return false;
        Context app=context.getApplicationContext();
        final BemComposeSession snapshot;
        try {
            // The editor can keep changing after submission; publish the reviewed snapshot.
            snapshot=BemComposeSession.create(app);snapshot.write("plan.json",session.read("plan.json"));snapshot.write("choices.json",session.read("choices.json"));
        }catch(Exception error){status=Text.of("操作失败：")+error.getMessage();return false;}
        busy=true;cancelled=false;progressPercent=-1;startedAt=android.os.SystemClock.elapsedRealtime();status=Text.of("正在生成组合…");
        compositionCancel=snapshot.file("cancel");
        worker.execute(()->{
            File stage=null;int installed=0;
            try {
                File root=new File(app.getFilesDir(),"bem-installed");if(!root.isDirectory() && !root.mkdirs())throw new IOException("Cannot create installed directory");
                stage=new File(root,"stage-compose-"+UUID.randomUUID());if(!stage.mkdir())throw new IOException("Cannot create composition stage");
                JSONObject report=snapshot.run("build",new File(stage,"build"),compositionCancel);checkpoint();
                JSONArray outputs=report.getJSONArray("outputs");
                // Inspect every output before the first publication, including companion items.
                java.util.List<PreparedPackage> prepared=new java.util.ArrayList<>();
                for(int i=0;i<outputs.length();i++) {
                    checkpoint();String generation=UUID.randomUUID().toString();
                    BemImportArchive.Item item=new BemImportArchive.Item("composition",new File(stage,generation));if(!item.directory.mkdir())throw new IOException("Cannot stage composition");
                    java.nio.file.Files.move(new File(outputs.getString(i)).toPath(),item.file.toPath());
                    JSONObject entry=new JSONObject(inspectNative(item.file.getAbsolutePath()));
                    entry.put("texture_mode","original").put("generation",generation).put("remote","bem-"+generation+".bem").put("enabled",true);
                    prepared.add(new PreparedPackage(item,entry));
                }
                for(PreparedPackage item:prepared){checkpoint();installPrepared(app,item);installed++;}
                status=Text.of("组合已安装")+" · "+installed;
            }catch(Exception error){status=Text.of("组合安装未完成：")+error.getMessage()+(installed>0?" · "+Text.of("已安装")+installed:"");}
            finally{if(stage!=null)deleteOwned(stage);BemComposeSession.remove(snapshot.directory);compositionCancel=null;busy=false;}
        });return true;
    }
    static synchronized JSONArray index(Context context) {
        try {
            String stored=FrameworkSettings.open(context).getString(INDEX,"[]");
            JSONArray entries=BemOptions.exclusive(new JSONArray(stored));
            File root=new File(context.getFilesDir(),"bem-installed");
            // Legacy entries had implicit enabled/default selections. Repair them on disk
            // before the UI can advertise the normalized state.
            for(int i=0;i<entries.length();++i) {
                JSONObject entry=entries.getJSONObject(i);
                String gen=entry.optString("generation");
                if(!gen.isEmpty()) {
                    File bemFile=new File(new File(root,gen),"installed.bem");
                    if(bemFile.isFile() && bemFile.length()>0 && bemFile.length()!=entry.optLong("bytes",0)) {
                        entry.put("bytes",bemFile.length());
                    }
                }
                if(entry.optInt("bem_minor",0)>=1) {
                    String selection=entry.optString("selected_options",entry.getString("default_options"));
                    try {selection=BemOptions.encode(BemOptions.parse(entry,selection));}
                    catch(Exception stale) {selection=BemOptions.encode(BemOptions.parse(entry,entry.getString("default_options")));}
                    entry.put("selected_options",selection);
                } else {
                    String selection=entry.optString("selected_appearance",entry.getString("default_appearance"));
                    try {BemOptions.appearance(entry,selection);}
                    catch(Exception stale) {selection=BemOptions.appearance(entry,entry.getString("default_appearance"));}
                    entry.put("selected_appearance",selection);
                }
                String parameters=entry.optString("remembered_parameters",entry.optString("selected_parameters",entry.optString("default_parameters","")));
                try {BemParameters.restore(entry,parameters);}
                catch(IOException stale) {BemParameters.restore(entry,entry.optString("default_parameters",""));}
            }
            if(!entries.toString().equals(stored)) commitIndex(context,stored,entries,Text.of("安装索引迁移保存失败"));
            return entries;
        }
        catch (Exception e) { throw new IllegalStateException(Text.of("安装索引损坏"),e); }
    }
    /** Returns false when another operation owns the worker; never drops a request silently. */
    static synchronized boolean start(Context context, Uri uri) {
        return startImport(context, BemImportRequest.requireContentUri(uri));
    }
    static synchronized void convert(Context context, String generation) {
        run(context, null, generation);
    }
    private static synchronized boolean startImport(Context context,Uri uri) {
        if(busy) return false;
        Context app=context.getApplicationContext();
        boolean skipValidation=FrameworkSettings.open(app).getBoolean(SKIP_VALIDATION,false);
        progressPercent=-1;startedAt=android.os.SystemClock.elapsedRealtime();
        busy=true;cancelled=false;status=Text.of("正在读取 BEM 或 ZIP…");
        try {worker.execute(()->{
            File stage=null;boolean awaitingSelection=false;
            try {
                File root=new File(app.getFilesDir(),"bem-installed");
                if(!root.isDirectory() && !root.mkdirs()) throw new IOException(Text.of("无法创建安装目录"));
                stage=new File(root,"stage-"+UUID.randomUUID());
                if(!stage.mkdir()) throw new IOException(Text.of("无法创建临时目录"));
                BemImportArchive.Bundle archive;
                try(InputStream input=app.getContentResolver().openInputStream(uri)) {
                    if(input==null) throw new IOException(Text.of("无法打开包"));
                    archive=BemImportArchive.read(input,stage,BemInstaller::checkpoint,text->status=text);
                }
                if(archive.packages.isEmpty()) throw new IOException(Text.of("ZIP 中没有可导入的 BEM。\n")+String.join("\n",archive.issues));
                loadCodec();checkpoint();
                PendingBundle bundle=prepareImport(app,stage,archive,skipValidation,
                        (file,skip)->new JSONObject(inspectNativeWithOptions(file.getAbsolutePath(),skip)));
                checkpoint();
                if(bundle.packages.isEmpty()) throw new IOException(Text.of("ZIP 中没有通过校验的 BEM。\n")+String.join("\n",bundle.issues));
                if(bundle.zip) {
                    synchronized(BemInstaller.class) {
                        checkpoint();pendingBundle=bundle;awaitingSelection=true;
                        status=Text.of("ZIP 已校验，等待选择要导入的 ")+bundle.packages.size()+Text.of(" 个模型包。");
                    }
                    stage=null; // Ownership passes to confirmation/cancellation, including Activity recreation.
                } else {
                    awaitPublishing();installPrepared(app,bundle.packages.get(0));
                    String mode=bundle.packages.get(0).report.optString("texture_mode","original");
                    status=(mode.equals("original")?Text.of("已原样导入："):Text.of("已转换："))
                            +bundle.packages.get(0).report.getString("name")+Text.of("。重启游戏后生效。");
                }
            } catch(Throwable error) {
                status=Text.of("导入未完成：")+importError(error);
                android.util.Log.e("BetterEndfieldNext.Install",status,error);
            } finally {
                if(stage!=null) deleteOwned(stage);
                if(!awaitingSelection) busy=false;
            }
        });return true;} catch(RuntimeException rejected) {busy=false;status=Text.of("无法启动导入任务，请重试。");throw rejected;}
    }
    static PendingBundle prepareImport(Context app,File stage,BemImportArchive.Bundle archive,
            boolean skipValidation,Inspector inspector) throws Exception {
        PendingBundle bundle=new PendingBundle(app,stage,archive.zip);
        bundle.issues.addAll(archive.issues);JSONArray previous=index(app);
        for(int i=0;i<archive.packages.size();++i) {
            checkpoint();BemImportArchive.Item item=archive.packages.get(i);
            status=Text.of("正在校验 ")+(i+1)+" / "+archive.packages.size()+Text.of("：")+item.name;
            try {
                JSONObject report=inspector.inspect(item.file,skipValidation);
                String generation=UUID.randomUUID().toString();
                report.put("texture_mode","original").put("generation",generation)
                        .put("remote","bem-"+generation+".bem").put("enabled",true);
                report.getString("name");installedIndex(previous,report,null);
                checkpoint();
                try(FileOutputStream output=new FileOutputStream(new File(item.directory,"report.json"))) {
                    output.write(report.toString(2).getBytes(StandardCharsets.UTF_8));output.getFD().sync();
                }
                bundle.packages.add(new PreparedPackage(item,report));
            } catch(Exception error) {
                checkpoint();
                if(!archive.zip) throw error;
                bundle.issues.add(item.name+Text.of("：")+importError(error));deleteOwned(item.directory);
            }
        }
        return bundle;
    }
    static synchronized boolean importSelected(PendingBundle bundle,boolean[] choices) {
        if(bundle==null || pendingBundle!=bundle || choices.length!=bundle.packages.size()) return false;
        boolean[] selected=choices.clone();pendingBundle=null;
        try {worker.execute(()->installBundle(bundle,selected));return true;}
        catch(RuntimeException rejected) {
            pendingBundle=bundle;status=Text.of("无法启动 ZIP 导入，请重试。");throw rejected;
        }
    }
    static synchronized void cancelBundle(PendingBundle bundle) {if(pendingBundle==bundle) cancel();}
    private static void installBundle(PendingBundle bundle,boolean[] choices) {
        int selected=0,installed=0;for(boolean choice:choices) if(choice) selected++;
        java.util.List<String> issues=new java.util.ArrayList<>(bundle.issues);
        boolean stopped=false;
        try {
            if(selected==0) {status=Text.of("未选择模型包，已取消 ZIP 导入。");return;}
            awaitPublishing();int current=0;
            for(int i=0;i<choices.length;++i) {
                if(!choices[i]) continue;
                checkpoint();PreparedPackage item=bundle.packages.get(i);
                status=Text.of("正在导入 ")+(++current)+" / "+selected+Text.of("：")+item.report.optString("name",item.item.name);
                progressPercent=(current-1)*100/selected;
                try {installPrepared(bundle.app,item);installed++;}
                catch(Exception error) {
                    checkpoint();issues.add(item.item.name+Text.of("：")+importError(error));
                }
            }
        } catch(Exception error) {
            stopped=true;
            if(!cancelled) issues.add(importError(error));
        } finally {
            deleteOwned(bundle.directory);progressPercent=-1;
            if(selected>0) {
                status=(stopped?(cancelled?Text.of("已取消 ZIP 导入"):Text.of("ZIP 导入未完成")):Text.of("ZIP 导入完成"))
                        +Text.of("：成功 ")+installed+Text.of(" 个，未导入 ")+(selected-installed)+Text.of(" 个")
                        +(issues.isEmpty()?Text.of("。"):Text.of("，无效或失败项 ")+issues.size()+Text.of(" 个。\n")+String.join("\n",issues))
                        +(installed>0?Text.of("\n重启游戏后生效。"):"");
            }
            busy=false;
        }
    }
    private static void awaitPublishing() throws IOException {
        checkpoint();if(!FrameworkSettings.isConnected()) status=Text.of("正在等待框架服务连接…");
        FrameworkSettings.awaitConnection();checkpoint();
    }
    /** Commit one generation at a time, preserving already imported items on later failures. */
    static void installPrepared(Context app,PreparedPackage item) throws Exception {
        File bemFile=new File(item.item.directory,"installed.bem");
        if(bemFile.isFile()) {
            TextureSupport.Profile gpu=TextureSupport.probe();
            JSONObject formats=item.report.optJSONObject("texture_formats");
            boolean rewrite=needsTextureRewrite(formats,gpu);
            android.util.Log.i("BetterEndfieldNext.Install",
                    "install texture decision: "+gpu.describe()+" formats="+formats+" rewrite="+rewrite);
            if(rewrite) {
                if(containsAstcTexture(formats) && !gpu.astc)
                    throw new IOException(Text.of("此包包含 ASTC 纹理，但当前设备不支持 ASTC"));
                File converted=new File(item.item.directory,"installed.bem.converted");
                status=gpu.astc?Text.of("正在自动转换手机纹理（ASTC）…")
                        :Text.of("正在自动转换手机纹理（RGBA32）…");
                loadCodec();
                try {
                    convertNative(bemFile.getAbsolutePath(),converted.getAbsolutePath(),normalRules(app),gpu.astc);
                    if(!converted.isFile() || converted.length()==0)
                        throw new IOException(Text.of("纹理转换未完成"));
                    java.nio.file.Files.move(converted.toPath(),bemFile.toPath(),
                            java.nio.file.StandardCopyOption.REPLACE_EXISTING);
                } finally {
                    if(converted.exists()) converted.delete();
                }
                item.report.put("texture_mode",gpu.astc?"astc":"rgba32");
                item.report.put("astc_converted",gpu.astc);
                item.report.put("auto_converted",true);
                item.report.put("normal_repaired",true);
                item.report.put("gpu_texture",gpu.describe());
                item.report.put("bytes",bemFile.length());
            } else {
                File repaired=new File(item.item.directory,"installed.bem.repaired");
                try {
                    loadCodec();
                    repairNormalsNative(bemFile.getAbsolutePath(),repaired.getAbsolutePath(),gpu.astc);
                    if(repaired.isFile() && repaired.length()>0) {
                        if(bemFile.delete() && repaired.renameTo(bemFile)) {
                            item.report.put("normal_repaired",true);
                            item.report.put("bytes",bemFile.length());
                        }
                    }
                } catch(Throwable ignored) {
                    if(repaired.exists()) repaired.delete();
                }
                item.report.put("gpu_texture",gpu.describe());
            }
        }
        publishPrepared(app, item.item.directory, item.report, null);
    }

    // Import and texture conversion publish their model and its manager-only assets
    // together. A cancelled replacement must never remove the prior generation.
    private static void publishPrepared(Context app, File stage, JSONObject report, String previousGeneration) throws Exception {
        File root=new File(app.getFilesDir(),"bem-installed");
        String generation=report.getString("generation");
        File installed=new File(root,generation);boolean moved=false,committed=false;
        try {
            checkpoint();
            JSONArray before = index(app);
            installedIndex(before, report, previousGeneration);
            BemPackageAssets.extract(new File(stage, "installed.bem"), stage, report, BemInstaller::checkpoint);
            BemPackageAssets.inheritCover(app, before, report, previousGeneration, stage);
            writeReport(stage, report);
            checkpoint();
            if(!stage.renameTo(installed)) throw new IOException(Text.of("安装结果发布失败"));
            moved=true;checkpoint();
            FrameworkSettings.publishBem(new File(installed,"installed.bem"),report.getString("remote"));
            checkpoint();
            synchronized(BemInstaller.class) {
                checkpoint();JSONArray previous=index(app),next=installedIndex(previous,report,previousGeneration);
                commitIndex(app,previous.toString(),next,Text.of("安装索引保存失败"));committed=true;
            }
            if(!FrameworkSettings.open(app).getBoolean(KEEP_LOCAL_COPIES,true)) new File(installed,"installed.bem").delete();
        } finally {
            if(moved && !committed) {
                // If a failed rollback left a durable reference, keep its payload for recovery.
                boolean referenced=true;
                try {referenced=referencedGenerations(app).contains(generation);} catch(Exception ignored) {}
                if(!referenced) {FrameworkSettings.removeBem(report.getString("remote"));deleteOwned(installed);}
            }
        }
    }
    private static String importError(Throwable error) {
        if(error instanceof SecurityException) return Text.of("读取授权已失效，请重新选择文件或从文件管理器打开。");
        String message=error.getMessage();return message==null || message.isEmpty()?error.getClass().getSimpleName():message;
    }
    private static void writeReport(File directory, JSONObject report) {
        try(FileOutputStream out=new FileOutputStream(new File(directory,"report.json"))) {
            out.write(report.toString(2).getBytes(StandardCharsets.UTF_8));
            out.getFD().sync();
        } catch(Throwable ignored) {}
    }
    private static String normalRules(Context app) {
        try(InputStream in=GameResourceStore.openCore(app,"model/android-normal-rules.json");
            ByteArrayOutputStream bytes=new ByteArrayOutputStream()) {
            byte[] buffer=new byte[8192];int count;
            while((count=in.read(buffer))!=-1) bytes.write(buffer,0,count);
            return new String(bytes.toByteArray(),StandardCharsets.UTF_8);
        } catch(Throwable ignored) { return "{}"; }
    }
    /** A package keeps its textures only when every format in it is supported. */
    private static boolean needsTextureRewrite(JSONObject formats, TextureSupport.Profile gpu) {
        if(formats==null) return false; // The native importer always reports it; absence keeps the old path.
        java.util.Iterator<String> keys=formats.keys();
        while(keys.hasNext()) {
            try {
                if(!gpu.supports(Integer.parseInt(keys.next()))) return true;
            } catch(NumberFormatException ignored) {}
        }
        return false;
    }
    private static boolean containsAstcTexture(JSONObject formats) {
        if(formats==null) return false;
        java.util.Iterator<String> keys=formats.keys();
        while(keys.hasNext()) {
            try {
                int format=Integer.parseInt(keys.next());
                if(format>=TextureSupport.ASTC_4X4 && format<=TextureSupport.ASTC_6X6) return true;
            } catch(NumberFormatException ignored) {}
        }
        return false;
    }
    private static synchronized boolean run(Context context, Uri uri, String previousGeneration) {
        if(busy) return false;
        boolean converting=previousGeneration!=null;
        progressPercent=-1;startedAt=android.os.SystemClock.elapsedRealtime();
        busy=true; cancelled=false; status=converting?Text.of("正在准备纹理转换…"):Text.of("正在读取并校验包…");
        Context app=context.getApplicationContext();
        boolean skipValidation=FrameworkSettings.open(app).getBoolean(SKIP_VALIDATION,false);
        try {
        worker.execute(() -> {
            File stage=null;
            boolean autoConvert=false;
            try {
                File root=new File(app.getFilesDir(),"bem-installed");
                if(!root.isDirectory() && !root.mkdirs()) throw new IOException(Text.of("无法创建安装目录"));
                // Every transaction gets its own directory. A process death cannot replace the active generation.
                stage=new File(root,"stage-"+UUID.randomUUID());
                if(!stage.mkdir()) throw new IOException(Text.of("无法创建临时目录"));
                File output=new File(stage,"installed.bem");
                File source=converting?new File(stage,"source.bem"):output;
                JSONObject previousEntry=null;
                if(converting) {
                    if(!previousGeneration.matches("[a-f0-9-]{36}")) throw new IOException(Text.of("无效的模型包版本"));
                    previousEntry=findEntry(index(app),previousGeneration);
                    if(previousEntry==null) throw new IOException(Text.of("模型包已被替换，请刷新后重试"));
                }
                File localSource=converting?new File(new File(root,previousGeneration),"installed.bem"):null;
                if(converting && !localSource.isFile()) {
                    if(!FrameworkSettings.isConnected()) status=Text.of("正在等待框架服务连接…");
                    FrameworkSettings.awaitConnection();
                    status=Text.of("正在准备纹理转换…");
                }
                try(InputStream in=converting
                        ?(localSource.isFile()?new FileInputStream(localSource):FrameworkSettings.openBem("bem-"+previousGeneration+".bem"))
                        :app.getContentResolver().openInputStream(uri); FileOutputStream out=new FileOutputStream(source)) {
                    if(in==null) throw new IOException(Text.of("无法打开包"));
                    if(converting) copy(in,out,BemImportStream.MAX_BYTES);
                    else BemImportStream.copy(in,out,BemImportStream.MAX_BYTES,BemInstaller::checkpoint);
                    out.getFD().sync();
                }
                loadCodec();checkpoint();
                JSONObject result;
                TextureSupport.Profile gpu;
                if(converting) {
                    gpu=TextureSupport.probe();
                    boolean astc=gpu.astc;
                    status=astc?Text.of("正在转换 ASTC 纹理；大包可能需要数分钟…"):Text.of("设备未报告 ASTC，正在生成 RGBA32 资源…");
                    result=new JSONObject(convertNative(source.getAbsolutePath(),output.getAbsolutePath(),
                            normalRules(app),astc));
                    result.put("texture_mode",astc?"astc":"rgba32");
                    source.delete();
                } else {
                    result=new JSONObject(inspectNativeWithOptions(source.getAbsolutePath(),skipValidation));
                    gpu=TextureSupport.probe();
                    JSONObject formats=result.optJSONObject("texture_formats");
                    boolean rewrite=needsTextureRewrite(formats,gpu);
                    android.util.Log.i("BetterEndfieldNext.Install",
                            "texture decision: "+gpu.describe()+" formats="+formats+" rewrite="+rewrite);
                    if(rewrite) {
                        if(containsAstcTexture(formats) && !gpu.astc)
                            throw new IOException(Text.of("此包包含 ASTC 纹理，但当前设备不支持 ASTC"));
                        autoConvert=true;
                        status=gpu.astc?Text.of("正在自动转换手机纹理（ASTC）…")
                                :Text.of("正在自动转换手机纹理（RGBA32）…");
                        File original=new File(stage,"source.bem");
                        if(!output.renameTo(original)) throw new IOException(Text.of("无法准备纹理转换"));
                        JSONObject inspected=result;
                        result=new JSONObject(convertNative(original.getAbsolutePath(),output.getAbsolutePath(),
                                normalRules(app),gpu.astc));
                        result.put("texture_mode",gpu.astc?"astc":"rgba32");
                        result.put("auto_converted",true);
                        if(inspected.optJSONObject("texture_formats")!=null)
                            result.put("texture_formats",inspected.optJSONObject("texture_formats"));
                        original.delete();
                    } else {
                        result.put("texture_mode","original");
                    }
                }
                result.put("gpu_texture",gpu.describe());
                String generation=UUID.randomUUID().toString();
                result.put("generation",generation).put("remote","bem-"+generation+".bem").put("enabled",true);
                progressPercent=-1;
                awaitPublishing();
                status=Text.of("正在发布给游戏…");
                publishPrepared(app,stage,result,previousGeneration);
                stage=null;
                if(converting) discardGeneration(root,previousGeneration);
                status=((converting||autoConvert)?Text.of("已转换："):Text.of("已原样导入："))+result.getString("name")+Text.of("。重启游戏后生效。");
            } catch(Throwable error) {
                String reason=error instanceof SecurityException
                        ?Text.of("没有读取权限或临时授权已失效，请从文件管理器重新打开，或使用应用内文件选择器。")
                        :error.getMessage();
                if(reason==null || reason.isEmpty()) reason=error.getClass().getSimpleName();
                if(reason!=null && reason.contains("Normal slot has no verified source encoding"))
                    reason=Text.of("此包缺少已确认的法线贴图编码信息，暂时无法转换；可继续使用原包。");
                status=(converting?Text.of("转换未完成，原包和启用状态已保留：")
                        :autoConvert?Text.of("自动转换未完成，包未导入："):Text.of("导入未完成："))+reason;
                android.util.Log.e("BetterEndfieldNext.Install",status,error);
            }
            finally {if(stage!=null) deleteOwned(stage);busy=false;}
        });
        return true;
        } catch(RuntimeException rejected) {
            busy=false;
            status=Text.of("无法启动导入任务，请重试。");
            throw rejected;
        }
    }
    private static JSONObject findEntry(JSONArray entries,String generation) throws Exception {
        for(int i=0;i<entries.length();++i) {
            JSONObject entry=entries.getJSONObject(i);
            if(generation.equals(entry.getString("generation"))) return entry;
        }
        return null;
    }
    /** Preserve immutable package identities; conversion replaces only its target. */
    static JSONArray installedIndex(JSONArray previous,JSONObject report,String previousGeneration) throws Exception {
        JSONArray entries=BemOptions.exclusive(previous),next=new JSONArray();
        JSONObject result=new JSONObject(report.toString());
        JSONObject latest=previousGeneration==null?null:findEntry(entries,previousGeneration);
        // Keep library state attached to the same install across a texture conversion.
        // Separate installs may intentionally share a package_id.
        result.put("library_id", latest == null ? result.getString("generation")
                : latest.optString("library_id", previousGeneration));
        if(previousGeneration!=null && latest==null) throw new IOException(Text.of("模型包已被替换，原配置保持不变"));
        String target=BemOptions.targetKey(result);BemOptions.resourceKeys(result);BemOptions.requireAndroid(result);
        for(int i=0;i<entries.length();++i) {
            JSONObject existing=entries.getJSONObject(i);
            if(result.has("package_id") && existing.has("package_id") && result.getString("package_id").equals(existing.getString("package_id")) && !target.equals(BemOptions.targetKey(existing)))
                throw new IOException(Text.of("同一个包 ID 不能更新为另一目标"));
        }
        if(latest!=null && !target.equals(BemOptions.targetKey(latest))) throw new IOException(Text.of("转换结果的目标不匹配"));
        if(latest!=null && !BemOptions.resourceKeys(result).equals(BemOptions.resourceKeys(latest)) && latest.has("resource_keys"))
            throw new IOException(Text.of("转换结果的资源目标不匹配"));
        if(findEntry(entries,result.getString("generation"))!=null) throw new IOException(Text.of("模型包版本重复"));
        result.put("enabled",latest==null || latest.optBoolean("enabled",true));
        if(result.optInt("bem_minor",0)>=1) {
            String saved=latest==null?result.getString("default_options"):latest.optString("selected_options",result.getString("default_options"));
            // Conversion may not silently discard a user's saved choice.
            result.put("selected_options",BemOptions.encode(BemOptions.parse(result,saved)));
        } else {
            String saved=latest==null?result.getString("default_appearance"):latest.optString("selected_appearance",latest.getString("default_appearance"));
            result.put("selected_appearance",BemOptions.appearance(result,saved));
        }
        JSONObject parameterSource=latest;
        if(parameterSource==null) for(int i=entries.length()-1;i>=0;--i) {
            JSONObject candidate=entries.getJSONObject(i);
            if(target.equals(BemOptions.targetKey(candidate)) && result.getString("package_id").equals(candidate.getString("package_id"))) {
                parameterSource=candidate;break;
            }
        }
        String savedParameters=parameterSource==null?result.optString("default_parameters",""):
                parameterSource.optString("remembered_parameters",parameterSource.optString("selected_parameters",result.optString("default_parameters","")));
        BemParameters.restore(result,savedParameters);
        for(int i=0;i<entries.length();++i) {
            JSONObject old=entries.getJSONObject(i);
            if(previousGeneration!=null && previousGeneration.equals(old.getString("generation"))) continue;
            if(result.getBoolean("enabled") && BemOptions.conflicts(result,old)) old.put("enabled",false);
            next.put(old);
        }
        next.put(result);
        return next;
    }
    private static void commitIndex(Context app,String previous,JSONArray next,String message) throws IOException {
        android.content.SharedPreferences prefs=FrameworkSettings.open(app);
        String value=next.toString();
        // SharedPreferences listeners can run before commit() reports disk failure.
        // Keep a verified durable snapshot first, so the framework listener never
        // publishes an index that exists only in an optimistic in-memory map.
        durableIndex(app,value);
        boolean committed=prefs.edit().putString(INDEX,value).commit();
        if(!committed || !value.equals(prefs.getString(INDEX,"[]"))) {
            // Android commit() may update the in-memory map even when disk I/O fails.
            // Never let the next UI refresh mistake that map for a saved change.
            try {durableIndex(app,previous);}
            finally {prefs.edit().putString(INDEX,previous).commit();}
            throw new IOException(committed?Text.of("安装索引校验失败"):message);
        }
    }
    private static void durableIndex(Context app,String value) throws IOException {
        android.util.AtomicFile file=new android.util.AtomicFile(new File(app.getFilesDir(),"bem-index.json"));
        FileOutputStream stream=null;
        try {
            stream=file.startWrite();
            stream.write(value.getBytes(StandardCharsets.UTF_8));stream.getFD().sync();
            file.finishWrite(stream);stream=null;
            if(!value.equals(new String(file.readFully(),StandardCharsets.UTF_8))) throw new IOException(Text.of("安装索引磁盘校验失败"));
        } catch(IOException error) {if(stream!=null) file.failWrite(stream);throw error;}
    }
    static synchronized void remove(Context context,String generation) throws Exception {
        if(busy) throw new IOException(Text.of("请等待当前操作完成，或取消后再移除"));
        if(!generation.matches("[a-f0-9-]{36}")) throw new IOException(Text.of("无效的模型包版本"));
        Context app=context.getApplicationContext();
        JSONArray previous=index(app),next=new JSONArray();
        JSONObject removed=findEntry(previous,generation);
        if(removed==null) throw new IOException(Text.of("模型包已被移除或更新，请刷新后重试"));
        for(int i=0;i<previous.length();++i) {
            JSONObject entry=previous.getJSONObject(i);
            if(!generation.equals(entry.getString("generation"))) next.put(entry);
        }
        // Stop advertising the package before touching its immutable files.
        commitIndex(app,previous.toString(),next,Text.of("移除配置保存失败"));
        busy=true;removing=true;cancelled=false;progressPercent=-1;startedAt=android.os.SystemClock.elapsedRealtime();
        status=Text.of("已从列表移除，正在清理安装文件…");
        try {worker.execute(()->{
            boolean complete=true;
            try {
                complete=discardGeneration(new File(app.getFilesDir(),"bem-installed"),generation);
                status=Text.of("已移除：")+removed.getString("name")+Text.of("。其他包已保留，重启游戏后生效。")
                        +(complete?"":Text.of("部分残留文件未能清理，但该包已停用。"));
            } catch(Exception error) {status=Text.of("模型包已移除；部分文件清理失败：")+error.getMessage();}
            finally {removing=false;busy=false;}
        });} catch(RuntimeException rejected) {removing=false;busy=false;throw rejected;}
    }
    private static boolean discardGeneration(File installed,String generation) throws IOException {
        File root=installed.getCanonicalFile(),version=new File(root,generation);
        if(!generation.matches("[a-f0-9-]{36}") || !version.getCanonicalFile().getParentFile().equals(root))
            throw new IOException(Text.of("无效的安装目录"));
        boolean complete=FrameworkSettings.removeBem("bem-"+generation+".bem");
        deleteOwned(version);
        return complete && !version.exists();
    }
    private static java.util.Set<String> referencedGenerations(Context app) throws Exception {
        java.util.Set<String> keep=new java.util.HashSet<>();
        JSONArray entries=index(app);
        for(int i=0;i<entries.length();++i) keep.add(entries.getJSONObject(i).getString("generation"));
        // The durable mirror is consulted too; a generation either copy references is never discarded.
        File durable=new File(app.getFilesDir(),"bem-index.json");
        if(durable.isFile()) {
            JSONArray saved=new JSONArray(new String(new android.util.AtomicFile(durable).readFully(),StandardCharsets.UTF_8));
            for(int i=0;i<saved.length();++i) keep.add(saved.getJSONObject(i).getString("generation"));
        }
        return keep;
    }
    private static long sizeOf(File file) {
        File[] children=file.listFiles();if(children==null) return file.length();
        long total=0;for(File child:children) total+=sizeOf(child);return total;
    }
    private static String megabytes(long bytes) {return String.format(java.util.Locale.ROOT,"%.1f MB",bytes/1048576.0);}
    /** Removes data no installed package references: superseded generations, shared copies and interrupted stages. */
    static synchronized boolean cleanUnused(Context context) {
        if(busy) return false;
        Context app=context.getApplicationContext();
        busy=true;cancelled=false;progressPercent=-1;startedAt=android.os.SystemClock.elapsedRealtime();
        status=Text.of("正在清理未使用数据…");
        try {worker.execute(()->{
            try {
                FrameworkSettings.awaitConnection();
                java.util.Set<String> keep=referencedGenerations(app);
                long freed=0;
                File root=new File(app.getFilesDir(),"bem-installed");
                File[] children=root.listFiles();
                if(children!=null) for(File child:children) {
                    String name=child.getName();
                    if(name.startsWith("stage-") || name.matches("[a-f0-9-]{36}") && !keep.contains(name)) {
                        freed+=sizeOf(child);deleteOwned(child);
                    }
                }
                for(String remote:FrameworkSettings.listBem()) {
                    if(keep.contains(remote.substring(4,remote.length()-4))) continue;
                    long size=FrameworkSettings.bemSize(remote);
                    if(FrameworkSettings.removeBem(remote)) freed+=Math.max(0,size);
                }
                status=Text.of("已清理 ")+megabytes(freed)+Text.of("。游戏目录中未启用的模型会在下次启动游戏时清理。");
            } catch(Exception error) {status=Text.of("清理未完成：")+error.getMessage();}
            finally {busy=false;}
        });} catch(RuntimeException rejected) {busy=false;status=Text.of("无法启动清理任务，请重试。");throw rejected;}
        return true;
    }
    /** Local copies are optional; the framework copy remains the source the game and conversion read. */
    static synchronized boolean applyLocalCopies(Context context,boolean keepLocal) {
        if(busy) return false;
        Context app=context.getApplicationContext();
        busy=true;cancelled=false;progressPercent=-1;startedAt=android.os.SystemClock.elapsedRealtime();
        status=keepLocal?Text.of("正在恢复本地副本…"):Text.of("正在移除本地副本…");
        try {worker.execute(()->{
            try {
                FrameworkSettings.awaitConnection();
                File root=new File(app.getFilesDir(),"bem-installed");
                JSONArray entries=index(app);
                java.util.List<String> shared=java.util.Arrays.asList(FrameworkSettings.listBem());
                long changed=0;StringBuilder missing=new StringBuilder();
                for(int i=0;i<entries.length();++i) {
                    checkpoint();
                    JSONObject entry=entries.getJSONObject(i);
                    String generation=entry.getString("generation"),remote="bem-"+generation+".bem";
                    long bytes=entry.getLong("bytes");
                    File local=new File(new File(root,generation),"installed.bem");
                    boolean published=shared.contains(remote) && FrameworkSettings.bemSize(remote)==bytes;
                    if(keepLocal) {
                        if(local.isFile() && local.length()==bytes) continue;
                        if(!published) {missing.append(missing.length()>0?Text.of("、"):"").append(entry.getString("name"));continue;}
                        File folder=local.getParentFile(),temp=new File(folder,"installed.tmp");
                        if(!folder.isDirectory() && !folder.mkdirs()) throw new IOException(Text.of("无法创建安装目录"));
                        try(InputStream in=FrameworkSettings.openBem(remote);FileOutputStream out=new FileOutputStream(temp)) {
                            copy(in,out,bytes);out.getFD().sync();
                        }
                        if(temp.length()!=bytes || !temp.renameTo(local)) {temp.delete();throw new IOException(Text.of("本地副本写入失败"));}
                        changed+=bytes;
                    } else if(local.isFile()) {
                        // Never drop the last copy of a package.
                        if(!published) {missing.append(missing.length()>0?Text.of("、"):"").append(entry.getString("name"));continue;}
                        if(local.delete()) changed+=bytes;
                    }
                }
                status=(keepLocal?Text.of("已恢复本地副本 "):Text.of("已移除本地副本 "))+megabytes(changed)+Text.of("。")
                        +(missing.length()==0?"":(keepLocal?Text.of("框架中缺少文件，需重新导入："):Text.of("框架中缺少文件，已保留本地副本："))+missing);
            } catch(Exception error) {status=(keepLocal?Text.of("恢复本地副本未完成："):Text.of("移除本地副本未完成："))+error.getMessage();}
            finally {busy=false;}
        });} catch(RuntimeException rejected) {busy=false;status=Text.of("无法启动任务，请重试。");throw rejected;}
        return true;
    }
    static void copy(InputStream in,OutputStream out,long limit) throws IOException {
        byte[] buffer=new byte[65536];long size=0;int count;
        while((count=in.read(buffer))!=-1) {checkpoint();size+=count;if(size>limit) throw new IOException(Text.of("文件超过大小限制"));out.write(buffer,0,count);}
    }
    static void deleteOwned(File file) {
        File[] children = java.nio.file.Files.isSymbolicLink(file.toPath()) ? null : file.listFiles();
        if (children != null) for (File child : children) deleteOwned(child);
        file.delete();
    }
    static synchronized void select(Context app,String generation,String appearance,boolean enabled) throws Exception {
        saveAll(app,new JSONArray().put(new JSONObject().put("generation",generation).put("appearance",appearance).put("enabled",enabled)));
    }
    static synchronized boolean convertToAstc(Context context, String generation) {
        if(busy) return false;
        Context app = context.getApplicationContext();
        progressPercent = -1; startedAt = android.os.SystemClock.elapsedRealtime();
        busy = true; cancelled = false; status = Text.of("正在准备转换为 ASTC 格式…");
        worker.execute(() -> {
            File root = new File(app.getFilesDir(), "bem-installed");
            File folder = new File(root, generation);
            File bemFile = new File(folder, "installed.bem");
            File tempRepaired = new File(folder, "installed.bem.tmp");
            try {
                checkpoint();
                loadCodec();
                String rules = normalRules(app);
                TextureSupport.Profile gpu = TextureSupport.probe();
                boolean astc = gpu.astc;

                status = astc ? Text.of("正在转换为 ASTC 格式并流压缩…")
                        : Text.of("设备不支持 ASTC，正在转换为 RGBA32…");
                convertNative(bemFile.getAbsolutePath(), tempRepaired.getAbsolutePath(), rules, astc);
                if(tempRepaired.isFile() && tempRepaired.length() > 0) {
                    if(bemFile.delete() && tempRepaired.renameTo(bemFile)) {
                        File reportFile = new File(folder, "report.json");
                        JSONObject reportJson = reportFile.isFile()
                            ? new JSONObject(new String(java.nio.file.Files.readAllBytes(reportFile.toPath()), StandardCharsets.UTF_8))
                            : new JSONObject();
                        reportJson.put("astc_converted", astc);
                        reportJson.put("texture_mode", astc ? "astc" : "rgba32");
                        reportJson.put("normal_repaired", true);
                        reportJson.put("bytes", bemFile.length());
                        try(FileOutputStream out = new FileOutputStream(reportFile)) {
                            out.write(reportJson.toString(2).getBytes(StandardCharsets.UTF_8));
                            out.getFD().sync();
                        } catch(Throwable ignored) {}

                        JSONArray list = index(app);
                        String modelName = generation;
                        String remote = "bem-" + generation + ".bem";
                        for(int i = 0; i < list.length(); ++i) {
                            JSONObject item = list.getJSONObject(i);
                            if(generation.equals(item.optString("generation"))) {
                                modelName = item.optString("name", modelName);
                                remote = item.optString("remote", remote);
                                item.put("astc_converted", astc);
                                item.put("texture_mode", astc ? "astc" : "rgba32");
                                item.put("normal_repaired", true);
                                item.put("bytes", bemFile.length());
                                break;
                            }
                        }
                        commitIndex(app, list.toString(), list, Text.of("保存 ASTC 转换索引失败"));
                        FrameworkSettings.publishBem(bemFile, remote);
                        status = Text.of("「") + modelName
                                + (astc ? Text.of("」已成功转换为 ASTC 格式。重启游戏后生效。")
                                        : Text.of("」已成功转换为 RGBA32 格式。重启游戏后生效。"));
                    } else {
                        throw new IOException(Text.of("无法替换转换后的模型包"));
                    }
                }
            } catch(Throwable error) {
                if(tempRepaired.exists()) tempRepaired.delete();
                status = Text.of("纹理转换未完成：") + importError(error);
            } finally {
                busy = false; progressPercent = -1;
            }
        });
        return true;
    }

    // Section 15 backfill. Only a package whose own revision names a declared
    // batch is touched; an unknown revision stays unknown instead of being
    // guessed, because the value selects a version-based repair later.
    static synchronized boolean backfillAllBaselines(Context context) {
        if(busy) return false;
        Context app=context.getApplicationContext();
        progressPercent=-1;startedAt=android.os.SystemClock.elapsedRealtime();
        busy=true;cancelled=false;status=Text.of("正在扫描已安装模型包…");
        worker.execute(()->{
            int total=0,written=0,skipped=0,unmatched=0,failed=0;
            try {
                File root=new File(app.getFilesDir(),"bem-installed");
                JSONArray list=index(app);total=list.length();
                loadCodec();
                for(int i=0;i<list.length();++i) {
                    checkpoint();
                    JSONObject entry=list.getJSONObject(i);
                    String generation=entry.getString("generation");
                    String name=entry.optString("name",generation);
                    File folder=new File(root,generation);
                    File bemFile=new File(folder,"installed.bem");
                    if(!bemFile.isFile()) continue;
                    status=Text.of("正在检查版本信息 (")+(i+1)+" / "+total+Text.of(")：")+name;
                    progressPercent=(i*100)/Math.max(1,total);
                    JSONObject meta;
                    try { meta=new JSONObject(metadataNative(bemFile.getAbsolutePath())); }
                    catch(Exception error) { failed++; continue; }
                    if(meta.has("game_baseline")) { skipped++; continue; }
                    String baseline=baselineForRevisionNative(meta.optString("revision",""));
                    if(baseline==null) { unmatched++; continue; }
                    JSONObject values=new JSONObject(baseline);
                    File temp=new File(folder,"installed.bem.tmp");
                    if(temp.exists()) temp.delete();
                    try {
                        String outcome=insertBaselineNative(bemFile.getAbsolutePath(),temp.getAbsolutePath(),
                            values.getString("windows-x64"),values.getString("android-arm64"),values.getInt("hotfix"));
                        if("written".equals(outcome) && temp.isFile() && temp.length()>0 &&
                            bemFile.delete() && temp.renameTo(bemFile)) {
                            written++;
                            entry.put("bytes",bemFile.length());
                            FrameworkSettings.publishBem(bemFile,entry.getString("remote"));
                        } else skipped++;
                    } catch(Exception error) {
                        failed++;
                        if(temp.exists()) temp.delete();
                    }
                }
                if(written>0) commitIndex(app,list.toString(),list,Text.of("保存版本信息索引失败"));
                status=Text.of("版本信息补全完成：已补全 ")+written+Text.of(" 个包，已记录 ")+skipped
                    +Text.of(" 个，无法识别 ")+unmatched+Text.of(" 个")
                    +(failed>0?Text.of("，失败 ")+failed+Text.of(" 个"):"")
                    +(written>0?Text.of("。重启游戏后生效。"):Text.of("。"));
            } catch(Throwable error) {
                status=Text.of("补全版本信息未完成：")+importError(error);
            } finally {
                busy=false;progressPercent=-1;
            }
        });
        return true;
    }

    static synchronized boolean repairAllInstalledNormals(Context context) {
        if(busy) return false;
        Context app=context.getApplicationContext();
        progressPercent=-1;startedAt=android.os.SystemClock.elapsedRealtime();
        busy=true;cancelled=false;status=Text.of("正在扫描已安装模型包…");
        worker.execute(()->{
            int total=0,repairedCount=0;
            try {
                File root=new File(app.getFilesDir(),"bem-installed");
                JSONArray list=index(app);total=list.length();
                loadCodec();
                for(int i=0;i<list.length();++i) {
                    checkpoint();
                    JSONObject entry=list.getJSONObject(i);
                    String gen=entry.getString("generation");
                    String name=entry.optString("name",gen);
                    File folder=new File(root,gen);
                    File bemFile=new File(folder,"installed.bem");
                    if(!bemFile.isFile()) continue;
                    status=Text.of("正在检查并修复法线 (")+(i+1)+" / "+total+Text.of(")：")+name;
                    progressPercent=(i*100)/Math.max(1,total);
                    File tempRepaired=new File(folder,"installed.bem.tmp");
                    try {
                        repairNormalsNative(bemFile.getAbsolutePath(),tempRepaired.getAbsolutePath(),true);
                        if(tempRepaired.isFile() && tempRepaired.length()>0) {
                            if(bemFile.delete() && tempRepaired.renameTo(bemFile)) {
                                repairedCount++;
                                entry.put("normal_repaired",true);
                                entry.put("bytes",bemFile.length());
                                File reportFile=new File(folder,"report.json");
                                if(reportFile.isFile()) {
                                    try {
                                        JSONObject reportJson=new JSONObject(new String(java.nio.file.Files.readAllBytes(reportFile.toPath()),StandardCharsets.UTF_8));
                                        reportJson.put("normal_repaired",true);
                                        reportJson.put("bytes",bemFile.length());
                                        try(FileOutputStream out=new FileOutputStream(reportFile)) {
                                            out.write(reportJson.toString(2).getBytes(StandardCharsets.UTF_8));
                                            out.getFD().sync();
                                        }
                                    } catch(Throwable ignored) {}
                                }
                                FrameworkSettings.publishBem(bemFile,entry.getString("remote"));
                            }
                        }
                    } catch(Exception err) {
                        if(tempRepaired.exists()) tempRepaired.delete();
                    }
                }
                if(repairedCount>0) {
                    commitIndex(app,list.toString(),list,Text.of("保存法线修复索引失败"));
                }
                status=Text.of("法线修复完成：共扫描 ")+total+Text.of(" 个模型包，更新了 ")+repairedCount+Text.of(" 个包。重启游戏后生效。");
            } catch(Throwable error) {
                status=Text.of("法线修复未完成：")+importError(error);
            } finally {
                busy=false;progressPercent=-1;
            }
        });
        return true;
    }

    static synchronized void disableAll(Context app) throws Exception {
        if(busy) throw new IOException(Text.of("请等待当前操作完成后修改"));
        JSONArray entries=index(app),changes=new JSONArray();
        for(int i=0;i<entries.length();++i)
            changes.put(new JSONObject().put("generation",entries.getJSONObject(i).getString("generation")).put("enabled",false));
        saveAll(app,changes);
    }
    static synchronized void saveAll(Context app,JSONArray changes) throws Exception {
        if(busy) throw new IOException(Text.of("请等待当前操作完成后修改"));
        JSONArray previous=index(app),entries=OverlayWritePolicy.apply(previous,changes);
        commitIndex(app,previous.toString(),entries,Text.of("保存失败"));
    }
}
