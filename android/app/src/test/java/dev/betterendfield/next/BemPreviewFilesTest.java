package dev.betterendfield.next;

import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.util.Comparator;

/** Synthetic file fixtures only. Run on the host JVM without an Android device. */
public final class BemPreviewFilesTest {
    private static void check(boolean ok, String label) {
        if (!ok) throw new AssertionError(label);
    }
    private static void deny(BemPreviewFiles files, String name) throws Exception {
        try (InputStream ignored=files.open(name)) { throw new AssertionError("Unexpected read of "+name); }
        catch (IOException expected) {}
    }
    public static void main(String[] args) throws Exception {
        String url="data/0123456789abcdef0123456789abcdef/";
        for (String name : new String[]{"scene.json","0.bin","game-23.bin","motion-12.bin"})
            check(BemPreviewFiles.REQUEST.matcher(url+name).matches(),name);
        for (String name : new String[]{"../scene.json","game-../a.bin","local-files.json","motion--1.bin","%2f0.bin","cache/0.bin"})
            check(!BemPreviewFiles.REQUEST.matcher(url+name).matches(),name);
        Path temp=Files.createTempDirectory("bem-preview-files-").toRealPath();
        try {
            Path scene=Files.createDirectory(temp.resolve("scene"));
            Path game=Files.createDirectory(temp.resolve("game"));
            Path assets=Files.createDirectory(temp.resolve("assets"));
            BemPreviewFiles files=new BemPreviewFiles(scene.toFile(),game.toString(),assets.toString());
            Files.writeString(scene.resolve("local-files.json"),"{}");
            Files.writeString(scene.resolve("0.bin"),"BEM");
            deny(files,"local-files.json");
            try (InputStream in=files.open("0.bin")) {check(in.read()=='B',"BEM blob");}
            for (String ext : new String[]{"glb","bin","png","jpeg","jpg","webp","WEBP"})
                check(files.register("game-1.bin","gameRoot","models/texture."+ext,256L<<20),ext);
            for (String path : new String[]{"out.txt","folder/../a.bin","../a.bin","/a.bin","C:/a.bin","a\\b.bin","a//b.bin","a/./b.bin"})
                check(!files.register("game-2.bin","localAssets",path,1),path);
            check(!files.register("0.bin","gameRoot","body.bin",1),"rewritten BEM blob");
            check(!files.register("game-3.bin","other","body.bin",1),"unknown root");
            check(!files.register("game-3.bin","gameRoot","body.bin",(256L<<20)+1),"oversized mapping");
            check(files.register("game-4.bin","gameRoot","models/body.glb",1),"game mapping");
            check(files.register("motion-2.bin","localAssets","track.bin",2),"motion mapping");
            Path model=Files.createDirectory(game.resolve("models")).resolve("body.glb");
            Files.write(model,new byte[]{42});
            Path track=Files.write(assets.resolve("track.bin"),new byte[]{1,2});
            deny(files,"game-5.bin");
            deny(files,"track.bin");
            try (InputStream in=files.open("game-4.bin")) {check(in.read()==42,"game root");}
            try (InputStream in=files.open("motion-2.bin"); InputStream second=files.open("motion-2.bin")) {
                Files.write(track,new byte[]{3},StandardOpenOption.APPEND);
                check(java.util.Arrays.equals(in.readAllBytes(),new byte[]{1,2}),"growing file");
                check(second.available()<=2 && second.skip(99)==2 && second.read()==-1,"range outside advertised bytes");
            }
            deny(files,"motion-2.bin");
            Files.delete(model);
            Files.delete(model.getParent());
            Files.write(assets.resolve("body.glb"),new byte[]{43});
            try {
                Files.createSymbolicLink(model.getParent(),assets);
                deny(files,"game-4.bin");
                System.out.println("Replaced parent symlink rejected");
            } catch (UnsupportedOperationException | java.nio.file.FileSystemException unavailable) {
                System.out.println("Symlink fixture unavailable on this host");
            }
        } finally {
            try (var walk=Files.walk(temp)) {
                for (Path path : walk.sorted(Comparator.reverseOrder()).toList()) Files.delete(path);
            }
        }
        System.out.println("BemPreviewFilesTest passed");
    }
}
