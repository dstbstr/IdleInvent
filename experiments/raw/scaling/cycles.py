"""cycles.py exe out: print every prestige cycle of a few designs."""
import sys
exe=sys.argv[1]; g={}
exec(open("timeline.py").read().split("if __name__")[0],g)
from concurrent.futures import ThreadPoolExecutor
J=[(k,s) for k in ({},{"generators":20},{"minutes":60}) for s in (11,12,13,14)]
def go(j): return f"### {j}\n"+g["one"](exe,{},seed=j[1],secs=60,workers=8,clicking=25,waiting=25,**j[0])
with ThreadPoolExecutor(4) as p:
    for x in p.map(go,J): print(x,flush=True)
