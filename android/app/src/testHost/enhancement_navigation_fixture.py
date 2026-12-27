"""Exercise production page routing after extension removal; keep Workshop wiring."""
from pathlib import Path
import argparse
import subprocess
import xml.etree.ElementTree as ET


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    android = Path(__file__).resolve().parents[3]
    output = args.output.resolve()
    activity = (android / "app/src/main/java/dev/betterendfield/next/MainActivity.java").read_text(encoding="utf-8")
    layout = ET.parse(android / "app/src/main/res/layout/activity_main.xml")
    manifest = ET.parse(android / "app/src/main/AndroidManifest.xml")
    ns = "{http://schemas.android.com/apk/res/android}"
    ids = {node.get(ns + "id") for node in layout.iter()}
    assert "@+id/enhancement_section" in ids and "@+id/custom_model_section" in ids
    assert not any("ThirdParty" in node.get(ns + "name", "") for node in manifest.iter("activity"))
    workshop = (android / "app/src/main/kotlin/dev/betterendfield/next/WorkshopActivity.kt").read_text(encoding="utf-8")
    models = (android / "app/src/main/java/dev/betterendfield/next/BemInstallPage.java").read_text(encoding="utf-8")
    entry = next(a for a in manifest.iter("activity") if a.get(ns + "name") == ".WorkshopActivity")
    assert entry.get(ns + "exported") == "false"
    assert 'Text.of("创意工坊"), null, this::openWorkshop' in activity
    assert "WorkshopActivity.class" in activity and "WorkshopActivity.class" in models
    assert 'https://endfield.03250799.xyz/endfield/' in workshop and 'WORKSHOP_DIRECT_URL' not in activity
    assert "WebView(this)" in workshop and "addJavascriptInterface" not in workshop
    assert "Intent.CATEGORY_BROWSABLE" in workshop and 'openExternal(pageUri())' in workshop
    assert 'Text.of("无法打开创意工坊")' in workshop
    for drive in ("quark.cn", "baidu.com"):
        assert models.count("https://pan." + drive + "/s/") == 1
    render = models[models.index("private void render()"):models.index("state.submit(rows);")]
    settings, listing = render.split("packageRows(rows, busy);")
    assert 'new BemToggle("keep_local_copies"' in settings and "experimentRow(rows," not in listing
    for key in ("HOT_SWITCH", "COMPATIBILITY_MODE", "CLONE_SUPPORT", "RELEASE_RETIRED_RESOURCES", "FAST_LOADING", "SKIP_VALIDATION", "FORCE_APPLY"):
        assert f"BemInstaller.{key}," in settings
    pages = activity[activity.index("private static final int HOME_PAGE"):activity.index("private static final int VOICE_PACKAGE_PICK")]
    route = activity[activity.index("String requestedPage ="):activity.index("View bemContent =")]
    route = route.replace("getIntent().getStringExtra(EXTRA_PAGE)", "requested")
    route_source = r'''package dev.betterendfield.next;
        import android.os.Bundle;
        public class MainPageRouteHostTest {
            ''' + pages + r'''
            static int route(String requested,Bundle savedInstanceState){int currentPage;
        ''' + route + r'''
                return currentPage;
            }
            static void check(String request,Integer saved,int page){Bundle b=null;if(saved!=null){b=new Bundle();b.putInt("page",saved);}if(route(request,b)!=page)throw new AssertionError(request+"/"+saved);}
            public static void main(String[] args){
                check("third_party_modules",null,0);
                check("third_party_modules",2,2);
                check(null,6,0);
                check(null,5,5);
                check(null,-1,0);
                check(null,100,0);
                check("custom_model",null,3);
                check("enhancement",null,1);
                check("about",null,5);
                check(null,4,4);
                check(null,null,0);
                System.out.println("MainPageRouteHostTest: 11 removed-entry/restore route checks passed");
            }
        }'''
    sources = {
        "android/os/Bundle.java": "package android.os; import java.util.*; public class Bundle {private Map<String,Integer> v=new HashMap<>(); public void putInt(String k,int x){v.put(k,x);} public int getInt(String k,int d){return v.getOrDefault(k,d);}}",
        "dev/betterendfield/next/MainPageRouteHostTest.java": route_source,
    }
    files = []
    for name, content in sources.items():
        path = output / "src" / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8")
        files.append(str(path))
    classes = output / "classes"
    classes.mkdir(parents=True, exist_ok=True)
    subprocess.run(["javac", "-encoding", "UTF-8", "--release", "17", "-d", str(classes), *files], check=True)
    subprocess.run(["java", "-cp", str(classes), "dev.betterendfield.next.MainPageRouteHostTest"], check=True)
    print("Manifest/top-level tabs/workshop destination checks passed")


if __name__ == "__main__":
    main()
