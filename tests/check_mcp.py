"""Exercise the actual GUI and stdio adapter, with disposable settings and no user files.

python tests/check_mcp.py build/src/WiderPro build/src/widerpro-mcp [output-directory]
"""
import base64
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import uuid


def bird(frame):
    # Each frame has an independently specified body position and two wing tips.
    x = 80 + frame
    y = 450 + round(80 * math.sin(frame / 48))
    dy = round(85 * math.sin(frame / 5))
    return [
        [(x - 60, y), (x - 35, y + 9), (x, y + 14), (x + 24, y + 8),
         (x + 40, y), (x + 24, y - 3), (x + 13, y - 12), (x - 8, y - 9),
         (x - 32, y - 6), (x - 60, y)],
        [(x - 15, y), (x - 48, y + dy), (x + 4, y)],
        [(x, y), (x - 18, y + dy), (x + 13, y)],
        [(x + 17, y - 5), (x + 18, y - 5)],
    ]


def batch(start, mode):
    samples = []
    lines = ["len 720", "ly+ Flight" if start == 0 else f"fr {start + 1}", "sz 5", "col #14213d"]
    for frame in range(start, start + 120):
        paths = bird(frame)
        if frame == start or mode == "explicit":
            if frame != start:
                lines.append("+")
            for path in paths:
                lines.append("P " + " ".join(f"{x} {y}" for x, y in path))
        else:
            old = bird(frame - 1)
            dy = paths[0][0][1] - old[0][0][1]
            wing = paths[1][1][1] - old[1][1][1] - dy
            if mode in ("tracks", "visible"):
                samples.extend([str(dy), str(wing)])
            else:
                lines.append(f"@ 1 {dy} 12 0 {wing} 15 0 {wing}" if wing else f"> 1 {dy}")
    if samples:
        lines.append("T 1 0 y y12,15 : " + " ".join(samples))
    return "\n".join(lines)


def run(app, helper, mode, root, output, scenario=None):
    endpoint = uuid.uuid4().hex
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", HOME=root,
               XDG_CONFIG_HOME=root, XDG_DATA_HOME=root, XDG_CACHE_HOME=root)
    flags = [] if mode == "visible" else ["--minimized"]
    gui = subprocess.Popen([app, "--mcp", endpoint, *flags], env=env,
                           stdout=subprocess.DEVNULL)
    client = None
    try:
        init = {"jsonrpc": "2.0", "id": 0, "method": "initialize",
                "params": {"protocolVersion": "2025-11-25", "capabilities": {},
                           "clientInfo": {"name": "test", "version": "1"}}}
        for _ in range(60):
            assert gui.poll() is None, "app exited"
            time.sleep(.1)
            client = subprocess.Popen([helper, endpoint], env=env, text=True,
                                      stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                      stderr=subprocess.DEVNULL)
            client.stdin.write(json.dumps(init) + "\n")
            client.stdin.flush()
            reply = client.stdout.readline()
            if reply:
                assert json.loads(reply)["result"]["protocolVersion"] == "2025-11-25"
                break
            client.wait(timeout=5)
        else:
            raise RuntimeError("no local server")
        client.stdin.write('{"jsonrpc":"2.0","method":"notifications/initialized"}\n')
        seq = 0

        def rpc(method, params):
            nonlocal seq
            seq += 1
            request = {"jsonrpc": "2.0", "id": seq, "method": method, "params": params}
            client.stdin.write(json.dumps(request) + "\n")
            client.stdin.flush()
            reply = json.loads(client.stdout.readline())
            assert reply["id"] == seq and "result" in reply, reply
            return reply["result"]

        def call(name, **args):
            result = rpc("tools/call", {"name": name, "arguments": args})
            assert not result.get("isError"), result
            return result["content"][0]

        assert len(rpc("tools/list", {})["tools"]) == 5
        if scenario:
            return scenario(call)
        assert "24fps" in call("wp_get")["text"]
        scripts = [batch(i, mode) for i in range(0, 720, 120)]
        then = time.perf_counter()
        replies = [call("wp_do", script=s)["text"] for s in scripts]
        elapsed = time.perf_counter() - then
        assert all(s.startswith("ok 480 ") for s in replies), replies
        assert "F720" in call("wp_get")["text"]
        assert "4 strokes" in call("wp_get", what="frame")["text"]
        renders = []
        for frame in range(1, 721, 8):
            shot = call("wp_see", frame=frame, size=128, count=8)
            data = base64.b64decode(shot["data"], validate=True)
            assert data.startswith(b"\x89PNG")
            renders.append(hashlib.sha256(data).digest())
        if output:
            output.mkdir(parents=True, exist_ok=True)
            (output / (mode + ".json")).write_text(json.dumps(dict(scripts=scripts, replies=replies)))
        print(mode, sum(map(len, scripts)), "WPL characters;", round(elapsed, 3), "s drawing")
        return renders
    finally:
        if client:
            client.stdin.close()
            client.wait(timeout=5)
        gui.terminate()
        gui.wait(timeout=10)


if __name__ == "__main__":
    output = Path(sys.argv[3]) if len(sys.argv) > 3 else None
    results = []
    for mode in ("explicit", "sparse", "tracks", "visible"):
        with tempfile.TemporaryDirectory() as home:
            results.append(run(sys.argv[1], sys.argv[2], mode, home, output))
    assert results[0] == results[1] == results[2] == results[3]
    assert len(set(results[0])) == 90
    print("720 frames: all 90 eight-frame PNG strips match")
