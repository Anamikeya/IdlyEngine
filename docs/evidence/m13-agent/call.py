# One MCP tool call to the editor plant.py started, through engine_mcp.exe as a client makes it. Prints the answer and adds the call and the
# answer (cut to 1,500 characters) to calls.txt in the scratch folder.
#   python -I call.py <folder of engine_mcp.exe> <scratch folder> <tool> [<arguments as JSON>, or a file of them after @]
import json, os, pathlib, subprocess, sys

bin, scratch, tool = os.path.abspath(sys.argv[1]), pathlib.Path(sys.argv[2]).resolve(), sys.argv[3]
given = sys.argv[4] if len(sys.argv) > 4 else "{}"
arguments = json.loads(pathlib.Path(given[1:]).read_text(encoding="utf-8") if given.startswith("@") else given)
messages = [{"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "agent", "version": "1"}}},
            {"jsonrpc": "2.0", "id": 2, "method": "tools/call", "params": {"name": tool, "arguments": arguments}}]
done = subprocess.run([os.path.join(bin, "engine_mcp.exe"), "--discovery-dir", str(scratch / "mcp"), "--project", str(scratch / "project")],
                      input="".join(json.dumps(m) + "\n" for m in messages), capture_output=True, text=True, encoding="utf-8", timeout=120, creationflags=0x08000000)
answer = json.loads(done.stdout.splitlines()[-1])["result"]
text = answer["content"][0].get("text", "(an image)")
print(("ERROR " if answer["isError"] else "") + text)
with open(scratch / "calls.txt", "a", encoding="utf-8", newline="\n") as log:
    log.write(f"> {tool} {json.dumps(arguments, ensure_ascii=False)}\n{'ERROR ' if answer['isError'] else ''}{text[:1500]}{' ...' if len(text) > 1500 else ''}\n\n")
