"""Buck 数字电源 Web 上位机本地启动器。

在 `05_软件开发` 目录启动仅绑定 127.0.0.1 的静态服务器，并打开
`http://127.0.0.1:<port>/web_console/`。若 8000 端口已有本上位机在运行，
直接复用并打开页面；若 8000 被其他程序占用，依次尝试 8001-8010。
"""
from __future__ import annotations

import http.client
import http.server
import threading
import webbrowser
from functools import partial
from pathlib import Path

HOST = "127.0.0.1"
DEFAULT_PORT = 8000
MAX_PORT = 8010
APP_PATH = "/web_console/"
WEB_ROOT = Path(__file__).resolve().parent.parent


class Handler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {
        **http.server.SimpleHTTPRequestHandler.extensions_map,
        ".js": "text/javascript; charset=utf-8",
        ".mjs": "text/javascript; charset=utf-8",
        ".css": "text/css; charset=utf-8",
        ".html": "text/html; charset=utf-8",
        ".json": "application/json; charset=utf-8",
        ".svg": "image/svg+xml",
        ".map": "application/json",
    }

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def log_message(self, format, *args):
        pass


class Server(http.server.ThreadingHTTPServer):
    allow_reuse_address = True
    daemon_threads = True


def existing_console_url(port: int) -> str | None:
    url = f"http://{HOST}:{port}{APP_PATH}"
    try:
        conn = http.client.HTTPConnection(HOST, port, timeout=0.6)
        try:
            conn.request("GET", APP_PATH + "index.html")
            resp = conn.getresponse()
            body = resp.read(2048)
        finally:
            conn.close()
        if resp.status == 200 and b"Buck" in body:
            return url
    except OSError:
        pass
    return None


def main() -> int:
    for port in range(DEFAULT_PORT, MAX_PORT + 1):
        existing = existing_console_url(port)
        if existing:
            webbrowser.open(existing)
            return 0
        handler = partial(Handler, directory=str(WEB_ROOT))
        try:
            server = Server((HOST, port), handler)
        except OSError:
            continue
        url = f"http://{HOST}:{port}{APP_PATH}"
        threading.Timer(0.2, webbrowser.open, args=(url,)).start()
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
        finally:
            server.server_close()
        return 0
    webbrowser.open(f"http://{HOST}:{DEFAULT_PORT}{APP_PATH}")
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
