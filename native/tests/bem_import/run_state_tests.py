#!/usr/bin/env python3
"""Execute actual BEM state code on the host; adapters cover Android storage APIs.

This is not an Android UI, native codec or APK execution test. Requires JDK 17+
and local dependencies. Pass --download to fetch missing jars into a temporary folder.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'android/tools'))
from host_classpath import classpath


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--json-jar', type=Path)
    parser.add_argument('--dependency-directory', type=Path)
    parser.add_argument('--download', action='store_true', help='Fetch missing dependencies into the temporary build folder')
    parser.add_argument('--bem-fixture', type=Path, help='Optional real BEM 1.3 to verify exact payload materialization')
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[3]
    java = root / 'android/app/src/main/java/dev/betterendfield/next'
    stubs = {
        'android/content/SharedPreferences.java': '''package android.content;
public interface SharedPreferences {String getString(String key,String fallback);default boolean getBoolean(String key,boolean fallback){return fallback;}Editor edit();
interface Editor {Editor putString(String key,String value);boolean commit();}}''',
        'android/content/Context.java': '''package android.content;
public abstract class Context {public static final int MODE_PRIVATE=0;
public abstract java.io.File getFilesDir();public abstract Context getApplicationContext();
public java.io.File getCacheDir(){throw new UnsupportedOperationException();}
public abstract SharedPreferences getSharedPreferences(String name,int mode);
public ContentResolver getContentResolver(){throw new UnsupportedOperationException();}
public android.content.res.AssetManager getAssets(){throw new UnsupportedOperationException();}}''',
        'android/content/ContentResolver.java': '''package android.content;
public class ContentResolver {public java.io.InputStream openInputStream(android.net.Uri uri)throws java.io.IOException{throw new UnsupportedOperationException();}}''',
        'android/content/res/AssetManager.java': '''package android.content.res;
public class AssetManager {public java.io.InputStream open(String name){throw new UnsupportedOperationException();}}''',
        'android/net/Uri.java': 'package android.net; public class Uri {public java.io.File source;public Uri(){}public Uri(java.io.File file){source=file;}}',
        # Only the Android picker and binder are unavailable to host tests.
        # Asset parsing, streaming, path checks and staging use production code.
        'android/graphics/Bitmap.java': '''package android.graphics;
public abstract class Bitmap {public enum CompressFormat {WEBP,WEBP_LOSSY}
public abstract boolean compress(CompressFormat format,int quality,java.io.OutputStream stream);
public abstract void recycle();}''',
        'android/graphics/ImageDecoder.java': '''package android.graphics;
public abstract class ImageDecoder {
public static final int ALLOCATOR_SOFTWARE=1;
public interface Info {Info getSize();int getWidth();int getHeight();}
public interface Listener {void onHeaderDecoded(ImageDecoder decoder,Info info,Object source);}
public abstract void setAllocator(int allocator);public abstract void setTargetSize(int width,int height);
public static Object createSource(android.content.ContentResolver c,android.net.Uri uri){throw new UnsupportedOperationException();}
public static Bitmap decodeBitmap(Object source,Listener callback){throw new UnsupportedOperationException();}}''',
        'android/os/Build.java': 'package android.os; public class Build {public static class VERSION {public static int SDK_INT=29;}}',
        'android/os/Looper.java': 'package android.os; public class Looper {public static Looper getMainLooper(){return null;}}',
        'android/os/Handler.java': '''package android.os;
public class Handler {public Handler(Looper l){} public boolean post(Runnable task){task.run();return true;}}''',
        'android/os/ParcelFileDescriptor.java': '''package android.os;
public abstract class ParcelFileDescriptor implements java.io.Closeable {
public abstract int getFd();
public static ParcelFileDescriptor dup(java.io.FileDescriptor fd) throws java.io.IOException {throw new java.io.IOException();}}''',
        'android/os/SystemClock.java': '''package android.os;
public class SystemClock {public static long elapsedRealtime(){return System.nanoTime()/1000000;}}''',
        'android/util/Log.java': '''package android.util;
public class Log {
public static int e(String tag,String message,Throwable error){error.printStackTrace();return 0;}
public static int w(String tag,String message,Throwable failure){return 0;}
public static int i(String tag,String message){return 0;}}''',
        'android/util/AtomicFile.java': '''package android.util;
public class AtomicFile {
private final java.io.File base,temporary;
public AtomicFile(java.io.File file){base=file;temporary=new java.io.File(file+".new");}
public java.io.FileOutputStream startWrite() throws java.io.IOException {return new java.io.FileOutputStream(temporary);}
public void finishWrite(java.io.FileOutputStream stream) throws java.io.IOException {stream.close();java.nio.file.Files.move(temporary.toPath(),base.toPath(),java.nio.file.StandardCopyOption.REPLACE_EXISTING);}
public void failWrite(java.io.FileOutputStream stream) throws java.io.IOException {stream.close();temporary.delete();}
public byte[] readFully() throws java.io.IOException {return java.nio.file.Files.readAllBytes(base.toPath());}}''',
        'android/system/Os.java': '''package android.system;
public class Os {public static void rename(String from,String to) throws java.io.IOException {
java.nio.file.Files.move(java.nio.file.Path.of(from),java.nio.file.Path.of(to),java.nio.file.StandardCopyOption.REPLACE_EXISTING);}}''',
        'dev/betterendfield/next/FrameworkSettings.java': '''package dev.betterendfield.next;
final class FrameworkSettings {
static android.content.SharedPreferences open(android.content.Context app){return app.getSharedPreferences("module_settings",0);}
static final java.util.Map<String,byte[]> publishedBem=new java.util.HashMap<>();
static boolean failBemPublish,failIndex,loseIndexReply,unknownIndex,rebind,offline,rebindOnRead;
static String failBemRemote,remoteIndex="[]";
static long connection=1;
static long publishBem(java.io.File file,String name)throws java.io.IOException{
    if(failBemPublish || name.equals(failBemRemote)){failBemPublish=false;failBemRemote=null;throw new java.io.IOException("fixture publication failed");}
    publishedBem.put(name,java.nio.file.Files.readAllBytes(file.toPath()));
    long generation=connection;if(rebind){connection++;rebind=false;}return generation;}
static boolean isConnected(){return !offline;}
static long awaitConnection(FrameworkServiceWait.Checkpoint checkpoint) throws java.io.IOException {checkpoint.check();return connection;}
static void requireConnection(long expected)throws java.io.IOException{
    if(offline || expected!=connection) throw new java.io.IOException("fixture connection changed");}
static String publishedBemIndex()throws java.io.IOException{
    if(unknownIndex || offline) throw new java.io.IOException("fixture remote index unavailable");
    if(rebindOnRead){connection++;rebindOnRead=false;}return remoteIndex;}
static void confirmBemIndex(android.content.SharedPreferences prefs,String value,long expected)throws java.io.IOException{
    requireConnection(expected);
    if(!value.equals(prefs.getString(BemInstaller.INDEX,"[]")))throw new AssertionError("Wrong local index at publication");
    if(failIndex || unknownIndex){failIndex=false;throw new java.io.IOException("fixture index publication failed");}
    remoteIndex=value;
    if(loseIndexReply){loseIndexReply=false;unknownIndex=true;throw new java.io.IOException("fixture reply lost");}}
static java.io.InputStream openBem(String name)throws java.io.IOException{throw new java.io.IOException("Remote payload is outside host test scope");}
static String[] listBem(){return publishedBem.keySet().toArray(new String[0]);}
static long bemSize(String name){return -1;}
static boolean removeBem(String name){publishedBem.remove(name);return true;}}''',
        'dev/betterendfield/next/Text.java': '''package dev.betterendfield.next;
final class Text {static String of(String value){return value;}}''',
        'dev/betterendfield/next/GameResourceStore.java': '''package dev.betterendfield.next;
final class GameResourceStore {
static java.io.InputStream openCore(android.content.Context context,String name){throw new UnsupportedOperationException();}}''',
        'dev/betterendfield/next/TextureSupport.java': '''package dev.betterendfield.next;
final class TextureSupport {
static final int ASTC_4X4=48,ASTC_6X6=50;
static Profile probe(){return new Profile();}
static final class Profile {
boolean astc;
boolean supports(int format){throw new UnsupportedOperationException();}
org.json.JSONObject describe(){return new org.json.JSONObject().put("astc",astc);}
}}''',
        'dev/betterendfield/next/BemImportRequest.java': '''package dev.betterendfield.next;
final class BemImportRequest {static android.net.Uri requireContentUri(android.net.Uri uri){if(uri==null)throw new IllegalArgumentException();return uri;}}''',
    }
    with tempfile.TemporaryDirectory(prefix='bem-state-build-') as directory:
        build = Path(directory)
        deps = classpath(archive=True, json=True, json_jar=args.json_jar,
                         directory=args.dependency_directory, download=build if args.download else None)
        sources = [java / f'{name}.java' for name in (
            'AppLog', 'LogSettings', 'BemInstaller', 'BemPackageAssets', 'BemWebModel', 'BemOptions', 'BemParameters',
            'BemInstalledResources', 'BemImportStream', 'BemImportArchive', 'BemHotSwitchUpdate',
            'OverlayWritePolicy', 'FrameworkServiceWait')]
        tests = ('BemImportStreamTest', 'BemImportArchiveTest', 'BemPackageStateTest')
        sources.extend(Path(__file__).with_name(name + '.java') for name in tests)
        for name, text in stubs.items():
            file = build / 'stubs' / name
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_text(text, encoding='utf-8')
            sources.append(file)
        classes = build / 'classes'
        runtime = os.pathsep.join((str(classes), deps))
        subprocess.run(['javac', '--release', '17', '-encoding', 'UTF-8', '-cp', deps, '-d', str(classes), *map(str, sources)], check=True)
        for test in tests:
            fixture_args = [str(args.bem_fixture.resolve())] if test == 'BemPackageStateTest' and args.bem_fixture else []
            subprocess.run(['java', '-ea', f'-Djava.io.tmpdir={build}', '-cp', runtime, 'dev.betterendfield.next.' + test, *fixture_args], check=True)


if __name__ == '__main__':
    main()
