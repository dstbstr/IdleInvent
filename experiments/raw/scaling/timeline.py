"""timeline.py exe share buys jit n [goal minutes seed seconds]: design one economy and print each prestige cycle."""
import json,sys,math,bisect,os,subprocess,tempfile,glob,shutil
def show(f):
    r=json.load(open(f))["result"]; n=len(r["finalGenerators"]); T=[s["elapsedMilliseconds"] for s in r["samples"]]
    inc=lambda t: next(iter(r["samples"][min(len(T)-1,bisect.bisect_left(T,t))]["resources"].values()))
    start=0; buys=[0]*(n+2); last=0; gap=(0,0); out=[]
    for a in r["actions"]+[{"elapsedMilliseconds":r["elapsedMilliseconds"],"generatorIndex":n}]:
        t,g=a["elapsedMilliseconds"],a["generatorIndex"]
        if t-last>gap[0]: gap=(t-last,last)
        last=t
        if g==n:
            b=inc(t-1); out.append(f"  len {(t-start)/1000:7.0f}s buys {buys[:n]} clicks {buys[n+1]} gap {gap[0]/1000:6.0f}s at +{(gap[1]-start)/1000:.0f} end 1e{math.log10(max(b['balance'],1e-9)):.1f}")
            start=t; buys=[0]*(n+2); gap=(0,t)
        else: buys[g]+=1
    return "\n".join(out)
def one(exe,env,goal=1e60,minutes=600,seed=1,secs=40,workers=8,**design):
    d=tempfile.mkdtemp()
    q={"jsonrpc":"2.0","id":1,"method":"design.run","params":{"root":d,"design":{"objective":"most_balance","candidates":1,"search_seconds":secs,"max_actions":100000,"workers":workers,"goal":goal,"play_minutes":minutes,**design},"settings":{"seed":seed,"optimizer_seconds":15}}}
    p=subprocess.run([exe],input=json.dumps(q)+"\n",capture_output=True,text=True,env=os.environ|env)
    r=json.loads(p.stdout.strip().splitlines()[-1])
    if "error" in r or not r["result"]["candidates"]: return str(r)[:400]
    c=r["result"]["candidates"][0]; fs=sorted(glob.glob(d+r"\**\run_*.json",recursive=True))
    p={k[:9]+k[-5:]:round(v["penalty"],2) for k,v in c["metrics"].items() if v["penalty"]>.2}
    s=f"score {c['score']:.2f} first 1e{(c['metrics'].get('opening_cost') or {'value':float('nan')})['value']:.1f} bonus {c['prestige']['bonus_per_level']:.3g} {c['prestige']['requirement'][:50]} pen {p}\n{show(fs[-1])}"
    shutil.rmtree(d); return s
if __name__=="__main__":
    from concurrent.futures import ThreadPoolExecutor
    exe=sys.argv[1]; kw=json.loads(sys.argv[2]); cs=sys.argv[3:]
    jobs=[(c,s) for c in cs for s in (1,2)]
    def go(j):
        e=dict(zip(("G_SHARE","G_BUYS","G_JIT","G_N"),j[0].split(",")))
        return f"### {j}\n"+one(exe,e,seed=j[1],**kw)
    with ThreadPoolExecutor(4) as p:
        for x in p.map(go,jobs): print(x,flush=True)
