# [CUSTOM] Builds the installer's payload: the whole application, zipped, with a fresh
# package-manifest.json so the uninstaller knows exactly which files belong to Atrium and may
# remove them (and which ones it must leave alone).
import hashlib
import json
import os
import shutil
import sys
import zipfile

SOURCE = os.path.join(
    os.environ.get("LOCALAPPDATA", os.path.expanduser("~")), "Programs", "Atrium"
)
STAGE = r"C:\Users\Administrator\AppData\Local\Temp\atrium-payload"
OUT_ZIP = r"C:\atrium_src\setup\payload.zip"
VERSION = "3.1.0"


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def main():
    if not os.path.isdir(SOURCE):
        print("source folder missing:", SOURCE)
        return 1

    if os.path.isdir(STAGE):
        shutil.rmtree(STAGE)
    shutil.copytree(SOURCE, STAGE, ignore=shutil.ignore_patterns("*.pdb"))

    # The manifest lists what the distribution owns, itself excepted.
    entries = []
    for root, _dirs, files in os.walk(STAGE):
        for name in files:
            full = os.path.join(root, name)
            relative = os.path.relpath(full, STAGE).replace("/", "\\")
            if relative.lower() == "package-manifest.json":
                continue
            entries.append({"path": relative, "sha256": sha256(full)})
    entries.sort(key=lambda item: item["path"].lower())

    manifest = {"schema": 1, "version": VERSION, "files": entries}
    manifest_text = json.dumps(manifest, ensure_ascii=False, indent=1)
    # The installed copy keeps the same manifest, so the uninstaller knows the file list both on
    # this machine and on any machine the installer puts it on.
    with open(os.path.join(STAGE, "package-manifest.json"), "w", encoding="utf-8", newline="\n") as handle:
        handle.write(manifest_text)
    with open(os.path.join(SOURCE, "package-manifest.json"), "w", encoding="utf-8", newline="\n") as handle:
        handle.write(manifest_text)

    if os.path.exists(OUT_ZIP):
        os.remove(OUT_ZIP)
    with zipfile.ZipFile(OUT_ZIP, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for root, _dirs, files in os.walk(STAGE):
            for name in files:
                full = os.path.join(root, name)
                relative = os.path.relpath(full, STAGE).replace("\\", "/")
                archive.write(full, relative)

    print("manifest files:", len(entries))
    print("payload:", OUT_ZIP, round(os.path.getsize(OUT_ZIP) / 1048576, 1), "MB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
