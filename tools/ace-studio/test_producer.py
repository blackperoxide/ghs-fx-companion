import concurrent.futures
import os
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import producer as p


class Planner(unittest.TestCase):
    def setUp(self):
        tmp=tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root=Path(tmp.name)

    def change(self,action,amount,**kwargs):
        return p.budget(self.root,dict(action=action,amount=amount,**kwargs))

    def test_locked(self):
        self.assertEqual(p.budget(self.root,{})['available'],0)
        with self.assertRaises(ValueError):
            self.change('reserve','1',query='test')

    def test_invalid(self):
        for n in ['','NaN',-2,None,'-1','0.0001','1e5','+2','0.2 ']:
            with self.assertRaises(ValueError):
                self.change('limit',n)

    def test_overrun_and_stale(self):
        self.change('limit','2.1')
        ticket=self.change('reserve','2.1',query='Q')
        self.assertEqual(ticket['available'],0)
        with self.assertRaises(ValueError):
            self.change('settle','0',id=999)
        self.assertEqual(self.change('settle','2.101',id=ticket['pending'])['available'],-0.001)
        with self.assertRaises(ValueError):
            self.change('reserve','1',query='other')

    def test_duplicate(self):
        self.change('limit','10')
        self.change('reserve','1',query='Find   SSL')
        self.change('settle','0',id=1)
        self.change('reserve','1',query='Find SSL')
        self.change('settle','0.5',id=2)
        with self.assertRaises(ValueError):
            self.change('reserve','1',query=' find ssl  ')
        self.assertEqual(p.budget(self.root,{})['spent'],0.5)

    def test_concurrent(self):
        self.change('limit','10')
        def send(i):
            try:return self.change('reserve','1',query=str(i))
            except ValueError:return None
        with concurrent.futures.ThreadPoolExecutor(4) as pool:
            self.assertEqual(sum(bool(x) for x in pool.map(send,range(5))),1)

    @patch('producer.executable',return_value='/example/claude')
    @patch('producer.subprocess.run')
    def test_optin(self,run,exe):
        with self.assertRaises(ValueError):p.advise(dict(brief='a'))
        run.assert_not_called()
        run.return_value.stdout='revised'
        with patch.dict(os.environ,ACESTEP_API_KEY='secret',ANTHROPIC_API_KEY='private'):
            self.assertEqual(p.advise(dict(brief='riff',approved=True))['direction'],'revised')
        args,kw=run.call_args
        self.assertEqual(kw['input'],'riff')
        self.assertNotIn('ACESTEP_API_KEY',kw['env'])
        self.assertNotIn('ANTHROPIC_API_KEY',kw['env'])
        self.assertIn('--restricted',args[0])
        self.assertNotIn('riff',args[0])
        run.side_effect=subprocess.TimeoutExpired('claude',90)
        with self.assertRaises(ValueError):p.advise(dict(brief='a',approved=True))
        self.assertEqual(run.call_count,2)

if __name__=='__main__':unittest.main()
