"""Per-user install / uninstall for the packaged Firekeeper.exe (no admin needed).

  Firekeeper.exe --install     copy to %LOCALAPPDATA%\\Programs\\Firekeeper, add a Start
                               menu shortcut and an entry in Settings > Apps > Installed apps
  Firekeeper.exe --uninstall   remove all of that; asks separately before removing your
                               data (settings, vanilla snapshots, backups), default keep

Never touches the game folder or Vortex.
"""
import ctypes
import os
import shutil
import subprocess
import sys
import winreg

from . import __version__

APP = "Firekeeper"
LOCAL = os.environ.get("LOCALAPPDATA") or os.path.expanduser(r"~\AppData\Local")
INSTALL_DIR = os.path.join(LOCAL, "Programs", APP)
INSTALLED_EXE = os.path.join(INSTALL_DIR, APP + ".exe")
SHORTCUT = os.path.join(os.environ.get("APPDATA", ""), r"Microsoft\Windows\Start Menu\Programs", APP + ".lnk")
UNINSTALL_KEY = r"Software\Microsoft\Windows\CurrentVersion\Uninstall\Firekeeper"
DATA_DIR = os.path.join(LOCAL, APP)          # where the installed .exe keeps its data

MB_YESNO, MB_OK, MB_ICONQ, MB_ICONINFO, MB_ICONWARN, MB_DEF2 = 0x4, 0x0, 0x20, 0x40, 0x30, 0x100
IDYES = 6


def _box(text, flags):
    return ctypes.windll.user32.MessageBoxW(None, text, APP, flags | 0x10000)  # MB_SETFOREGROUND


def _ps(script):
    subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", script],
                   check=True, creationflags=0x08000000)  # CREATE_NO_WINDOW


def _q(s):
    return "'" + s.replace("'", "''") + "'"


def _running_from_install_dir():
    return os.path.normcase(os.path.dirname(os.path.abspath(sys.executable))) == os.path.normcase(INSTALL_DIR)


def install(quiet=False, source=None, ask_first=False):
    """Install `source` (default: this running .exe). The setup program passes the
    Firekeeper.exe it carries and ask_first=True."""
    if source is None:
        if not getattr(sys, "frozen", False):
            print("Build the .exe first (python packaging/build.py), then run: dist\\Firekeeper.exe --install")
            return 1
        if _running_from_install_dir():
            _box("Firekeeper is already installed here.", MB_OK | MB_ICONINFO)
            return 0
        source = sys.executable
    if ask_first:
        again = os.path.exists(INSTALLED_EXE)
        msg = (f"{'Update' if again else 'Install'} Firekeeper {__version__}?\n\n"
               f"It will be installed for your Windows user (no admin needed) in:\n{INSTALL_DIR}\n\n"
               "A Start menu shortcut is added, and you can uninstall it any time from "
               "Settings > Apps > Installed apps.")
        if _box(msg, MB_YESNO | MB_ICONQ) != IDYES:
            return 0
    os.makedirs(INSTALL_DIR, exist_ok=True)
    try:
        shutil.copy2(source, INSTALLED_EXE)
    except PermissionError:
        _box("Firekeeper is open. Close it and run the installer again.", MB_OK | MB_ICONWARN)
        return 1
    _ps(f"$s=(New-Object -ComObject WScript.Shell).CreateShortcut({_q(SHORTCUT)});"
        f"$s.TargetPath={_q(INSTALLED_EXE)};$s.WorkingDirectory={_q(INSTALL_DIR)};"
        f"$s.IconLocation={_q(INSTALLED_EXE + ',0')};$s.Description='Param editor and mod merger';$s.Save()")
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, UNINSTALL_KEY) as k:
        vals = {
            "DisplayName": APP,
            "DisplayVersion": __version__,
            "Publisher": APP,
            "DisplayIcon": INSTALLED_EXE,
            "InstallLocation": INSTALL_DIR,
            "UninstallString": f'"{INSTALLED_EXE}" --uninstall',
        }
        for name, v in vals.items():
            winreg.SetValueEx(k, name, 0, winreg.REG_SZ, v)
        winreg.SetValueEx(k, "EstimatedSize", 0, winreg.REG_DWORD, os.path.getsize(INSTALLED_EXE) // 1024)
        winreg.SetValueEx(k, "NoModify", 0, winreg.REG_DWORD, 1)
        winreg.SetValueEx(k, "NoRepair", 0, winreg.REG_DWORD, 1)
    if not quiet and _box(f"Firekeeper {__version__} is installed.\n\nIt's in the Start menu, and you can "
                          "uninstall it from Settings > Apps > Installed apps.\n\nOpen it now?",
                          MB_YESNO | MB_ICONINFO) == IDYES:
        subprocess.Popen([INSTALLED_EXE], cwd=INSTALL_DIR)
    return 0


def uninstall():
    if _box("Uninstall Firekeeper?\n\nThis removes the program, its Start menu shortcut and its "
            "entry in Installed apps. Your game and Vortex files are not touched.",
            MB_YESNO | MB_ICONQ) != IDYES:
        return 0
    remove_data = False
    if os.path.isdir(DATA_DIR):
        remove_data = _box(
            f"Also delete Firekeeper's data?\n\n{DATA_DIR}\n\nIt holds your settings, the vanilla "
            "snapshots, and the backups of game/mod files Firekeeper overwrote. Deleting it can't be "
            "undone.\n\nChoose No to keep it (recommended).",
            MB_YESNO | MB_ICONWARN | MB_DEF2) == IDYES
    try:
        os.remove(SHORTCUT)
    except FileNotFoundError:
        pass
    try:
        winreg.DeleteKey(winreg.HKEY_CURRENT_USER, UNINSTALL_KEY)
    except FileNotFoundError:
        pass
    targets = [INSTALL_DIR] + ([DATA_DIR] if remove_data else [])
    if _running_from_install_dir():
        # A running .exe can't delete itself: a hidden helper waits for this process to exit.
        rm = " & ".join(f'rmdir /s /q "{t}"' for t in targets)
        subprocess.Popen(f'cmd /c ping -n 3 127.0.0.1 >nul & {rm}',
                         creationflags=0x08000000, cwd=os.environ.get("TEMP", "C:\\"))
    else:
        for t in targets:
            shutil.rmtree(t, ignore_errors=True)
    _box("Firekeeper was uninstalled." + ("" if remove_data else f"\n\nYour data was kept in:\n{DATA_DIR}"),
         MB_OK | MB_ICONINFO)
    return 0
