"""Where Firekeeper keeps its own files.

From source: the project folder (settings.json, data/, backups/ beside the code).
As an installed .exe: %LOCALAPPDATA%\\Firekeeper, so the program folder stays read-only
and reinstalling never touches your settings, snapshots or backups.
"""
import os
import sys

FROZEN = getattr(sys, "frozen", False)

if FROZEN:
    USER_ROOT = os.path.join(os.environ.get("LOCALAPPDATA") or os.path.expanduser("~"), "Firekeeper")
else:
    USER_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

os.makedirs(USER_ROOT, exist_ok=True)
