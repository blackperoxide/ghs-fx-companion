"""Read-only GHS song metadata and handoff tools. JSON-RPC over stdio, Python 3.9+."""
import json, re
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
SESSION = HERE / "Session"
SONGS = Path.home() / "Music" / "GHS" / "Studio" / "Songs"
VERSIONS = ("2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05")
DESCRIPTIONS = {
    "ghs_mix_plan": "Read one explicitly exported mix by its 16-character ID. Includes WAV path, measured differences, exact scanned candidates and suggested settings. Does not edit the DAW.",
    "ghs_status": "Check the local bridge and folder availability without listing song names.",
    "ghs_session_plan": "Read the bundled production plan, timed cues and paths. Does not import anything.",
    "ghs_songs": "List up to 100 local GHS song titles, IDs and stages. Call only on request.",
    "ghs_song": "Read tempo, key, next task and media paths for one GHS song ID. No raw audio."
}

def tool(name):
    fields = {"id":{"type":"string","minLength":1}} if name in ("ghs_song","ghs_mix_plan") else {}
    return dict(name=name,description=DESCRIPTIONS[name],
                inputSchema=dict(type="object",properties=fields,required=list(fields),additionalProperties=False),
                annotations=dict(readOnlyHint=True,destructiveHint=False,openWorldHint=False))

def read_json(p):
    if p.is_symlink() or not p.is_file() or p.stat().st_size>1024*1024:
        raise ValueError("Missing or oversized metadata")
    d=json.loads(p.read_text(encoding="utf-8-sig"))
    if not isinstance(d,dict): raise ValueError("Expected an object")
    return d

def songs():
    if not SONGS.is_dir() or SONGS.is_symlink():return
    for folder in sorted(SONGS.iterdir()):
        if folder.is_symlink() or not folder.is_dir():continue
        try:
            d=read_json(folder/"song.json")
        except (OSError,ValueError):continue
        yield folder,d

def media(folder):
    files=[]
    for kind in ("source","stems"):
        base=folder/kind
        if base.is_symlink() or not base.is_dir():continue
        for f in base.rglob("*"):
            if f.is_symlink() or f.suffix.lower() not in {".wav",".aif",".aiff",".flac",".mid",".midi",".m4a",".mp3",".ogg"}:continue
            if folder.resolve() in f.resolve().parents and f.is_file():
                files.append(str(f))
                if len(files)>=128:return files
    return files

def run(name,args):
    if name not in DESCRIPTIONS or not isinstance(args,dict) or set(args)!=({"id"} if name in ("ghs_song","ghs_mix_plan") else set()):
        raise ValueError("Unknown tool or unexpected arguments")
    if name=="ghs_mix_plan":
        key=args["id"]
        if not isinstance(key,str) or not re.fullmatch("[a-f0-9]{16}",key):raise ValueError("Invalid export ID")
        folder=SONGS.parent/"Flowave"/key
        wav=folder/"Mix.wav"
        if folder.is_symlink() or wav.is_symlink() or not wav.is_file():raise ValueError("Export unavailable")
        plan=read_json(folder/"Chain.json")
        if plan.get("id")!=key:raise ValueError("ID mismatch")
        plan.update(source_path=str(wav),recipe_path=str(folder/"Chain.json"))
        return plan
    ready=not SESSION.is_symlink() and (SESSION/"plan.json").is_file()
    if name=="ghs_status":
        return dict(bridge="GHS Flowave",version="1.0",read_only=True,plan_available=ready,
                    songs_folder=SONGS.is_dir() and not SONGS.is_symlink())
    if name=="ghs_session_plan":
        if not ready:raise ValueError("No Session/plan.json in the bridge folder")
        plan=read_json(SESSION/"plan.json")
        plan["local_files"]={p.name:str(p) for p in SESSION.iterdir()
            if not p.is_symlink() and p.is_file() and p.suffix.lower() in (".wav",".mid")}
        return plan
    items=[]
    for folder,d in songs():
        item=dict(id=folder.name,title=str(d.get("title",folder.name))[:200],stage=str(d.get("stage",""))[:50])
        if name=="ghs_songs":
            items.append(item)
            if len(items)==100:break
        elif folder.name==args["id"]:
            plan=d.get("sessionPlan")
            tasks=plan.get("tasks") if isinstance(plan,dict) else None
            remaining=[t for t in tasks if isinstance(t,dict) and not t.get("done")] if isinstance(tasks,list) else []
            item.update(bpm=d.get("bpm"),key=d.get("key"),files=media(folder),
                        next_task=str(remaining[0].get("task",""))[:240] if remaining else None)
            return item
    if name=="ghs_song":raise ValueError("Unknown GHS song ID")
    return items

def handle(q):
    if not isinstance(q,dict) or q.get("jsonrpc")!="2.0" or not isinstance(q.get("method"),str):
        return dict(jsonrpc="2.0",id=None,error=dict(code=-32600,message="Invalid request"))
    if "id" not in q:return
    method=q["method"]
    p=q.get("params",{})
    response=dict(jsonrpc="2.0",id=q["id"])
    if not isinstance(p,dict):
        response["error"]=dict(code=-32602,message="Expected object parameters")
    elif method=="initialize":
        ver=p.get("protocolVersion")
        response["result"]=dict(protocolVersion=ver if ver in VERSIONS else VERSIONS[0],
            capabilities=dict(tools=dict(listChanged=False)),serverInfo=dict(name="ghs-flowave",version="1.0.0"))
    elif method=="ping":response["result"]={}
    elif method=="tools/list":response["result"]=dict(tools=[tool(k) for k in DESCRIPTIONS])
    elif method=="tools/call":
        try:
            result=run(p.get("name"),p.get("arguments",{}))
            text=json.dumps(result,ensure_ascii=False,allow_nan=False)
            error=False
        except (TypeError,ValueError,OSError) as e:
            text=str(e)[:220]
            error=True
        response["result"]=dict(content=[dict(type="text",text=text)],isError=error)
    else:response["error"]=dict(code=-32601,message="Method unavailable")
    return response

if __name__=="__main__":
    for line in sys.stdin.buffer:
        try:reply=handle(json.loads(line))
        except (ValueError,RecursionError):
            reply=dict(jsonrpc="2.0",id=None,error=dict(code=-32700,message="Invalid JSON"))
        if reply is not None:print(json.dumps(reply),flush=True)
