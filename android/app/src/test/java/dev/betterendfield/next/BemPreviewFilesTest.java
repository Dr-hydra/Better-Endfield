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
        for (String name : new String[]{"scene.json","0.bin","game-0.bin"})
            check(BemPreviewFiles.REQUEST.matcher(url+name).matches(),name);
        for (String name : new String[]{"game-1.bin","motion-0.bin","../scene.json","game-../a.bin","local-files.json","motion--1.bin","%2f0.bin","cache/0.bin"})
            check(!BemPreviewFiles.REQUEST.matcher(url+name).matches(),name);
        Path temp=Files.createTempDirectory("bem-preview-files-").toRealPath();
        try {
            Path scene=Files.createDirectory(temp.resolve("scene"));
            Path game=Files.createDirectory(temp.resolve("game"));
            Path other=Files.createDirectory(temp.resolve("other"));
            String relative="models/chr_0000_test.glb";
            BemPreviewFiles files=new BemPreviewFiles(scene.toFile(),game.toString());
            Files.writeString(scene.resolve("local-files.json"),"{}");
            Files.writeString(scene.resolve("0.bin"),"BEM");
            Files.writeString(scene.resolve("game-0.bin"),"unmapped");
            deny(files,"local-files.json");
            deny(files,"game-0.bin");
            try (InputStream in=files.open("0.bin")) {check(in.read()=='B',"BEM blob");}
            for (String path : new String[]{"out.txt","models/chr_0000_test.bin","models/chr_0000_test.png",
                    "folder/../a.glb","../a.glb","/a.glb","C:/a.glb","a\\b.glb","a//b.glb","a/./b.glb"})
                check(!files.register("gameAssets",path,1),path);
            for (String origin : new String[]{"other","gameRoot","localAssets","nativeAssets"})
                check(!files.register(origin,relative,1),origin);
            check(!files.register("gameAssets",relative,(256L<<20)+1),"oversized mapping");
            check(!files.register("gameAssets",relative,0),"empty mapping");
            check(files.register("gameAssets",relative,2),"game mapping");
            Path model=Files.createDirectory(game.resolve("models")).resolve("chr_0000_test.glb");
            Files.write(model,new byte[]{1,2});
            BemPreviewFiles first=new BemPreviewFiles(scene.toFile(),game.toString());
            first.register("gameAssets",relative,2);
            check(!first.canReuseModel(files),"missing GLB reused");
            files.register("gameAssets",relative,2);
            boolean hasFileKey=Files.readAttributes(model,java.nio.file.attribute.BasicFileAttributes.class).fileKey()!=null;
            check(files.canReuseModel(first)==hasFileKey,"unchanged GLB needs a reliable file identity");
            var modified=java.nio.file.attribute.FileTime.fromMillis(Files.getLastModifiedTime(model).toMillis()-60000);
            Files.setLastModifiedTime(model,modified);
            files.register("gameAssets",relative,2);
            check(!files.canReuseModel(first),"in-place GLB update reused");
            Path replacement=Files.write(scene.resolve("replacement"),new byte[]{1,2});
            Files.setLastModifiedTime(replacement,modified);
            Files.move(replacement,model,java.nio.file.StandardCopyOption.REPLACE_EXISTING);
            first.register("gameAssets",relative,2);
            check(!first.canReuseModel(files),"equal-size replacement with preserved mtime reused");
            deny(files,"game-1.bin");
            deny(files,"motion-0.bin");
            deny(files,relative);
            try (InputStream in=files.open("game-0.bin"); InputStream second=files.open("game-0.bin")) {
                Files.write(model,new byte[]{3},StandardOpenOption.APPEND);
                check(java.util.Arrays.equals(in.readAllBytes(),new byte[]{1,2}),"growing file");
                check(second.available()<=2 && second.skip(99)==2 && second.read()==-1,"range outside advertised bytes");
            }
            deny(files,"game-0.bin");
            Files.delete(model);
            Files.delete(model.getParent());
            Files.write(other.resolve(model.getFileName()),new byte[]{1,2});
            try {
                Files.createSymbolicLink(model.getParent(),other);
                deny(files,"game-0.bin");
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
