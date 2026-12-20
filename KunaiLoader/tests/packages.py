"""Loopback HTTP integration test for the configured local catalog."""
from functools import partial
from http.server import HTTPServer, SimpleHTTPRequestHandler
import subprocess
import threading


class Handler(SimpleHTTPRequestHandler):
    def do_GET(self):
        if self.path in ("/truncated", "/chunked"):
            self.send_response(200)
            self.send_header("Content-Length", "20")
            if self.path == "/chunked":
                self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            self.wfile.write(b"x" * (20 if self.path == "/chunked" else 10))
        else:
            super().do_GET()

    def log_message(self, *args):
        pass


with HTTPServer(("127.0.0.1", 0), partial(Handler, directory=".catalog/public")) as server:
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        subprocess.run(["build/test-packages", str(server.server_port)], check=True, timeout=30)
    finally:
        server.shutdown()
