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
    def do_GET(self):
        if self.path=="/health":data=b'{"data":{"status":"ok"}}'
        else:data=WAV if self.server.case!="bad wav" else WAV[:-99]
        self.send_response(200)
        self.end_headers()
        self.wfile.write(data)
    def do_POST(self):
        data=self.rfile.read(int(self.headers["Content-Length"]))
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
        s.OUT.mkdir()
        self.mock.case=""
        self.mock.submissions=[]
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
    def test_origin(self):
        self.call("/jobs",code=403,Origin="https://example.org")
        self.call("/jobs",code=403,**{"X-Studio":"no"})
if __name__=="__main__":unittest.main()
