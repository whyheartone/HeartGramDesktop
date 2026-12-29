"""Offline portable tests. Optionally pass a small executable calling Runtime::Ensure
and returning 0 on success, 42 on failure. Never pass the actual Telegram client.
"""
import sys
from pathlib import Path

# Avoid shadowing stdlib typing with heartgram-tools/typing.py.
sys.path.pop(0)
import os
import subprocess
import tempfile
import zipfile

PACK = Path(__file__).with_name("make_portable.py").resolve()


def check(directory, harness=None):
    release = directory / "release"
    exe = release / "client.exe"
    out = directory / "HeartGram.exe"
    files = {
        "python/python.exe": b"test interpreter",
        "python/extera/plugin_analyzer.py": b"print(1)",
        "python/python311.dll": b"test dll",
        "python/python311.zip": b"stdlib",
        "python/extera/extera_host.py": b"print(42)",
        "python/extera/empty.py": b"",
        "python/Lib/site-packages/sdk.py": b"test",
        "python/bytecode_only.pyc": b"no matching source",
        "modules/x64/example.dll": b"test module",
    }
    for name, data in files.items():
        path = release / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    cache = release / "python/extera/__pycache__"
    cache.mkdir()
    (cache / "extera_host.cpython-311.pyc").write_bytes(b"cache")
    (release / "python/.runtime_sig").write_bytes(b"old")
    exe.write_bytes(harness.read_bytes() if harness else b"MZ test")

    def pack(*args, fail=False):
        result = subprocess.run([sys.executable, "-B", PACK, exe, out, *args],
                                capture_output=True)
        assert bool(result.returncode) == fail, result.stderr

    pack()
    first = out.read_bytes()
    assert first.startswith(exe.read_bytes())
    for name in files:
        os.utime(release / name, (1700000000, 1700000000))
    pack()
    assert out.read_bytes() == first
    with zipfile.ZipFile(out) as archive:
        assert not archive.comment and archive.testzip() is None
        assert {k: archive.read(k) for k in archive.namelist()} == files
    pack("--lite")
    assert out.read_bytes().endswith(b"HEARTGRAM-LITE-BUILD")
    for key in ("python/python.exe", "python/extera/plugin_analyzer.py", "python/python311.zip"):
        (release / key).unlink()
        pack(fail=True)
        (release / key).write_bytes(files[key])
    assert out.read_bytes().endswith(b"HEARTGRAM-LITE-BUILD")
    if not harness:
        return

    def run(code=0):
        result = subprocess.run([out], cwd=directory, timeout=15)
        assert result.returncode == code, result.returncode

    run()
    marker = directory / "python/.runtime_sig"
    signature = marker.read_bytes()
    assert signature and signature != b"old"
    for name, data in files.items():
        assert (directory / name).read_bytes() == data
    dll = directory / "python/python311.dll"
    stamp = dll.stat().st_mtime_ns
    (directory / "python/extera/extera_host.py").unlink()
    (directory / "python/extera/plugin_analyzer.py").unlink()
    (directory / "python/python.exe").unlink()
    (directory / "python/python311.zip").write_bytes(b"")
    (directory / "modules/x64/example.dll").unlink()
    run()
    for name, data in files.items():
        assert (directory / name).read_bytes() == data
    assert dll.stat().st_mtime_ns == stamp and marker.read_bytes() == signature
    # Keep a known good file when the incoming entry has a bad CRC.
    name = "python/python311.dll"
    dll.write_bytes(b"old")
    damaged = bytearray(first)
    offset = damaged.rindex(
        b"PK\x01\x02", 0, damaged.rindex(name.encode()))
    damaged[offset + 16] ^= 1
    out.write_bytes(damaged)
    run(42)
    assert dll.read_bytes() == b"old" and not marker.exists()
    out.write_bytes(first)
    run()
    assert dll.read_bytes() == files[name] and marker.read_bytes() == signature


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="hg-portable-") as tmp:
        check(Path(tmp), Path(sys.argv[1]) if len(sys.argv) > 1 else None)
    print("Portable package tests passed", "with Qt extractor" if len(sys.argv) > 1 else "")
