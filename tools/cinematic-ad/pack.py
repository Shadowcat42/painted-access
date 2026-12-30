"""Build a standalone companion from a local E33_CinematicAD narration pack."""
import hashlib
from pathlib import Path
import re
import sys
from zipfile import ZipFile

MOD = Path(__file__).resolve().parent / "E33_CinematicAD"


def package(source, output):
    # Never recurse through a game installation. The cue sheet is the allowlist.
    sheet = (MOD / "Scripts/manifest.lua").read_text(encoding="utf-8")
    files = set(re.findall(r'file = "(audio/[a-zA-Z0-9_/-]+\.ogg)"', sheet))
    if len(files) != 1996 or any("//" in name for name in files):
        raise ValueError("Unexpected cue sheet. Run the manifest tests first.")
    files.update({"audio/ui/extended_on.ogg", "audio/ui/extended_off.ogg"})
    helper = "bin/e33_ad_player.exe"
    digest = hashlib.sha256((source / helper).read_bytes()).hexdigest().upper()
    if digest not in (MOD / "Start-Descriptions.ps1").read_text(encoding="ascii"):
        raise ValueError("Player does not match this version of the audio pack.")
    for name in sorted(files):
        with (source / name).open("rb") as f:
            if f.read(4) != b"OggS":
                raise ValueError(f"Invalid recording: {name}")
    scripts = ("Scripts/main.lua", "Scripts/config.lua", "Scripts/manifest.lua",
               "enabled.txt", "Start descriptions.cmd", "Start-Descriptions.ps1")
    with ZipFile(output, "x") as archive:
        for folder, names in [(MOD, scripts), (source, sorted(files | {helper}))]:
            for name in names:
                archive.write(folder / name, f"E33_CinematicAD/{name}")
        archive.write(MOD.parent / "README.md", "Read me.txt")
    print(f"Packed {len(files)-2} recordings and two status sounds into {output}")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("Usage: python pack.py <path to E33_CinematicAD with audio and bin> <new zip file>")
    package(Path(sys.argv[1]), Path(sys.argv[2]))
