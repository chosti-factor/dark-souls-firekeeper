"""Entry point of Firekeeper-Setup.exe: carries Firekeeper.exe and installs it."""
import os
import sys

from firekeeper import installer

here = getattr(sys, "_MEIPASS", os.path.dirname(os.path.abspath(__file__)))
payload = os.path.join(here, "payload", "Firekeeper.exe")
if "--uninstall" in sys.argv:
    raise SystemExit(installer.uninstall())
raise SystemExit(installer.install(source=payload, ask_first="--quiet" not in sys.argv,
                                   quiet="--quiet" in sys.argv))
