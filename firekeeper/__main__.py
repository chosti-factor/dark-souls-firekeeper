import argparse

from .server import run

ap = argparse.ArgumentParser(prog="firekeeper", description="Firekeeper param editor and mod merger")
ap.add_argument("--port", type=int, help="port to listen on (default 8642)")
ap.add_argument("--no-browser", action="store_true", help="don't open a browser window")
a = ap.parse_args()
run(open_browser=not a.no_browser, port=a.port)
