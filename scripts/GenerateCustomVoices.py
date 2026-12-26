"""Generate one custom voice list from the archive entries and playable short events."""
from __future__ import annotations

import argparse
import csv
import io
import json
import re
from collections import defaultdict
from pathlib import Path, PurePosixPath

from GenerateResourceManifests import wwise_id
from workspace_config import load_workspace, write_if_changed

FILE = "custom-voices.json"
KIND = "betterendfield-custom-voices"


def read(path: Path) -> dict:
    return json.loads(path.read_text(encoding="utf-8-sig"))


def short_events(catalog: dict):
    # A source may be used by two events (e.g. jump and throw). Replacing
    # that media globally would change both, even if only one was selected.
    owners = defaultdict(set)
    voices = set()
    for group in catalog["catalogs"]:
        char = group["characterId"]
        if char == "*":
            continue
        targets = defaultdict(set)
        for name, ids in group.get("voiceSources", {}).items():
            if not name.startswith(char + "_"):
                continue  # skip signed row-key aliases
            voices.add((char, name))
            for media in ids:
                targets[media].add(name)
        routes = group["routes"]
        for i in range(0, len(routes), 3):
            lang, source, target = routes[i:i + 3]
            owners[lang, source].update(targets[target])
    shared = {name for ids in owners.values() if len(ids) > 1 for name in ids}
    return sorted(voices), shared


def short_title(suffix: str):
    # Short events have no archive title. Keep the original ID alongside
    # these descriptive labels so an author can always identify the variant.
    words = {
        "action": "动作", "dash": "冲刺", "start": "开始", "dodge": "闪避",
        "jump": "跳跃", "nor": "普通", "running": "跑动", "land": "落地",
        "high": "高处", "ride": "骑乘", "end": "结束", "satrt": "开始",
        "slap": "拍打", "throw": "投掷", "combat": "战斗", "attack": "攻击",
        "attackrg": "远程攻击", "fall": "下落", "last": "末段", "hurt": "受击",
        "heavy": "重", "light": "轻", "skill": "技能", "comb": "连携",
        "sec": "二段", "extra": "追加", "impact": "冲击", "lastcasting": "末段施放",
        "strike": "打击", "trd": "三段", "norend": "普通结束", "norlower": "普通低段",
        "norlowerend": "普通低段结束", "ultshoot": "终结技射击", "ult": "终结技",
        "release": "释放", "explocomm": "探索", "switch": "切换",
        "idlespecial": "特殊待机", "react": "反应", "relax": "放松",
    }
    tokens = [t for t in suffix.split("_") if t != "sv"]
    def translate(match):
        return words.get(match[0], match[0])
    return (" · ".join(re.sub("[a-z]+", translate, t) for t in tokens),
            " ".join(tokens).replace("satrt", "start").title())


def build(tables: Path, game: str, catalog: dict, metadata_tables: Path | None = None) -> dict:
    # Device snapshots can omit profile and localization tables. Always resolve
    # paths, speakers, codecs and row IDs from the target platform's AudioDialog.
    def metadata(name: str) -> Path:
        local = tables / name
        return local if local.is_file() or metadata_tables is None else metadata_tables / name

    characters = read(metadata("CharacterTable.json"))
    lines = {}
    audio = read(tables / "AudioDialog.json")
    for key, row in audio.items():
        path = row.get("path", "").replace("\\", "/").lower()
        if not path.endswith(".wem") or "/characters/" not in path:
            continue
        voice = PurePosixPath(path).stem
        lines[voice] = None if voice in lines else (int(key), row, path)

    def localization(language):
        path = metadata(f"I18nTextTable_{language}.json")
        return read(path) if path.is_file() else {}

    zh, en = localization("CN"), localization("EN")
    items = {}
    seen = set()
    for char, info in sorted(characters.items()):
        for entry in info.get("profileVoice", []):
            voice = entry["voId"].lower()
            source = lines.get(voice)
            if not source or voice in seen or entry["charId"] != char:
                raise ValueError(f"Missing or ambiguous profile voice {char}/{voice}")
            key, row, path = source
            if (row["speakerChannel"].lower() != char or
                    not re.fullmatch(r"v[0-9a-z]+/characters/" + re.escape(char + "/" + voice) + r"\.wem", path)):
                raise ValueError(f"Profile speaker/path mismatch for {char}/{voice}")
            seen.add(voice)
            title = entry.get("voiceTitle") or {}
            text_id = str(title.get("id"))
            items.setdefault(char, {})[voice] = {
                "voiceIndex": entry["voiceIndex"],
                "title": zh.get(text_id) or title.get("text") or voice,
                "titleEn": en.get(text_id) or voice,
                "audioDialogKey": key, "path": path, "codec": row["codec"],
            }
    voices, shared = short_events(catalog)
    configs = metadata("AudioDialogConfigs.json")
    event = read(configs).get("defaultWwiseEvent") if configs.is_file() else None
    for char, voice in voices:
        key = wwise_id(voice)
        signed = key - (1 << 32) if key >= 1 << 31 else key
        row = audio.get(str(signed))
        if not row or row["path"].lower() != voice or row["speakerChannel"].lower() != char:
            raise ValueError(f"Short voice does not match the audio table: {char}/{voice}")
        title, title_en = short_title(voice[len(char) + 1:])
        entry = {"title": title, "titleEn": title_en, "audioDialogKey": signed, "codec": row["codec"]}
        if voice in shared and event:
            entry.update(path=voice, externalEventId=wwise_id(event))
        items.setdefault(char, {})[voice] = entry
    return dict(schemaVersion=1, kind=KIND, gameVersion=game, characters=items)


