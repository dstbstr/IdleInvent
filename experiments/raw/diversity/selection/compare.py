# Run from Source with a clang-profile build; argument: a work directory holding a copy of the economies as div-data.
import json,subprocess,shutil,glob,os,sys
s=sys.argv[1]
exe=glob.glob(r"out\build\clang-profile\**\EconomyHeadless.exe",recursive=True)[0]
for eco in (4,8):
  for seed in (1,2):
    for m in (0,0.1):
        root=s+r"\div-cmp"; shutil.rmtree(root,ignore_errors=True); shutil.copytree(s+r"\div-data",root)
        sc=sorted(int(os.path.basename(p).split('_')[-1].split('.')[0]) for p in glob.glob(root+rf"\economy_{eco}\scenario*") or [] ) if False else None
        p=subprocess.Popen([exe],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
        def call(method,params):
            p.stdin.write(json.dumps({"jsonrpc":"2.0","id":1,"method":method,"params":params})+"\n"); p.stdin.flush()
            r=json.loads(p.stdout.readline())
            if "error" in r: sys.exit(str(r["error"]))
            return r["result"]
        sid=1
        r=call("generation.run",{"root":root,"economy_id":eco,"scenario_id":sid,"settings":{"seed":seed,"keep":5,"finalists":5,"starts":5,"variations":20,"max_passes":15,"stalled_passes":15,"search_seconds":300,"optimizer_seconds":5,"optimizer_passes":1,"minimum_diversity":m}})
        d=r["diagnostics"]
        print(eco,seed,m,r["stop"],r["passes"],r["evaluated"],[round(c["score"],4) for c in r["candidates"]],"dup",d["duplicates"],"similar",d["too_similar"],"wall",round(d["wall_seconds"],1),flush=True)
        p.stdin.close(); p.wait()
        keep={str(c["variation_id"]) for c in r["candidates"]}
        for d_ in os.listdir(root+rf"\{eco}\variations"):
            if d_ not in keep: shutil.rmtree(root+rf"\{eco}\variations\{d_}")
        for f in glob.glob(root+r"\economy_*.txt"):
            if not f.endswith(rf"\economy_{eco}.txt"): os.remove(f)
        dx=glob.glob(r"out\build\clang-profile\**\EconomyDiversityExperiment.exe",recursive=True)[0]
        subprocess.run([dx,root,s+r"\div-cmp.json"],check=True)
        st=json.load(open(s+r"\div-cmp.json"))["sets"]
        if st:
            b=st[0]["saved_best"]
            print("   spread mean",round(b.get("mean",{}).get("total",-1),3),"nearest",round(b.get("mean_nearest",-1),3),"closest",round(b.get("closest",{}).get("distance",-1),3),flush=True)

