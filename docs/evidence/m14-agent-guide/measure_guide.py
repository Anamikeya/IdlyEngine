"""How long and how large the answers of the MCP guide are, over the relay's stdin and stdout (Milestone 14, slice T3).

    python -I docs/evidence/m14-agent-guide/measure_guide.py <bin folder> > docs/evidence/m14-agent-guide/measured.txt

Asks every topic, Lua name and tool five times and takes each question's median. Starts only engine_mcp.exe, which opens no window. Look at
the PC's load first: the script writes down what it was just before and just after."""
import json
import os
import re
import statistics
import subprocess
import sys
import tempfile
import time

repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
relay = os.path.join(os.path.abspath(sys.argv[1]), 'engine_mcp.exe')


def text(name):
    with open(os.path.join(repo, name), encoding='utf-8') as f:
        return f.read()


def load():
    command = "(Get-CimInstance Win32_Processor).LoadPercentage"
    return subprocess.run(['powershell', '-NoProfile', '-NonInteractive', '-Command', command], capture_output=True, text=True).stdout.strip() + ' %'


def names(file):
    return [line.split(' ', 1)[0] for line in text(file).splitlines() if line and not line.startswith('#')]


class Relay:
    def __init__(self, folder):
        self.program = subprocess.Popen([relay, '--discovery-dir', folder], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def ask(self, about):
        line = json.dumps({'jsonrpc': '2.0', 'id': 1, 'method': 'tools/call', 'params': {'name': 'guide', 'arguments': {'about': about}}}) + '\n'
        began = time.perf_counter()
        self.program.stdin.write(line.encode())
        self.program.stdin.flush()
        answer = self.program.stdout.readline()
        took = (time.perf_counter() - began) * 1000
        return took, len(json.loads(answer)['result']['content'][0]['text'].encode())

    def ping(self):
        self.program.stdin.write(b'{"jsonrpc":"2.0","id":1,"method":"ping"}\n')
        self.program.stdin.flush()
        self.program.stdout.readline()

    def close(self):
        self.program.stdin.close()
        self.program.wait(10)


groups = {
    'topics': re.findall(r'^## (.+)$', text('docs/guide/topics.md'), re.M),
    'Lua names': names('docs/guide/functions.txt'),
    'tools': names('docs/guide/calls.txt'),
    'unknown words': ['flibbergibbet', 'phisics', 'x' * 400],
    'nothing asked': [''],
}
print('CPU load before', load())
with tempfile.TemporaryDirectory() as folder:
    first = []
    for _ in range(5):
        one = Relay(folder)
        one.ping()  # The process is up: what is measured is the reading of the texts, not its start.
        first.append(one.ask('physics')[0])
        one.close()
    print(f'first answer of a new relay, ms, 5 relays: median {statistics.median(first):.2f}, most {max(first):.2f}')
    program = Relay(folder)
    program.ask('')
    print('asked | questions | bytes, median and most | ms, median and most of the medians of 5')
    for group, questions in groups.items():
        sizes, times = [], []
        for question in questions:
            answers = [program.ask(question) for _ in range(5)]
            sizes.append(answers[0][1])
            times.append(statistics.median(a[0] for a in answers))
        print(f'{group} | {len(questions)} | {statistics.median(sizes):.0f}, {max(sizes)} | {statistics.median(times):.3f}, {max(times):.3f}')
    program.close()
print('CPU load after', load())
