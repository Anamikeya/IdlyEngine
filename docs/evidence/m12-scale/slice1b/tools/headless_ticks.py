"""Milestone 12, slice 1b: wall time of a headless tick and the hash of the JSON, before the slice and after.

    python -I headless_ticks.py <bin before> <bin after> <scratch folder> <ticks> <project>...

The player looks round, walks and shoots. A tick is (run of <ticks> less run of one) / (<ticks> - 1), medians of three;
those runs write the state once, at their end, so that a tick is the tick alone. One more run writes it
every 20 ticks: its JSON is what is hashed, and its time a tick is printed as "with --state-every 20". No window is
shown. The one-tick runs have no input; <ticks> is 200 or more.
"""
import subprocess,sys,time,hashlib,statistics,pathlib
S=pathlib.Path(sys.argv[3]).resolve()
bins={'before':pathlib.Path(sys.argv[1]).resolve(),'after':pathlib.Path(sys.argv[2]).resolve()}
inp=S/'walk.txt'; inp.write_text("tick 1-60: look 2.5 0\ntick 5-200: hold MoveForward\ntick 60-90: hold Fire\n",newline="\n")
for d in sys.argv[5:]:
    for n,b in bins.items():
        out={}
        for t,every in ((1,0),(int(sys.argv[4]),0),(int(sys.argv[4]),20)):
            w=[]
            for i in range(1 if every else 3):
                st=S/f'{n}.json'
                a=time.perf_counter()
                r=subprocess.run([str(b/'engine_player.exe'),'--headless',d,'--ticks',str(t),'--state',str(st),*(['--input',str(inp)] if t>20 else []),*(['--state-every',str(every)] if every else [])],cwd=b,capture_output=True)
                w.append(1000*(time.perf_counter()-a))
                if r.returncode: print(r.stderr[-300:]); sys.exit(1)
            out[t,every]=statistics.median(w)
        print(pathlib.Path(d).name,n,'tick ms %.2f'%((out[t,0]-out[1,0])/(t-1)),'with --state-every 20 %.2f'%((out[t,20]-out[1,0])/(t-1)),'1 tick %.0f'%out[1,0],hashlib.sha256(st.read_bytes()).hexdigest()[:16],flush=True)
