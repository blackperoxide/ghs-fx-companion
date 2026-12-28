import io, unittest, wave, tempfile, threading, time, json, http.client
from pathlib import Path
import studio as s

def wave_bytes():
    f=io.BytesIO()
    with wave.open(f,"wb") as w:
        w.setparams((1,2,16000,0,"NONE",""))
        w.writeframes(bytes(320000))
    return f.getvalue()

WAV=wave_bytes()
class Mock(s.BaseHTTPRequestHandler):
    def log_message(self,*a):pass
    def send(self,obj,status=200):
        self.send_response(status)
        self.end_headers()
        self.wfile.write(json.dumps(obj).encode())
    def do_GET(self):
        if self.path=="/v1/lora/status":
            self.server.lora_calls.append("status")
            lo=self.server.lora
            if not lo["ready"]:return self.send({"detail":"Model not initialized"},500)
            return self.send({"data":{"lora_loaded":lo["path"] is not None,"use_lora":lo["use"],"lora_scale":lo["scale"]}})
        if self.path=="/health":data=b'{"data":{"status":"ok"}}'
        else:data=WAV if self.server.case!="bad wav" else WAV[:-99]
        self.send_response(200)
        self.end_headers()
        self.wfile.write(data)
    def do_POST(self):
        data=self.rfile.read(int(self.headers["Content-Length"]))
        if self.path.startswith("/v1/"):
            lo,body,name=self.server.lora,json.loads(data or b"{}"),self.path.split("/")[-1]
            self.server.lora_calls.append(name)
            if name=="init":lo["ready"]=True
            elif name=="load":lo["path"]=body["lora_path"]
            elif name=="unload":lo.update(path=None,use=False)
            elif name=="scale":lo["scale"]=body["scale"]
            elif name=="toggle":lo["use"]=body["use_lora"]
            return self.send({"data":{"message":"\u2705 "+name}})
        if self.path=="/release_task":
            self.server.submissions.append(data)
            response={"task_id":"t1"}
        else:
            self.server.gate.wait(2)
            response=[dict(status=1,task_id="t1",result=json.dumps([{"file":"/v1/audio?path=test"}]))]
            if self.server.case=="failed":response=[dict(status=2,error="Model unavailable")]
            if self.server.case=="bad json":response[0]["result"]="!"
        self.send_response(200)
        self.end_headers()
        self.wfile.write(json.dumps({"data":response}).encode())

def server(handler):
    h=s.ThreadingHTTPServer(("127.0.0.1",0),handler)
    threading.Thread(target=h.serve_forever,daemon=True).start()
    return h

