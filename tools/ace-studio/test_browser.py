"""Optional smoke test. Needs Playwright and Chromium. Uses no paid services."""
import tempfile
import threading
import unittest
from pathlib import Path
import shutil
import studio as s
import test_studio as ts

class Browser(unittest.TestCase):
    def test_workflow(self):
        try: from playwright.sync_api import sync_playwright
        except ImportError:self.skipTest('Playwright optional')
        original=s.BASE,s.OUT,s.PORT,s.API
        with tempfile.TemporaryDirectory() as tmp, sync_playwright() as pw:
            mock=ts.server(ts.Mock)
            mock.gate=threading.Event()
            mock.gate.set()
            mock.case=''
            mock.submissions=[]
            mock.lora_calls=[]
            mock.lora=dict(ready=True,path=None,use=False,scale=1.0)
            web=ts.server(s.Handler)
            s.PORT,s.API=web.server_port,mock.server_port
            s.BASE=Path(tmp)
            s.OUT=s.BASE/'ACE Renders'
            s.OUT.mkdir()
            try:
                installed=Path(pw.chromium.executable_path).exists()
                if not installed and not shutil.which('google-chrome'):self.skipTest('Install Playwright Chromium or Google Chrome')
                b=pw.chromium.launch(executable_path=None if installed else shutil.which('google-chrome'))
                page=b.new_page(bypass_csp=True)
                page.set_default_timeout(4000)
                errors=[]
                page.on('pageerror',lambda e:errors.append(str(e)))
                page.on('dialog',lambda d:d.accept())
                page.goto('http://127.0.0.1:%d/'%s.PORT)
                page.locator('#file').set_input_files(dict(name='kit.wav',mimeType='audio/wav',buffer=ts.WAV))
                page.wait_for_function('document.querySelector("#sourceMeter").textContent.includes("Silent")')
                page.fill('#notes','Leave a rest before the chorus')
                page.click('#draft')
                page.click('#apply')
                self.assertIn('rest before',page.input_value('#prompt'))
                page.click('#advisor summary')
                page.click('#prepare')
                self.assertNotIn('kit.wav',page.input_value('#brief'))
                page.click('#research summary')
                page.fill('#cap','8')
                page.click('#limit')
                page.fill('#question','Example')
                page.fill('#reserve','3')
                page.click('#book')
                page.wait_for_selector('#settle')
                page.reload()
                page.click('#research summary')
                page.fill('#actual','3.1')
                page.click('#settle')
                page.wait_for_function('document.querySelector("#balance").textContent.includes("4.9")')
                page.click('#text')
                page.click('#go')
                page.get_by_text('Check levels').click(timeout=9000)
                page.wait_for_function('document.querySelector(".comparison").textContent.includes("RMS")')
                page.get_by_text('Reuse settings').click()
                for w in [390,1280]:
                    page.set_viewport_size(dict(width=w,height=850))
                    self.assertTrue(page.evaluate('document.documentElement.scrollWidth<=innerWidth'))
                self.assertEqual(errors,[])
                self.assertEqual(len(mock.submissions),1)
                b.close()
            finally:
                for server in (mock,web):
                    server.shutdown()
                    server.server_close()
                s.BASE,s.OUT,s.PORT,s.API=original

if __name__=='__main__':unittest.main()
