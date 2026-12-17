"""Run Firekeeper as a desktop app.

Preferred: a native window via pywebview (uses Windows' built-in WebView2).
Fallback while pywebview isn't installed: Edge in app mode (a window without
browser chrome), then the default browser.
"""
import os
import shutil
import socket
import subprocess
import threading
from http.server import ThreadingHTTPServer

from .server import App, make_handler

TITLE = "Firekeeper"


def _free_port(preferred):
    for port in (preferred, 0):
        with socket.socket() as s:
            try:
                s.bind(("127.0.0.1", port))
                return s.getsockname()[1]
            except OSError:
                continue
    raise OSError("No free port")


def _edge():
    for p in [shutil.which("msedge"),
              os.path.expandvars(r"%ProgramFiles(x86)%\Microsoft\Edge\Application\msedge.exe"),
              os.path.expandvars(r"%ProgramFiles%\Microsoft\Edge\Application\msedge.exe")]:
        if p and os.path.exists(p):
            return p
    return None


def main():
    import sys
    if "--install" in sys.argv or "--uninstall" in sys.argv:
        from . import installer
        if "--uninstall" in sys.argv:
            raise SystemExit(installer.uninstall())
        raise SystemExit(installer.install(quiet="--quiet" in sys.argv))
    app = App()
    port = _free_port(app.settings.get("port", 8642))
    srv = ThreadingHTTPServer(("127.0.0.1", port), make_handler(app))
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    url = f"http://127.0.0.1:{port}/"
    print("Firekeeper serving", url, flush=True)
    try:
        import webview  # pywebview
    except ImportError:
        webview = None
    if webview is not None:
        webview.create_window(TITLE, url, width=1500, height=920, min_size=(1100, 650),
                              background_color="#121110")
        webview.start()
        srv.shutdown()
        return
    edge = _edge()
    if edge:
        profile = os.path.join(os.environ.get("LOCALAPPDATA", "."), "Firekeeper", "edge-profile")
        proc = subprocess.Popen([edge, f"--app={url}", f"--user-data-dir={profile}",
                                 "--window-size=1500,920", "--no-first-run"])
        proc.wait()          # closing the window ends Firekeeper
        srv.shutdown()
        return
    import webbrowser
    webbrowser.open(url)
    print(f"Firekeeper is running at {url}. Press Ctrl+C to stop.")
    try:
        threading.Event().wait()
    except KeyboardInterrupt:
        srv.shutdown()


if __name__ == "__main__":
    main()
