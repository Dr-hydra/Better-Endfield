"""Extract one release from the repository changelog for GitHub or local staging."""
import argparse
from pathlib import Path
import re
import sys

CHANGELOG = Path(__file__).resolve().parents[2] / "CHANGELOG.md"


def release_notes(markdown: str, version: str) -> str:
    version = version.removeprefix("v")
    heading = re.compile(r"^##[ \t]+" + re.escape(version) + r"(?=[ \t（(]|$)")
    # A subheading or a sample inside a fenced block belongs to the current release.
    matches = []
    start = None
    fence = None
    lines = markdown.splitlines()
    for index, line in enumerate(lines):
        if fence:
            if line.strip().startswith(fence) and not line.strip().strip(fence[0]):
                fence = None
            continue
        marker = re.match(r"^ {0,3}(`{3,}|~{3,})", line)
        if marker:
            fence = marker.group(1)
        elif re.match(r"^##[ \t]+", line):
            if start is not None:
                matches.append("\n".join(lines[start:index]).strip())
            start = index + 1 if heading.match(line) else None
    if start is not None:
        matches.append("\n".join(lines[start:]).strip())
    if len(matches) != 1 or not matches[0]:
        raise ValueError(f"Expected one nonempty section for {version} in CHANGELOG.md")
    return matches[0] + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version", help="Version or tag, e.g. 4.4.6 or v4.4.6")
    parser.add_argument("--output", type=Path, help="Write UTF-8 Markdown instead of stdout")
    args = parser.parse_args()
    try:
        body = release_notes(CHANGELOG.read_text(encoding="utf-8-sig"), args.version)
    except ValueError as error:
        parser.error(str(error))
    if args.output:
        args.output.write_text(body, encoding="utf-8")
    else:
        sys.stdout.write(body)


if __name__ == "__main__":
    main()
