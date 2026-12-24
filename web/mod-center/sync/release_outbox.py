"""Installed beside the private signing service. No access to cloud credentials."""
import os
from pathlib import Path
import re
import shutil
import tempfile
import time


def queue_drive_release(tag: str, session: Path, names: list[str], work: Path) -> str:
    """Hand published assets to the isolated drive worker without delaying GitHub."""
    if os.environ.get("BE_RELEASE_DRIVE", "0") != "1":
        return "disabled"
    outbox = work / "drive-outbox"
    try:
        outbox.mkdir(exist_ok=True)
        # The inbox and outbox share one filesystem. Only a completed directory
        # becomes visible to the reader, which never mounts the inbox or keys.
        with tempfile.TemporaryDirectory(dir=work) as tmp:
            ready = Path(tmp) / "ready"
            ready.mkdir(mode=0o755)
            for name in names:
                path = session / name
                if not name or name.startswith(".") or Path(name).name != name or "\\" in name or path.is_symlink() or not path.is_file():
                    raise ValueError("invalid release asset")
                os.link(path, ready / name)
                (ready / name).chmod(0o644)
            ready.rename(outbox / f"{tag}-{time.time_ns()}")
    except Exception as error:
        print("Drive handoff failed:", type(error).__name__, flush=True)
        return "failed"
    # Bound spool usage even when no drive account is authorized yet.
    try:
        cutoff = time.time() - 30 * 86400
        for batch in outbox.iterdir():
            if re.fullmatch(r"v\d+\.\d+\.\d+-\d+", batch.name) and batch.stat().st_mtime < cutoff:
                shutil.rmtree(batch)
    except OSError:
        print("Drive spool cleanup deferred", flush=True)
    return "queued"
