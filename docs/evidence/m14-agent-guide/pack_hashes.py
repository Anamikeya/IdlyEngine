"""Packs the three games and prints the SHA-256 of each .pak (Milestone 14, slice T3).

    python -I docs/evidence/m14-agent-guide/pack_hashes.py <bin folder> > docs/evidence/m14-agent-guide/packs.txt

Compare with the hashes in docs/evidence/m14-agent-start/README.md. `engine_editor --package` opens no window. The packs are made in a
temporary folder that is removed."""
import glob
import hashlib
import os
import subprocess
import sys
import tempfile

repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
editor = os.path.join(os.path.abspath(sys.argv[1]), 'engine_editor.exe')
for name, project in (('Third Person', 'Templates/ThirdPerson/Project'), ('Physics Shooter', 'Samples/PhysicsShooter'), ('Dead Signal', 'Games/DeadSignal/project')):
    with tempfile.TemporaryDirectory() as folder:
        out = os.path.join(folder, 'packed')
        done = subprocess.run([editor, '--package', os.path.join(repo, project), out], capture_output=True, text=True, errors='replace')
        paks = glob.glob(os.path.join(out, '**', '*.pak'), recursive=True)
        if done.returncode or len(paks) != 1:
            sys.exit(f'{name}: exit code {done.returncode}, {len(paks)} packs\n{done.stdout}{done.stderr}')
        with open(paks[0], 'rb') as f:
            print(f'{hashlib.sha256(f.read()).hexdigest()}  {name}')
