"""Exercise the production launcher, restore and workshop policies on the host JVM."""
import argparse
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if args.output:
        args.output.mkdir(parents=True, exist_ok=True)
    src = Path(__file__).resolve().parents[1]
    package = Path("java/dev/betterendfield/next")
    sources = [src / "main" / package / f"{name}.java" for name in ("MainPageRoute", "WorkshopLinks", "FeatureSearch")]
    sources.append(src / "test" / package / "FeatureSearchTest.java")
    with tempfile.TemporaryDirectory(dir=args.output) as classes:
        subprocess.run(["javac", "-encoding", "UTF-8", "--release", "17", "-d", classes, *sources], check=True)
        subprocess.run(["java", "-cp", classes, "dev.betterendfield.next.FeatureSearchTest"], check=True)


if __name__ == "__main__":
    main()
