#!/usr/bin/env python3
"""Optional source/API check, NOT a Gradle/AAPT/DEX/APK build.

Usage: python3 native/tests/bem_import/check_java.py --android-jar /path/to/android.jar
Uses real resource names and compile-only AndroidX, Kotlin UI and service adapters.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile
import urllib.request
import xml.etree.ElementTree as ET


def archive_classpath(build):
    """Match the app's Commons Compress dependencies, reusing Gradle downloads."""
    cache = Path(os.environ.get('GRADLE_USER_HOME', Path.home() / '.gradle')) / 'caches/modules-2/files-2.1'
    jars = []
    for group, artifact, version in (
        ('org.apache.commons', 'commons-compress', '1.28.0'),
        ('commons-io', 'commons-io', '2.20.0'),
        ('org.apache.commons', 'commons-lang3', '3.18.0'),
        ('commons-codec', 'commons-codec', '1.19.0'),
    ):
        name = f'{artifact}-{version}.jar'
        jar = next((cache / group / artifact / version).glob('*/' + name), None)
        if jar is None:
            jar = build / name
            path = '/'.join((group.replace('.', '/'), artifact, version, name))
            urllib.request.urlretrieve('https://repo.maven.apache.org/maven2/' + path, jar)
        jars.append(str(jar))
    return os.pathsep.join(jars)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--android-jar', type=Path, required=True)
    args = parser.parse_args()
    if not args.android_jar.is_file():
        parser.error('android.jar does not exist')
    root = Path(__file__).resolve().parents[3]
    resources = root / 'android/app/src/main/res'
    symbols = {}
    for path in resources.rglob('*'):
        if not path.is_file():
            continue
        kind = path.parent.name.split('-')[0]
        if kind != 'values':
            symbols.setdefault(kind, set()).add(path.stem.replace('.', '_'))
        if path.suffix != '.xml':
            continue
        xml = ET.parse(path).getroot()
        if xml.tag == 'resources':
            for child in xml:
                name = child.get('name')
                if name and child.tag not in ('public', 'declare-styleable'):
                    symbols.setdefault(child.get('type', child.tag), set()).add(name.replace('.', '_'))
        for item in xml.iter():
            for value in item.attrib.values():
                if value.startswith('@+id/'):
                    symbols.setdefault('id', set()).add(value[5:])
    java = root / 'android/app/src/main/java/dev/betterendfield/next'
    names = ['BemInstallActivity', 'BemInstallPage', 'BemInstaller', 'BemImportRequest', 'BemImportStream', 'BemImportArchive',
             'BemOptions', 'BemParameters', 'TextureSupport', 'BemInstalledResources', 'BemPackageAssets',
             'BemHotSwitchUpdate', 'OverlayWritePolicy', 'BemWebModel', 'UiSkin',
             'GameResourceStore', 'NativePreviewExtractor', 'BemPreviewFiles']
    sources = [java / (name + '.java') for name in names]
    sources.append(root / 'android/app/src/androidTest/java/dev/betterendfield/next/BemInstallerTest.java')
    with tempfile.TemporaryDirectory(prefix='bem-java-check-') as temporary:
        build = Path(temporary)
        stub = build / 'stubs/dev/betterendfield/next'
        stub.mkdir(parents=True)
        text = 'package dev.betterendfield.next; public final class R {\n'
        for kind, values in sorted(symbols.items()):
            text += 'public static final class ' + kind + ' {\n'
            for index, name in enumerate(sorted(values), 1):
                text += f'public static final int {name}={index};\n'
            text += '}\n'
        text += '}\n'
        (stub / 'R.java').write_text(text, encoding='utf-8')
        # This SDK-only check runs even on a clean checkout before Gradle has
        # compiled Kotlin/AndroidX. No fixture is bundled into the app.
        (stub / 'Adapters.java').write_text('''package dev.betterendfield.next;
import android.app.Activity;
import android.content.*;
import android.os.Bundle;
import org.json.*;
final class FrameworkSettings {
 static native SharedPreferences open(Context app);
 static native java.util.List<String> scope();
 static native void publishBem(java.io.File file,String name) throws java.io.IOException;
 static native boolean removeBem(String name);
 static native boolean isConnected();
 static native void awaitConnection() throws java.io.IOException;
 static native java.io.InputStream openBem(String name) throws java.io.IOException;
 static native String[] listBem();
 static native long bemSize(String name);
}
final class Text {static native String of(String value);}
final class OverlaySettingsClient {static native java.io.InputStream openCore(Context c,String name) throws java.io.IOException;}
final class DistributionUpdater {static native JSONObject latestCore(JSONArray candidates);}
final class DiagnosticsExport {static String GAME_PACKAGE;}
final class BuildConfig {static String APPLICATION_ID;}
class ModuleActivity extends Activity {public native BackDispatcher getOnBackPressedDispatcher();}
class BackDispatcher {native void addCallback(ModuleActivity owner,androidx.activity.OnBackPressedCallback callback);}
class BemWebActivity {static native boolean handleResult(BemInstallPage p,int req,int code,Intent data);}
class BemPreviewActivity {
 static java.util.Set<String> PAGE_FILES;
 static native void open(Activity activity,String generation);
 static native String webThemeKey(UiSkin skin,boolean dark);
 static native JSONObject previewCapabilities(Context app, JSONObject page) throws JSONException;
 static native BemPreviewFiles sceneFiles(java.io.File output,JSONObject capabilities) throws java.io.IOException;
}
class WorkshopActivity extends Activity {}
class LibraryModel {native JSONObject getAppearanceNames();}
class BemLibraryView {
 static final int MODELS=0, SETTINGS=1, SOURCES=2;
 BemLibraryView(Activity a, android.view.View v, BemInstallPage p, dev.betterendfield.next.ui.BemSettingsState model,
                Bundle saved, Runnable back, Runnable refresh) {}
 native void tab(int section);native int getSection();native long revision();native LibraryModel getCurrent();
 native boolean isBrowsing();native boolean onBackPressed();native void resume();native void close();
 native boolean coverResult(int req,int code,Intent data);native void saveState(Bundle state);
 native void removed(String generation);native void browse();native void showDetails(String generation);
 native JSONObject update(JSONArray entries,JSONObject names,boolean busy,boolean active);
}
''', encoding='utf-8')
        ui = stub / 'ui'
        ui.mkdir()
        adapters = {
            'BemSettingsState': 'class BemSettingsState {public native void submit(java.util.List<BemRow> rows);}',
            'BemRow': 'abstract class BemRow {}',
            'BemBoolListener': 'interface BemBoolListener {void onChanged(boolean value);}',
            'BemFloatListener': 'interface BemFloatListener {void onChanged(float value);}',
            'BemActionItem': 'class BemActionItem {public BemActionItem(String title,boolean primary,Runnable click){}}',
        }
        for name, arguments in (
            ('BemText', 'String text'), ('BemCaption', 'String text'),
            ('BemAction', 'String title,boolean primary,Runnable click'),
            ('BemActions', 'java.util.List<BemActionItem> items'),
            ('BemChoice', 'String title,String value,Runnable click'),
            ('BemToggle', 'String title,boolean checked,boolean available,BemBoolListener listener'),
            ('BemSlider', 'String title,String value,float fraction,boolean available,BemFloatListener listener'),
        ):
            adapters[name] = f'class {name} extends BemRow {{public {name}(String id,{arguments}){{}}}}'
        for name, body in adapters.items():
            (ui / (name + '.java')).write_text('package dev.betterendfield.next.ui; public ' + body, encoding='utf-8')
        (stub / 'OnBackPressedCallback.java').write_text('''package androidx.activity;
public abstract class OnBackPressedCallback {
 public OnBackPressedCallback(boolean enabled) {}
 public abstract void handleOnBackPressed();
}''', encoding='utf-8')
        deps = os.pathsep.join((str(args.android_jar.resolve()), archive_classpath(build)))
        subprocess.run(['javac', '--release', '17', '-encoding', 'UTF-8', '-Xlint:unchecked',
                        '-cp', deps, '-d', str(build / 'classes'),
                        *map(str, sources), *map(str, stub.rglob('*.java'))], check=True)
    print('PASS BEM Java/API source compile (real resource names, compile-only adapters; NOT an APK build)')


if __name__ == '__main__':
    main()
