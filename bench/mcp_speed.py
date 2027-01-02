"""Round trips of a connected app against the real program: over the helper, over
HTTP, and four clients at once, in a small project and in a large one.

python3 bench/mcp_speed.py build/src/WiderPro build/src/widerpro-mcp [--large]

Uses settings of its own in a temporary folder and an MCP name of its own.
--large makes 800x3200, 4800 frames, 10 layers and 200 000 paths first.
"""
import json
import os
from pathlib import Path
import socket
import statistics
import subprocess
import sys
import tempfile
import threading
import time


class Helper:
    def __init__(self, path, name, env):
        self.p = subprocess.Popen([path, name], env=env, text=True, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        self.n = 0

    def rpc(self, method, params):
        self.n += 1
        self.p.stdin.write(json.dumps({"jsonrpc": "2.0", "id": self.n, "method": method,
                                       "params": params}) + "\n")
        self.p.stdin.flush()
        line = self.p.stdout.readline()
        if not line:
            raise RuntimeError("the connection ended")
        return json.loads(line)["result"]

    def call(self, tool, **args):
        out = self.rpc("tools/call", {"name": tool, "arguments": args})
        # Others were at work: as the answer says, send it again.
        while out.get("isError") and out["content"][0]["text"].startswith("busy"):
            time.sleep(.002)
            out = self.rpc("tools/call", {"name": tool, "arguments": args})
        if out.get("isError"):
            raise RuntimeError(out["content"][0]["text"][:200])
        return out

    def close(self):
        self.p.stdin.close()
        self.p.wait(timeout=10)


class Http(Helper):
    """One connection a request, as the server closes them; a bare socket, so
    that the time is the program's and not that of a client library."""

    def __init__(self, port):
        self.port = port
        self.n = 0
        self.session = None

    def rpc(self, method, params):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": method, "params": params}).encode()
        head = (f"POST /mcp HTTP/1.1\r\nHost: 127.0.0.1:{self.port}\r\nContent-Type: application/json\r\n"
                "Accept: application/json, text/event-stream\r\n"
                + (f"Mcp-Session-Id: {self.session}\r\n" if self.session else "")
                + f"Content-Length: {len(body)}\r\n\r\n")
        with socket.create_connection(("127.0.0.1", self.port), timeout=60) as link:
            link.sendall(head.encode() + body)
            data = b""
            while chunk := link.recv(1 << 16):
                data += chunk
        headers, text = data.split(b"\r\n\r\n", 1)
        for line in headers.decode().split("\r\n"):
            if line.lower().startswith("mcp-session-id:"):
                self.session = line.split(":", 1)[1].strip()
        return json.loads(text)["result"]

    def close(self):
        pass


def timed(what, times=7):
    out = []
    for i in range(times):
        start = time.perf_counter()
        what(i)
        out.append(1000 * (time.perf_counter() - start))
    return statistics.median(out)


def hello(client):
    client.rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                              "clientInfo": {"name": "bench", "version": "1"}})


def measure(client, label):
    mark = lambda i: client.call("wp_do", script=f"O {500 + i} 500 {520 + i} 520")
    client.call("wp_do", script="ly+ Bench vec\ntag b\nO 100 100 120 120")
    rows = [("ping", timed(lambda i: client.rpc("ping", {}))),
            ("wp_get scene", timed(lambda i: client.call("wp_get"))),
            ("wp_get layers", timed(lambda i: client.call("wp_get", what="layers"))),
            ("one mark", timed(mark)),
            ("edit by id", timed(lambda i: client.call("wp_do", script="move b 1 0"))),
            ("undo", timed(lambda i: client.call("wp_do", script="undo"), 3)),
            ("100 marks", timed(lambda i: client.call(
                "wp_do", script="\n".join(f"P {j * 9} 100 {j * 9 + 8} 200" for j in range(100))), 3)),
            ("see 512, changed", timed(lambda i: (mark(i), client.call("wp_see", size=512)), 3)),
            ("see 512, unchanged", timed(lambda i: client.call("wp_see", size=512))),
            ("see 2048, changed", timed(lambda i: (mark(i), client.call("wp_see", size=2048)), 3)),
            ("see 2048, unchanged", timed(lambda i: client.call("wp_see", size=2048)))]
    for name, ms in rows:
        print(f"{label:8} {name:22} {ms:9.2f} ms")


def main():
    app, helper = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    large = "--large" in sys.argv
    with tempfile.TemporaryDirectory() as home:
        config = Path(home, "config", "qsynk")
        config.mkdir(parents=True)
        port = 45731
        (config / "WiderPro.ini").write_text(f"[mcp]\non=true\nhttpPort={port}\n")
        env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=str(Path(home, "config")),
                   XDG_DATA_HOME=home, XDG_CACHE_HOME=home, XDG_RUNTIME_DIR=home,
                   QT_QPA_PLATFORM="offscreen")
        name = f"bench-{os.getpid()}-mcp"
        gui = subprocess.Popen([str(app), "--mcp", name, "--minimized"], env=env,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            for _ in range(100):
                time.sleep(.1)
                one = Helper(str(helper), name, env)
                try:
                    hello(one)
                    break
                except RuntimeError:
                    one.close()
            one.call("wp_do", script="new animation 800x3200 frames=48 discard")
            measure(one, "helper")
            web = Http(port)
            try:
                hello(web)
                measure(web, "http")
            except OSError as error:
                print("http: not measured:", error)
            if large:
                one.call("wp_do", script="new animation 800x3200 frames=4800 discard")
                start = time.perf_counter()
                # 10 layers, 20 drawings each, 1000 paths a drawing: 200 000.
                for layer in range(10):
                    for part in range(20):
                        lines = [f"ly+ L{layer} vec" if part == 0 else "", f"fr {1 + part * 240}", "new"]
                        lines += [f"P {(i * 37) % 990} {(i * 91) % 990} {(i * 37) % 990 + 8} {(i * 91) % 990 + 5}"
                                  for i in range(1000)]
                        one.call("wp_do", script="\n".join(lines))
                print(f"made 200 000 paths in {time.perf_counter() - start:.1f} s")
                one.call("wp_do", script="fr 1")
                measure(one, "large")
            clients = [Helper(str(helper), name, env) for _ in range(4)]
            for c in clients:
                hello(c)
            done = []

            def work(c, n):
                start = time.perf_counter()
                for i in range(25):
                    c.call("wp_do", script=f"O {100 * n + i} 100 {100 * n + i + 10} 110")
                    c.call("wp_get")
                done.append(1000 * (time.perf_counter() - start) / 50)

            threads = [threading.Thread(target=work, args=(c, n)) for n, c in enumerate(clients)]
            for t in threads:
                t.start()
            for t in threads:
                t.join()
            print(f"four     per call, each client {max(done):9.2f} ms")
            for c in clients + [one]:
                c.close()
        finally:
            gui.terminate()
            gui.wait(timeout=20)


main()
