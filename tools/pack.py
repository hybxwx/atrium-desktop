import hashlib, json, os, zipfile, shutil
S = r"C:\atrium_src\dist-publish\Atrium"
O = r"C:\atrium_src\setup\payload.zip"
V = "3.2.0"
dst = os.path.join(S, "Settings")
if os.path.isdir(dst):
    shutil.rmtree(dst)
shutil.copytree(r"C:\atrium_src\dist-publish\Settings", dst)
# Always take the freshly built core exe, otherwise a core-only change never reaches the package.
shutil.copy2(r"C:\atrium_src\native\build\win-x64-ninja\Atrium.exe", os.path.join(S, "Atrium.exe"))
# Same for locales: translations are edited in the source tree, so a stale staging copy would
# ship old words (e.g. "About" -> "约") no matter how many times the settings DLL is rebuilt.
loc = os.path.join(S, "locales")
if os.path.isdir(loc):
    shutil.rmtree(loc)
shutil.copytree(r"C:\atrium_src\locales", loc)

def sha(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for c in iter(lambda: f.read(1 << 20), b""):
            h.update(c)
    return h.hexdigest()

entries = []
for root, _, files in os.walk(S):
    for n in files:
        full = os.path.join(root, n)
        rel = os.path.relpath(full, S).replace("/", "\\")
        if rel.lower() != "package-manifest.json":
            entries.append({"path": rel, "sha256": sha(full)})
entries.sort(key=lambda e: e["path"].lower())
with open(os.path.join(S, "package-manifest.json"), "w", encoding="utf-8") as f:
    f.write(json.dumps({"schema": 1, "version": V, "files": entries}, ensure_ascii=False, indent=1))
with zipfile.ZipFile(O, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
    for root, _, files in os.walk(S):
        for n in files:
            full = os.path.join(root, n)
            z.write(full, os.path.relpath(full, S).replace("/", "\\"))
print("payload", os.path.getsize(O), len(entries))
