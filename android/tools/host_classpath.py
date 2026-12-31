"""Resolve Android host JVM dependencies locally, without modifying the Gradle cache."""
import argparse
import os
from pathlib import Path
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
CACHE = Path(os.environ.get("GRADLE_USER_HOME", Path.home() / ".gradle")) / "caches/modules-2/files-2.1"
ARCHIVE = (
    ("org.apache.commons", "commons-compress", "1.28.0"),
    ("commons-io", "commons-io", "2.20.0"),
    ("org.apache.commons", "commons-lang3", "3.18.0"),
    ("commons-codec", "commons-codec", "1.19.0"),
)


def classpath(*, archive=False, xz=False, json=False, directory=None, json_jar=None, download=None):
    coordinates = list(ARCHIVE) if archive else []
    if xz:
        coordinates.append(("org.tukaani", "xz", "1.10"))
    if json:
        coordinates.append(("org.json", "json", "20240303"))
    result = []
    for group, artifact, version in coordinates:
        name = f"{artifact}-{version}.jar"
        jar = None
        if artifact == "json" and (json_jar or os.environ.get("BE_ANDROID_JSON_JAR")):
            jar = Path(json_jar or os.environ["BE_ANDROID_JSON_JAR"])
            if not jar.is_file():
                raise FileNotFoundError(jar)
        if not jar and directory:
            jar = next(iter(sorted(directory.glob(f"{artifact}-[0-9]*.jar"), reverse=True)), None)
        if not jar:
            jar = next((CACHE / group / artifact / version).glob("*/" + name), None)
        if not jar:
            for folder in (ROOT / "toolchains/testing/android",
                           *sorted((ROOT / "artifacts").glob("release-*/jvm-dependencies"), reverse=True)):
                jar = next(iter(sorted(folder.glob("json-*.jar" if artifact == "json" else name), reverse=True)), None)
                if jar:
                    break
        if not jar and download:
            jar = download / name
            path = "/".join((group.replace(".", "/"), artifact, version, name))
            urllib.request.urlretrieve("https://repo.maven.apache.org/maven2/" + path, jar)
        if not jar:
            raise FileNotFoundError(f"Missing {name}. Provide the dependency directory or populate the Gradle cache.")
        result.append(str(jar.resolve()))
    return os.pathsep.join(result)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", action="store_true")
    parser.add_argument("--xz", action="store_true")
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--directory", type=Path)
    parser.add_argument("--service", action="store_true")
    args = vars(parser.parse_args())
    if args.pop("service"):
        root = CACHE.parents[1]
        jars = list(root.glob("*/transforms/*/*/transformed/service-102.0.0-api.jar"))
        if not jars:
            parser.error("Compile the Android debug app or supply -ServiceJar.")
        print(max(jars, key=lambda jar: jar.stat().st_mtime))
    else:
        print(classpath(**args))
