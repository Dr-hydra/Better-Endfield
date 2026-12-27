package dev.betterendfield.next;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.os.Bundle;
import android.view.ContextThemeWrapper;
import android.webkit.JavascriptInterface;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.LinearLayout;

import androidx.compose.ui.platform.ComposeView;
import androidx.core.view.WindowCompat;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.UUID;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;

import dev.betterendfield.next.ui.BemAppearance;
import dev.betterendfield.next.ui.BemPanel;
import dev.betterendfield.next.ui.BemSettingsState;
import dev.betterendfield.next.ui.BemText;

/** Standalone preview; drafts use the installed settings transaction on explicit save. */
public final class BemPreviewActivity extends ModuleActivity {
    private static final String HOST="bem-preview.local";
    static final java.util.Set<String> PAGE_FILES=java.util.Set.of(
            "index.html","renderer.js","skinning.js","motion.js","game.js","gltf.js","rig.js",
            "preview.js","preview.css","bcn.js","decode-worker.js");
    private final ConcurrentHashMap<String,BemPreviewFiles> scenes=new ConcurrentHashMap<>();
    private final ExecutorService worker=Executors.newSingleThreadExecutor();
    private final AtomicBoolean loading=new AtomicBoolean();
    private volatile boolean closed;
    private File directory,cancelFile;
    private String generation,currentScene,selectionDraft,parameterDraft;
    private long sourceSize,sourceTime;
    private WebView web;
    private LinearLayout root;
    private ComposeView bar;
    private String previewTheme;
    private final SharedPreferences.OnSharedPreferenceChangeListener appearanceListener=(prefs,key)->{
        if(key==null || AppTheme.KEY.equals(key) || prefs==AppTheme.preferences(this)) syncAppearance();
    };
    private final BemSettingsState rows=new BemSettingsState();
    private static native String previewNative(String input,String output,String selection,String parameters,String resource,String cancel,String gpu) throws java.io.IOException;

