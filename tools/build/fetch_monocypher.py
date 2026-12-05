"""Check out the pinned Monocypher revision: the updater's Ed25519 signature check (docs/plans/launcher/LINUX_RELEASE_PLAN.md, Phase 3)."""
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "ps2recomp"))
from build_tools import checkout  # noqa: E402


def main():
    lock = json.loads((ROOT / "config" / "monocypher.lock.json").read_text(encoding="utf-8"))
    print(checkout("monocypher", lock["monocypher"]).relative_to(ROOT).as_posix())


if __name__ == "__main__":
    main()
