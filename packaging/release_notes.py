"""Print CHANGELOG.md's section for a version (used by the release workflow)."""
import os
import re
import sys

version = sys.argv[1]
text = open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "CHANGELOG.md"),
            encoding="utf8").read()
m = re.search(rf"^## {re.escape(version)}\b.*?$\n(.*?)(?=^## |\Z)", text, re.M | re.S)
print(m.group(1).strip() if m else f"Firekeeper {version}")