    static void open(Activity activity,String generation) {
        activity.startActivity(new Intent(activity,BemPreviewActivity.class).putExtra("generation",generation));
    }
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        root=new LinearLayout(this);root.setOrientation(LinearLayout.VERTICAL);setContentView(root);
        root.setOnApplyWindowInsetsListener((view,insets)->{
            view.setPadding(insets.getSystemWindowInsetLeft(),insets.getSystemWindowInsetTop(),insets.getSystemWindowInsetRight(),insets.getSystemWindowInsetBottom());
            return insets;
        });
        root.requestApplyInsets();
        syncAppearance();
        generation=getIntent().getStringExtra("generation");
        if(generation==null || !generation.matches("[a-f0-9-]{36}")) {
            error(Text.of("模型包已移除，请关闭预览。"));
            return;
        }
        setTitle(Text.of("模型预览"));
        directory=new File(getCacheDir(),"bem-preview-"+UUID.randomUUID());
        cancelFile=new File(directory,"cancel");
        try {
            if(!directory.mkdirs()) throw new java.io.IOException("Cannot create preview cache");
            web=new WebView(this);
            web.setForceDarkAllowed(false);
            web.setBackgroundColor(AppTheme.color(bar.getContext(),R.color.app_background));
            WebSettings settings=web.getSettings();settings.setJavaScriptEnabled(true);
            settings.setAllowFileAccess(false);settings.setAllowContentAccess(false);
            settings.setMixedContentMode(WebSettings.MIXED_CONTENT_NEVER_ALLOW);
            settings.setMediaPlaybackRequiresUserGesture(true);
            web.addJavascriptInterface(new Bridge(),"BemHost");
            web.setWebViewClient(new WebViewClient() {
                @Override public void onPageFinished(WebView view,String url) {
                    // A change during module loading may have preceded the JavaScript callback.
                    if(view==web) syncWebTheme();
                }
                @Override public boolean shouldOverrideUrlLoading(WebView view,WebResourceRequest request) {return true;}
                @Override public WebResourceResponse shouldInterceptRequest(WebView view,WebResourceRequest request) {
                    try {
                        var uri=request.getUrl();
                        if(!"https".equals(uri.getScheme()) || !HOST.equals(uri.getEncodedAuthority()) || !"GET".equals(request.getMethod())) return denied();
                        String path=uri.getEncodedPath();if(path==null || !path.startsWith("/")) return denied();
                        String name=path.substring(1);
                        java.io.InputStream input;String mime;
                        var requestFile=BemPreviewFiles.REQUEST.matcher(name);
                        if(requestFile.matches()) {
                            BemPreviewFiles files=scenes.get(requestFile.group(1));
                            if(files==null)return denied();
                            input=files.open(requestFile.group(2));
                            mime=name.endsWith("json")?"application/json":"application/octet-stream";
                        } else if(PAGE_FILES.contains(name)) {
                            input=getAssets().open("bem-preview/"+name);
                            mime=name.endsWith("html")?"text/html":name.endsWith("css")?"text/css":"text/javascript";
                        } else return denied();
                        return new WebResourceResponse(mime,mime.equals("application/octet-stream")?null:"UTF-8",200,"OK",java.util.Map.of("Cache-Control","no-store","X-Content-Type-Options","nosniff"),input);
                    } catch(Exception ignored) {return denied();}
                }
                @Override public boolean onRenderProcessGone(WebView view,android.webkit.RenderProcessGoneDetail detail) {
                    root.removeView(view);view.destroy();web=null;error(Text.of("预览进程已退出，请重新打开。"));return true;
                }
            });
            root.addView(web,new LinearLayout.LayoutParams(-1,0,1));
            String language=getResources().getConfiguration().getLocales().get(0).getLanguage();
            web.loadUrl("https://"+HOST+"/index.html?lang="+(language.equals("zh")?"zh":"en")
                    + "&theme=" + previewTheme);
        } catch(Exception exception) {error(Text.of("无法打开预览：")+exception.getMessage());}
    }

    @Override protected boolean handlesAppearanceChanges() {return true;}

    static String webThemeKey(UiSkin skin,boolean dark) {
        return skin==UiSkin.DEFAULT?(dark?"dark":"wpf"):skin.key;
    }

    private void syncWebTheme() {
        script("window.bemPreviewSetTheme?.("+JSONObject.quote(previewTheme)+")");
    }

    /** Restyle only the native controls. Keep the WebView, its draft and the loaded scene alive. */
    private void syncAppearance() {
        if(closed || root==null)return;
        UiSkin skin=AppTheme.skin(this);
        boolean dark=AppTheme.isDark(this);
        String key=webThemeKey(skin,dark);
        if(key.equals(previewTheme))return;
        previewTheme=key;

        ContextThemeWrapper chrome=new ContextThemeWrapper(this,skin.style);
        Configuration mode=new Configuration();
        mode.uiMode=dark?Configuration.UI_MODE_NIGHT_YES:Configuration.UI_MODE_NIGHT_NO;
        chrome.applyOverrideConfiguration(mode);
        int background=AppTheme.color(chrome,R.color.app_background);
        root.setBackgroundColor(background);
        var bars=WindowCompat.getInsetsController(getWindow(),root);
        bars.setAppearanceLightStatusBars(!dark);
        bars.setAppearanceLightNavigationBars(!dark);
        if(android.os.Build.VERSION.SDK_INT<35) {
            getWindow().setStatusBarColor(background);
            getWindow().setNavigationBarColor(background);
        }

        BemAppearance.setDark(dark);
        if(bar!=null)root.removeView(bar);
        bar=new ComposeView(chrome);
        BemPanel.bind(bar,Text.of("模型预览"),Text.of("关闭"),this::finish,rows);
        root.addView(bar,0,new LinearLayout.LayoutParams(-1,-2));
        if(web!=null) {
            web.setBackgroundColor(background);
            syncWebTheme();
        }
    }

    @Override public void onConfigurationChanged(Configuration configuration) {
        super.onConfigurationChanged(configuration);
        syncAppearance();
    }

    @Override protected void onStart() {
        super.onStart();
        AppTheme.preferences(this).registerOnSharedPreferenceChangeListener(appearanceListener);
        FrameworkSettings.open(this).registerOnSharedPreferenceChangeListener(appearanceListener);
    }

    @Override protected void onStop() {
        AppTheme.preferences(this).unregisterOnSharedPreferenceChangeListener(appearanceListener);
        FrameworkSettings.open(this).unregisterOnSharedPreferenceChangeListener(appearanceListener);
        super.onStop();
    }
    private static WebResourceResponse denied() {
        return new WebResourceResponse("text/plain","UTF-8",404,"Not Found",java.util.Map.of(),new ByteArrayInputStream(new byte[0]));
    }
    private void error(String message) {
        rows.submit(List.of(new BemText("failure",message==null?"":message)));
    }

    public final class Bridge {
        @JavascriptInterface public void request(String message) {
            if(closed || message==null || message.length()>131072) return;
            try {
                JSONObject request=new JSONObject(message);
                String type=request.optString("type");
                if(!type.equals("load") && !type.equals("save"))return;
                String resource=request.optString("resource");if(resource.length()>256 || !loading.compareAndSet(false,true))return;
                worker.execute(()->{
                    try {
                        if(type.equals("save"))save(request.optString("id"));
                        else load(resource,request.has("selection")?request.optString("selection"):null,request.has("parameters")?request.optString("parameters"):null,request.optJSONObject("gpu"));
                    } finally {loading.set(false);}
                });
            } catch(Exception ignored) {}
        }
    }
    private JSONObject installed() throws Exception {
        JSONArray entries=BemInstaller.index(this);
        for(int i=0;i<entries.length();i++)if(generation.equals(entries.getJSONObject(i).optString("generation")))return entries.getJSONObject(i);
        throw new java.io.IOException(Text.of("模型包已移除，请关闭预览。"));
    }
    private File source() {return new File(new File(new File(getFilesDir(),"bem-installed"),generation),"installed.bem");}
    private void callback(String method,String value) {
        runOnUiThread(()->{if(!closed && web!=null)web.evaluateJavascript("window."+method+"("+JSONObject.quote(value)+")",null);});
    }
    private void save(String id) {
        try {
            if(closed)return;
            if(currentScene==null || !currentScene.equals(id))throw new java.io.IOException("Stale preview");
            File input=source();
            if(!input.isFile() || input.length()!=sourceSize || input.lastModified()!=sourceTime)
                throw new java.io.IOException(Text.of("源包已更新，请重新打开预览。"));
            JSONObject entry=installed();
            JSONObject change=new JSONObject().put("generation",generation)
                .put(entry.optInt("bem_minor",0)>0?"options":"appearance",selectionDraft);
            if(entry.optInt("bem_minor",0)>=3) {
                // Only declared sliders enter the patch; the transaction retains unknown remembered values.
                java.util.Map<String,Integer> remembered=BemParameters.remembered(parameterDraft);
                java.util.LinkedHashMap<String,Integer> values=new java.util.LinkedHashMap<>();
                JSONArray parameters=BemParameters.groups(entry);
                for(int i=0;i<parameters.length();i++) {
                    JSONObject parameter=parameters.getJSONObject(i);String key=parameter.getString("id");
                    values.put(key,remembered.getOrDefault(key,parameter.getInt("default")));
                }
                change.put("parameters",BemParameters.encode(values));
            }
            BemInstaller.saveAll(this,new JSONArray().put(change));
            BemInstaller.status=Text.of("设置已保存");
            callback("bemPreviewSaved",Text.of("设置已保存"));
        } catch(Exception exception) {callback("bemPreviewSaveError",String.valueOf(exception.getMessage()));}
    }
    private void load(String resource,String selection,String parameters,JSONObject gpu) {
        String id=UUID.randomUUID().toString().replace("-","");File output=new File(directory,"data/"+id);
        try {
            if(closed)return;
            JSONObject entry=installed();
            File input=source();
            long size=input.length(),time=input.lastModified();
            if(selection==null)selection=entry.optInt("bem_minor",0)>0?entry.optString("selected_options",entry.optString("default_options")):entry.optString("selected_appearance",entry.optString("default_appearance"));
            if(parameters==null)parameters=entry.optString("remembered_parameters",entry.optString("selected_parameters",entry.optString("default_parameters")));
            JSONObject capabilities=previewCapabilities(this,gpu);
            // Use the installed game's original character model when it can be extracted on device.
            String gameAssets=NativePreviewExtractor.ensure(this,entry);
            if(!gameAssets.isEmpty()) capabilities.put("gameAssets",gameAssets);
            BemInstaller.loadCodec();
            previewNative(input.getAbsolutePath(),output.getAbsolutePath(),selection,parameters,resource,cancelFile.getAbsolutePath(),capabilities.toString());
            if(closed)return;
            if(input.length()!=size || input.lastModified()!=time)throw new java.io.IOException(Text.of("源包已更新，请重新打开预览。"));
            JSONObject scene=new JSONObject(new String(java.nio.file.Files.readAllBytes(new File(output,"scene.json").toPath()),java.nio.charset.StandardCharsets.UTF_8));
            BemPreviewFiles files=sceneFiles(output,capabilities);
            selectionDraft=scene.getString("selection");parameterDraft=scene.getString("parameters");sourceSize=size;sourceTime=time;
            String previous=currentScene;currentScene=id;
            scenes.put(id,files);
            scenes.keySet().removeIf(key->!key.equals(id) && !key.equals(previous));
            File[] folders=new File(directory,"data").listFiles();
            if(folders!=null) for(File folder:folders) if(!folder.getName().equals(id) && !folder.getName().equals(previous)) remove(folder);
            callback("bemPreviewLoad",id);
        } catch(Exception exception) {
            remove(output);callback("bemPreviewError",exception.getMessage()==null?"Preview failed":exception.getMessage());
        }
    }
    /** local-files.json is native-only metadata. The page can request only its public blob IDs. */
    static BemPreviewFiles sceneFiles(File output,JSONObject capabilities) throws IOException {
        BemPreviewFiles files=new BemPreviewFiles(output,capabilities.optString("gameRoot"),capabilities.optString("localAssets"),capabilities.optString("gameAssets"));
        try {
            File index=GameResourceStore.inside(output,"local-files.json");
            if(!index.isFile())return files;
            JSONObject entries=GameResourceStore.json(index);
            for(var keys=entries.keys();keys.hasNext();) {
                String name=keys.next();
                JSONObject entry=entries.optJSONObject(name);
                if(entry==null || !(entry.opt("path") instanceof String path))continue;
                Object bytes=entry.opt("size");
                if(bytes instanceof Integer || bytes instanceof Long)
                    files.register(name,entry.optString("root"),path,((Number)bytes).longValue());
            }
        } catch(Exception invalid) {
            // Missing optional game data must not disable a self-contained BEM.
            android.util.Log.w("BetterEndfieldNext.Preview","Local preview file index unavailable");
        }
        return files;
    }

    /** The page may describe its GPU. All filesystem paths come from this host. */
    static JSONObject previewCapabilities(Context context,JSONObject reported) throws org.json.JSONException {
        JSONObject gpu=new JSONObject();
        gpu.put("astc",reported!=null && reported.optBoolean("astc"));
        gpu.put("bc7",reported!=null && reported.optBoolean("bc7"));
        gpu.put("maxTextureSize",reported==null?0:reported.optInt("maxTextureSize"));
        gpu.put("textureCache",new File(context.getCacheDir(),"bem-preview-textures").getAbsolutePath());
        String assets="",game="";
        try {
            File files=context.getExternalFilesDir(null);
            if(files!=null)assets=new File(files,"models/assets").getAbsolutePath();
        } catch(SecurityException unavailable) { /* A BEM can still supply all its own meshes. */ }
        try {
            game=readableGameRoot(context);
        } catch(SecurityException unavailable) { /* Respect scoped storage. */ }
        GameResourceStore.Snapshot legacy=GameResourceStore.resolveLegacyPreview(context);
        if(legacy!=null)gpu.put("nativeAssets",legacy.root().getAbsolutePath());
        return gpu.put("localAssets",assets).put("gameRoot",game);
    }

    private static String readableGameRoot(Context context) {
        LinkedHashSet<String> games=new LinkedHashSet<>(FrameworkSettings.scope());
        games.add(DiagnosticsExport.GAME_PACKAGE);
        games.add("com.gryphline.endfield.gp");
        File storage=android.os.Environment.getExternalStorageDirectory();
        for(String name:games) {
            if(name==null || !name.matches("(?:[a-zA-Z][a-zA-Z0-9_]*[.])+endfield(?:[.][a-zA-Z][a-zA-Z0-9_]*)*"))continue;
            try {
                context.getPackageManager().getApplicationInfo(name,0);
                File files=new File(storage,"Android/data/"+name+"/files");
                if(files.isDirectory() && files.canRead())return files.getAbsolutePath();
            } catch(android.content.pm.PackageManager.NameNotFoundException | SecurityException unavailable) {
                // An installed channel can be invisible or inaccessible to this user.
            }
        }
        return "";
    }

    private void script(String script){runOnUiThread(()->{if(!closed && web!=null)web.evaluateJavascript(script,null);});}
    private static void remove(File file) {
        if(file==null)return;File[] children=file.listFiles();if(children!=null) for(File child:children)remove(child);file.delete();
    }
    @Override protected void onPause() {
        script("window.bemPreviewPause?.(true)");
        if(web!=null)web.onPause();
        super.onPause();
    }
    @Override protected void onResume() {
        super.onResume();
        if(web!=null)web.onResume();
        syncAppearance();
        script("window.bemPreviewPause?.(false)");
    }
    @Override protected void onDestroy() {
        closed=true;
        if(cancelFile!=null)try(FileOutputStream out=new FileOutputStream(cancelFile)){out.write(1);}catch(Exception ignored){}
        if(web!=null){web.removeJavascriptInterface("BemHost");root.removeView(web);web.destroy();web=null;}
        worker.execute(()->{scenes.clear();remove(directory);});worker.shutdown();super.onDestroy();
    }
}
