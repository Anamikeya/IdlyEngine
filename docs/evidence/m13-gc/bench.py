"""Script times before and after: python -I bench.py <old script_benchmark.exe> <new script_benchmark.exe>"""
import pathlib,re,statistics as st,subprocess,sys
old,new=sys.argv[1:3]; STORES=str(pathlib.Path(__file__).with_name("Stores.lua"))
r={}
def run(which,exe,extra,tag):
    out=subprocess.run([exe,*extra],capture_output=True,text=True,creationflags=0x08000000).stdout
    for m in re.finditer(r"^(\S+)\s+instances.*?physics ([\d.]+) ms mean",out,re.M):
        r.setdefault((tag,m[1]),{}).setdefault(which,[]).append(float(m[2]))
for i in range(7):
    for which,exe in ((("before",old),("after",new)) if i%2==0 else (("after",new),("before",old))):
        run(which,exe,["--entities","500","--ticks","600"],"500 entities")
        run(which,exe,["--entities","10","--ticks","300","--script",STORES],"10 entities")
print("scripts before physics, ms a tick (mean of a run); 7 runs each, alternating; median [min..max]")
rows=[]
for (tag,n),v in r.items():
    if tag=="10 entities" and "tores" not in n: continue
    b,a=v["before"],v["after"]
    n="Stores" if "tores" in n else n
    rows.append((tag,n,b,a))
    print(f"{tag:12} {n:8} before {st.median(b):.4f} [{min(b):.4f}..{max(b):.4f}]  after {st.median(a):.4f} [{min(a):.4f}..{max(a):.4f}]  {100*(st.median(a)/st.median(b)-1):+.1f} %")
print("\nevery run, in the order run")
for tag,n,b,a in rows:
    for which,values in (("before",b),("after",a)): print(f"{tag:12} {n:8} {which:6} "+" ".join(f"{x:.4f}" for x in values))
