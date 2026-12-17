# Double-click to start Firekeeper (no console window).
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from firekeeper.desktop import main  # noqa: E402

main()