def generate(tables: Path, game: str, catalog: Path, output: Path, metadata_tables: Path | None = None) -> dict:
    index = build(tables, game, read(catalog), metadata_tables)
    write_if_changed(output, json.dumps(index, ensure_ascii=False, separators=(",", ":")) + "\n")
    return index


def for_core(ws, platform: str, game: str, source: dict, catalog: Path) -> Path | None:
    tables = ws.path("resource_update.table_root") if game == ws.get("game.version") else None
    fallback = None
    output = ws.path("resource_update.outputs.voice_index").with_name(FILE)
    if platform == "android":
        # Android's media index and its custom list travel together, including
        # when CI has restored them from a core ZIP without the source tables.
        output = catalog.with_name(FILE)
        fallback, tables = tables, None
        snapshot = source.get("inputSnapshot")
        if ws.get("game.platform") == "Android":
            snapshot = ws.path("resource_update.input_root", "input-snapshot.json")
        if snapshot and (ws.root / snapshot).is_file():
            path = ws.root / snapshot
            header = read(path)
            if header.get("platform") == "Android" and header.get("gameVersion") == game:
                tables = path.parent / "Table"

    if tables and (tables / "AudioDialog.json").is_file() and any(
            folder and (folder / "CharacterTable.json").is_file() for folder in (tables, fallback)):
        index = generate(tables, game, catalog, output, fallback)
    elif output.is_file():
        index = read(output)
    else:
        return None
    if index.get("kind") == KIND and index.get("gameVersion") == game and index.get("characters"):
        return output
    return None


def write_listing(index: dict, listing: Path):
    if index.get("kind") != KIND or index.get("schemaVersion") != 1:
        raise ValueError("Expected a unified custom voice index")
    buffer = io.StringIO(newline="")
    writer = csv.writer(buffer)
    names = read(Path(__file__).resolve().parents[1] / "ui/BetterEndfieldNext.Core/Assets/model/character-names.json")
    writer.writerow(["characterId", "characterName", "title", "titleEn", "voiceId"])
    for char, entries in index["characters"].items():
        for voice, row in entries.items():
            writer.writerow([char, names.get(char, char), row["title"], row["titleEn"], voice])
    write_if_changed(listing, buffer.getvalue().encode("utf-8-sig"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workspace-config", type=Path)
    parser.add_argument("--tables", type=Path)
    parser.add_argument("--metadata-tables", type=Path,
                        help="Same-version fallback for missing profile, title and event metadata only")
    parser.add_argument("--voice-index", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--from-index", type=Path, help="Export a CSV from a core pack custom-voices.json")
    parser.add_argument("--csv", type=Path, help="Optional bilingual creator reference")
    args = parser.parse_args()
    ws = load_workspace(args.workspace_config)
    if args.from_index:
        if not args.csv:
            parser.error("--from-index needs --csv")
        result = read(args.from_index)
    else:
        target = args.output or ws.path("resource_update.outputs.voice_index").with_name(FILE)
        result = generate(args.tables or ws.path("resource_update.table_root"),
                          ws.get("game.version"), args.voice_index or ws.path("resource_update.outputs.voice_index"),
                          target, args.metadata_tables)
    if args.csv:
        write_listing(result, args.csv)
    entries = result["characters"]
    print(f"{len(entries)} characters, {sum(map(len, entries.values()))} voices")