class Studio(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.mock=server(Mock)
        cls.web=server(s.Handler)
        s.API=cls.mock.server_port
        s.PORT=cls.web.server_port
    @classmethod
    def tearDownClass(cls):
        for h in (cls.web,cls.mock):
            h.shutdown()
            h.server_close()
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        s.BASE=Path(self.tmp.name)
        s.OUT=s.BASE/"ACE Renders"
        s.ADDONS=s.BASE/"Style Add-ons"
        s.OUT.mkdir()
        s.loaded_addon=None
        self.mock.case=""
        self.mock.submissions=[]
        self.mock.lora=dict(ready=True,path=None,use=False,scale=1.0)
        self.mock.lora_calls=[]
        self.mock.gate=threading.Event()
        self.mock.gate.set()
        self.p=dict(title="Test",mode="cover",prompt="riff",instrumental=True,steps=8,seed="0",strength=.84)
    def tearDown(self):
        self.mock.gate.set()
        self.wait()
        self.tmp.cleanup()
    def wait(self):
        for _ in range(300):
            if not s.active:return
            time.sleep(.01)
        self.fail("worker did not exit")
    def call(self,path,d=None,audio=b"",code=200,**headers):
        c=http.client.HTTPConnection("127.0.0.1",s.PORT,timeout=5)
        c.request("GET" if d is None else "POST",path,None if d is None else json.dumps(d).encode()+b"\n"+audio,{"X-Studio":s.TOKEN,**headers})
        r=c.getresponse()
        body=r.read()
        c.close()
        self.assertEqual(code,r.status,body[:150])
        return json.loads(body) if r.getheader("Content-Type")=="application/json" else body
    def create(self,case=""):
        self.mock.case=case
        self.call("/create",self.p,WAV)
        self.wait()
        return self.call("/jobs")["jobs"][0]
    def test_sessions(self):
        self.assertIn(b"heard",self.call("/session-core.js"))
        c=self.call("/clip",{"name":"vox"},WAV)
        self.assertEqual(c["seconds"],10)
        self.assertEqual(self.call("/clip",{"name":"again"},WAV)["src"],c["src"])
        self.assertEqual(self.call("/audio?src="+c["src"]),WAV)
        (s.OUT/"Set_12 & me #1.wav").write_bytes(WAV)
        lib=self.call("/library")["takes"]
        self.assertEqual([lib[0]["name"],lib[0]["seconds"]],["Set_12 & me #1",10])
        self.assertEqual(self.call("/audio?src=render%3ASet_12%20%26%20me%20%231.wav"),WAV)
        for bad in ("render:../x.wav","clip:../../etc","render:/etc/passwd","file:x"):self.call("/audio?src="+bad,code=400)
        song=dict(id="sabc1234",name="Hold Me",tracks=[])
        self.call("/session/save",song)
        self.call("/session/save",dict(song,name="Hold Me 2"))
        self.assertEqual(self.call("/session/sabc1234")["name"],"Hold Me 2")
        self.assertEqual(self.call("/sessions")["sessions"][0]["name"],"Hold Me 2")
        self.call("/session/save",dict(song,id="../../x"),code=400)
        self.call("/session/..%2f..%2fx",code=400)
        self.call("/clip",{"name":"bad"},WAV[:-50],code=400)
        self.assertEqual(len(list((s.BASE/"Sessions/Audio").iterdir())),1)
    def test_voice_and_redo(self):
        self.assertEqual(self.call("/voice",{"name":"../Me!"},WAV)["voice"],"Me")
        self.assertEqual(self.call("/voice",{"name":"Me"},WAV)["voice"],"Me 2")
        self.p.update(mode="repaint",start=2,end=6,voice="Me",bpm=74,key="F minor")
        self.create()
        sent=self.mock.submissions[-1]
        for part in (b'name="reference_audio"',b'repaint',b'name="repainting_start"\r\n\r\n2.0',b'name="repainting_end"\r\n\r\n6.0',b'explicit',b'F minor',b'name="bpm"\r\n\r\n74'):self.assertIn(part,sent)
        self.assertEqual(sent.count(WAV),2)
        self.call("/create",dict(self.p,end=60),WAV,code=400)
        self.call("/create",dict(self.p,voice="Nobody"),WAV,code=400)
        self.call("/create",dict(self.p,mode="cover",voice=""),WAV)
        self.wait()
        self.assertNotIn(b"reference_audio",self.mock.submissions[-1])
    def test_producer_routes(self):
        origin="http://127.0.0.1:%s"%s.PORT
        self.assertIn(b"measureSource",self.call("/producer.js"))
        self.assertEqual(self.call("/producer")["budget"]["cap"],0)
        data=dict(action="limit",amount="12.4")
        self.call("/budget",data,code=403)
        self.call("/budget",data,code=403,Origin="https://example.org")
        self.assertEqual(self.call("/budget",data,Origin=origin)["available"],12.4)
        self.call("/advise",{"brief":"test"},code=400,Origin=origin)
        self.assertFalse(self.mock.submissions)

    def test_page(self):
        self.assertIn(s.TOKEN.encode(),self.call("/"))
        self.assertTrue(self.call("/health")["ok"])
    def test_cover(self):
        j=self.create()
        self.assertEqual(j["stage"],"ready")
        self.assertEqual(j["params"]["audio_duration"],10)
        self.assertIn(WAV,self.mock.submissions[0])
        self.assertIn(b'name="src_audio"',self.mock.submissions[0])
        self.assertEqual(self.call("/"+j["id"]+".wav",code=206,Range="bytes=0-3"),b"RIFF")
        for _ in range(2):self.call("/drop",j)
        self.assertEqual(len(list((s.BASE/"Drop").iterdir())),1)
        self.assertEqual(next((s.BASE/"Drop").glob("*.wav")).read_bytes(),WAV)
    def test_text(self):
        self.call("/create",dict(self.p,mode="text2music",seconds=60,bpm=132))
        self.wait()
        p=json.loads(self.mock.submissions[0])
        self.assertEqual((p["bpm"],p["seed"],p["batch_size"]),(132,0,1))
        self.assertNotIn("audio_cover_strength",p)
    def test_invalid(self):
        for data in (b"",WAV[:500],b"wrong"):self.call("/create",self.p,data,400)
        self.call("/create",dict(self.p,strength=1.1),WAV,400)
        self.call("/create",dict(self.p,mode="text2music",seconds=601),code=400)
        self.assertFalse(self.mock.submissions)
    def test_busy(self):
        self.mock.gate.clear()
        self.call("/create",self.p,WAV)
        self.call("/create",self.p,WAV,409)
        self.mock.gate.set()
        self.wait()
        self.assertEqual(len(self.mock.submissions),1)
    def test_resume(self):
        j=self.create("bad json")
        self.assertEqual(j["stage"],"paused")
        self.mock.case=""
        self.call("/resume",j)
        self.wait()
        self.assertEqual(self.call("/jobs")["jobs"][0]["stage"],"ready")
        self.assertEqual(len(self.mock.submissions),1)
    def test_model_failure(self):
        self.assertEqual(self.create("failed")["stage"],"failed")
    def test_partial_download(self):
        self.assertEqual(self.create("bad wav")["stage"],"paused")
        self.assertFalse(list(s.OUT.glob("*.wav")))
    def make_addon(self,rel,marker="adapter_config.json"):
        folder=s.ADDONS/rel
        folder.mkdir(parents=True)
        (folder/marker).write_text("{}")
        return folder
    def test_addon_listing(self):
        self.assertEqual(self.call("/addons")["addons"],[])
        self.make_addon("shawn-style/final")
        self.make_addon("tone-lokr","lokr_weights.safetensors")
        (s.ADDONS/"notes").mkdir()
        (s.ADDONS/"notes"/"readme.txt").write_text("not an adapter")
        self.make_addon(".hidden/x")
        self.make_addon("a/b/c/d/e/too-deep")
        self.assertEqual(sorted(self.call("/addons")["addons"]),["shawn-style/final","tone-lokr"])
    def test_addon_take(self):
        folder=self.make_addon("shawn-style/final")
        j=self.call("/create",dict(self.p,addon="shawn-style/final",addon_scale=.65),WAV)
        self.wait()
        j=self.call("/jobs")["jobs"][0]
        self.assertEqual(j["stage"],"ready")
        self.assertEqual(j["addon"],{"name":"shawn-style/final","path":str(folder),"scale":.65})
        self.assertEqual(self.mock.lora_calls,["status","load","scale","toggle"])
        self.assertEqual(self.mock.lora,dict(ready=True,path=str(folder),use=True,scale=.65))
        self.assertNotIn(b"addon",self.mock.submissions[0])
        self.mock.lora_calls.clear()
        self.call("/create",dict(self.p,addon="shawn-style/final",addon_scale=.9),WAV)
        self.wait()
        self.assertEqual(self.mock.lora_calls,["status","scale","toggle"])
    def test_addon_switch_and_off(self):
        self.make_addon("one")
        two=self.make_addon("two")
        for name in ("one","two"):
            self.call("/create",dict(self.p,addon=name),WAV)
            self.wait()
        self.assertEqual(self.mock.lora_calls[-5:],["status","unload","load","scale","toggle"])
        self.assertEqual(self.mock.lora["path"],str(two))
        self.mock.lora_calls.clear()
        self.call("/create",self.p,WAV)
        self.wait()
        self.assertEqual(self.mock.lora_calls,["status","toggle"])
        self.assertFalse(self.mock.lora["use"])
        self.assertNotIn("addon",self.call("/jobs")["jobs"][0])
    def test_addon_uninitialized(self):
        self.make_addon("one")
        self.mock.lora["ready"]=False
        self.call("/create",self.p,WAV)
        self.wait()
        self.assertEqual(self.mock.lora_calls,["status"])
        self.call("/create",dict(self.p,addon="one"),WAV)
        self.wait()
        self.assertEqual(self.mock.lora_calls[1:],["status","init","status","load","scale","toggle"])
    def test_addon_invalid(self):
        self.make_addon("one")
        for bad in (dict(addon="../one"),dict(addon="missing"),dict(addon="one",addon_scale=1.5)):
            self.call("/create",dict(self.p,**bad),WAV,400)
        self.assertFalse(self.mock.submissions)
        self.assertFalse(self.mock.lora_calls)
    def test_origin(self):
        self.call("/jobs",code=403,Origin="https://example.org")
        self.call("/jobs",code=403,**{"X-Studio":"no"})
if __name__=="__main__":unittest.main()
