import io, math, os, struct, tempfile, unittest, wave, json, threading
from pathlib import Path
from unittest.mock import patch
import match, bridge, studio

def wav(gain,hi=.3):
    b=io.BytesIO()
    with wave.open(b,'wb') as w:
        w.setparams((1,2,44100,0,'NONE',''))
        w.writeframes(b''.join(struct.pack('<h',round(gain*(math.sin(2*math.pi*110*i/44100)+hi*math.sin(2*math.pi*3800*i/44100)))) for i in range(176400)))
    return b.getvalue()

class Compare(unittest.TestCase):
    def test_chain(self):
        with tempfile.TemporaryDirectory() as tmp,patch.dict(os.environ,HOME=tmp):
            p=Path(tmp)/'Library/GHS FX Companion/KnownPlugins.xml'
            p.parent.mkdir(parents=True)
            p.write_text('<KNOWNPLUGINS><PLUGIN name="Pro-Q 3" manufacturer="T" format="VST3"/><PLUGIN name="EQ" format="VST3" isInstrument="1"/></KNOWNPLUGINS>')
            self.assertEqual(len(match.inventory()),1)
            a=Path(tmp)/'a.wav'
            def scan(data):
                a.write_bytes(data)
                return match.measure(a,4)
            first=scan(wav(8000))
            second=scan(wav(4000))
            r=match.compare(first,second,match.inventory())
            self.assertAlmostEqual(r['level_delta'],-6,delta=.15)
            self.assertFalse(r['stages'])
            third=scan(wav(8000,1))
            eq=match.compare(first,third,match.inventory())['stages'][0]
            self.assertEqual(eq['candidates'][0]['plugin'],'Pro-Q 3')
            with self.assertRaises(ValueError):scan(wav(0))
            with self.assertRaises(ValueError):bridge.run('ghs_mix_plan',{'id':'../bad'})


class Handoff(unittest.TestCase):
    def test_round_trip(self):
        import http.client, subprocess
        with tempfile.TemporaryDirectory() as tmp,patch.dict(os.environ,HOME=tmp),patch.object(studio,'BASE',Path(tmp)/'Music/GHS/Studio'):
            server=studio.ThreadingHTTPServer(('127.0.0.1',0),studio.Handler)
            self.addCleanup(server.server_close)
            self.addCleanup(server.shutdown)
            threading.Thread(target=server.serve_forever,daemon=True).start()
            a,b=wav(8000),wav(4000)
            with patch.object(studio,'PORT',server.server_port):
                for publish in [False,True]:
                    httpc=http.client.HTTPConnection('127.0.0.1',studio.PORT)
                    body=(json.dumps(dict(bytes=len(a),publish=publish))+'\n').encode()+a+b
                    httpc.request('POST','/compare',body,{'X-Studio':studio.TOKEN})
                    result=json.load(httpc.getresponse())
                    self.assertIn('level_delta',result,result)
                    self.assertEqual((studio.BASE/'Flowave').exists(),publish)
                    httpc.close()
            q=dict(jsonrpc='2.0',id=1,method='tools/call',params=dict(name='ghs_mix_plan',arguments=dict(id=result['id'])))
            reply=json.loads(subprocess.check_output(['bash',str(Path(__file__).with_name('Start'))],input=json.dumps(q)+'\n',text=True))['result']
            self.assertFalse(reply['isError'],reply)
            plan=json.loads(reply['content'][0]['text'])
            self.assertEqual(Path(plan['source_path']).read_bytes(),a)
