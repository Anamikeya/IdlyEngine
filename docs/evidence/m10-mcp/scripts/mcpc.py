# Minimal JSON-RPC client over engine_mcp stdio. Usage: mcpc.py <project> <disc> <calls.json or ->
import json, subprocess, sys
RELAY = "D:/AI/GameEngine-Integration/build-m8-windows-msvc-release/bin/engine_mcp.exe"
class Client:
    def __init__(self, project, disc):
        self.p = subprocess.Popen([RELAY, "--project", project, "--discovery-dir", disc], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, creationflags=0x08000000)
        self.n = 0
        self.rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "e2e-check", "version": "1"}})
        self.p.stdin.write(b'{"jsonrpc":"2.0","method":"notifications/initialized"}\n'); self.p.stdin.flush()
    def rpc(self, method, params):
        self.n += 1
        self.p.stdin.write((json.dumps({"jsonrpc": "2.0", "id": self.n, "method": method, "params": params}) + "\n").encode())
        self.p.stdin.flush()
        while True:
            line = self.p.stdout.readline()
            if not line: raise RuntimeError("relay closed")
            m = json.loads(line)
            if m.get("id") == self.n: return m
    def call(self, name, args=None):
        m = self.rpc("tools/call", {"name": name, "arguments": args or {}})
        if "error" in m: raise RuntimeError(json.dumps(m["error"]))
        r = m["result"]
        texts = [c["text"] for c in r.get("content", []) if c.get("type") == "text"]
        out = texts[0] if texts else ""
        try: out = json.loads(out)
        except Exception: pass
        return (not r.get("isError", False)), out, r
    def close(self):
        self.p.stdin.close(); self.p.wait(10)
if __name__ == "__main__":
    c = Client(sys.argv[1], sys.argv[2])
    for name, args in json.loads(sys.argv[3]):
        ok, out, _ = c.call(name, args)
        print(name, ok, json.dumps(out)[:3000])
    c.close()
