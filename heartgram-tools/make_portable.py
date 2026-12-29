"""Builds a single-file portable HeartGram: the exe with a zip appended that
holds the python runtime and the modules folder. The client unpacks them next
to itself on the first start (extera/extera_runtime.cpp).

    python make_portable.py <HeartGram.exe> <out.exe> [--lite]

The lite marker is the zip comment, so it is the last thing in the file.
"""
import os
import sys

# Avoid shadowing stdlib typing with heartgram-tools/typing.py.
if sys.path and os.path.abspath(sys.path[0]) == os.path.dirname(os.path.abspath(__file__)):
    sys.path.pop(0)

import io
import shutil
import zipfile

LITE_MARKER = b"HEARTGRAM-LITE-BUILD"


def package(exe, out, lite=False):
    release = os.path.dirname(os.path.abspath(exe))
    if os.path.normcase(os.path.abspath(exe)) == os.path.normcase(os.path.abspath(out)):
        raise ValueError("Portable output must differ from the input executable")
    required = ("python/python.exe", "python/python311.dll", "python/python311.zip",
                "python/extera/extera_host.py", "python/extera/plugin_analyzer.py")
    for name in required:
        if not os.path.isfile(os.path.join(release, name)):
            raise FileNotFoundError(name)
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w", allowZip64=False) as archive:
        for folder in ("python", "modules"):
            root = os.path.join(release, folder)
            for base, dirs, files in os.walk(root):
                dirs.sort()
                # Embedded Python uses write_bytecode=0. Never ship pip's local caches.
                if folder == "python" and "__pycache__" in dirs:
                    dirs.remove("__pycache__")
                for name in sorted(files):
                    path = os.path.join(base, name)
                    arcname = os.path.relpath(path, release).replace(os.sep, "/")
                    if arcname == "python/.runtime_sig":
                        continue
                    # The runtime inflater needs a non-empty output buffer.
                    method = zipfile.ZIP_DEFLATED if os.path.getsize(path) else zipfile.ZIP_STORED
                    # Fixed metadata keeps the central directory identical across builds.
                    entry = zipfile.ZipInfo(arcname)
                    with open(path, "rb") as source:
                        archive.writestr(entry, source.read(), compress_type=method, compresslevel=9)
        if lite:
            archive.comment = LITE_MARKER
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(exe, "rb") as source, open(out, "wb") as target:
        shutil.copyfileobj(source, target, 1 << 20)
        target.write(buffer.getbuffer())
    with zipfile.ZipFile(out) as packaged:
        for name in required:
            packaged.getinfo(name)
        bad = packaged.testzip()
        if bad:
            raise ValueError(f"Corrupt portable entry: {bad}")
    print(f"{out}: client {os.path.getsize(exe):,} + runtime {buffer.tell():,}"
          f" = {os.path.getsize(out):,} bytes", "lite" if lite else "full")


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    package(*args, lite="--lite" in sys.argv)
