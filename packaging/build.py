"""Build dist/Firekeeper.exe and dist/Firekeeper-Setup.exe.  Run:  python packaging/build.py"""
import os
import subprocess
import sys

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
here = os.path.join(root, "packaging")
dist = os.path.join(root, "dist")
icon = os.path.join(here, "firekeeper.ico")


def pyinstaller(name, script, *extra):
    subprocess.check_call([
        sys.executable, "-m", "PyInstaller", "--noconfirm", "--clean", "--onefile", "--windowed",
        "--name", name, "--icon", icon,
        "--distpath", dist,
        "--workpath", os.path.join(root, "build", name),
        "--specpath", os.path.join(root, "build"),
        "--paths", root,
        *extra, script,
    ], cwd=root)


subprocess.check_call([sys.executable, os.path.join(here, "make_icon.py")])
# 1. the app
pyinstaller("Firekeeper", os.path.join(root, "Firekeeper.pyw"),
            "--add-data", os.path.join(root, "firekeeper", "web") + os.pathsep + "firekeeper/web")
# 2. the setup program, carrying the app
pyinstaller("Firekeeper-Setup", os.path.join(here, "setup_main.py"),
            "--add-data", os.path.join(dist, "Firekeeper.exe") + os.pathsep + "payload",
            "--exclude-module", "webview", "--exclude-module", "clr_loader", "--exclude-module", "pythonnet")
for n in ("Firekeeper.exe", "Firekeeper-Setup.exe"):
    p = os.path.join(dist, n)
    print(f"Built {p} ({os.path.getsize(p) / 1e6:.1f} MB)")
