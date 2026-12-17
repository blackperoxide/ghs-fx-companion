"""Local reference comparison. FFmpeg handles the DSP in a streaming pass."""
from pathlib import Path
import math, os, re, shutil, subprocess, xml.etree.ElementTree as ET

BANDS = ['Sub <60','Bass 60–150','Body 150–400','Mids 400–2k','Presence 2–5k','Detail 5–10k','Air >10k']
RULES = {
    'EQ': r'pro[- ]?q|\beq\d*\b|pultec|equilibrium|kirchhoff|precision equalizer|equalizer|massive passive',
    'Compression': r'pro[- ]?c\s*\d|compressor|\b1176|la[- ]?2a|api 2500|distressor|townhouse',
    'Limiter': r'pro[- ]?l\s*\d|limiter|maximizer|limitless|\bl[123] ultramaximizer'
}

def inventory():
    for base in ('Library','Library/Application Support'):
        file = Path.home()/base/'GHS FX Companion/KnownPlugins.xml'
        if not file.is_file() or file.stat().st_size > 32*1024**2: continue
        try: root = ET.parse(file)
        except ET.ParseError: continue
        result = []
        for node in root.iter('PLUGIN'):
            a = node.attrib
            name = a.get('name','').strip()
            if not name or a.get('isInstrument','0').lower() in ('1','true') or 'ghs fx companion' in name.lower(): continue
            if a.get('format') not in ('VST3','AudioUnit','AU'): continue
            result.append(dict(plugin=name,brand=a.get('manufacturer',''),format=a['format']))
        return sorted(result,key=lambda x:x['format']!='VST3')
    return []

def measure(file, duration):
    ff = shutil.which('ffmpeg')
    if not ff: raise ValueError('Install FFmpeg with Homebrew (brew install ffmpeg), then reopen Studio.')
    if not 3 <= duration <= 1200: raise ValueError('Choose a passage between 3 seconds and 20 minutes.')
    labels = ''.join('[b%d]'%i for i in range(7))
    graph = ('[0:a]aresample=48000:osf=fltp,asplit=3[m][b][f];'
             '[m]ebur128=peak=true:framelog=verbose,anullsink;'
             '[b]acrossover=split=60 150 400 2000 5000 10000:order=8th'+labels+';')
    for i in range(8):
        graph += ('[b%d]'%i if i<7 else '[f]')+'astats@r%d=measure_perchannel=none:measure_overall=RMS_level'%i
        if i<7: graph += ',anullsink;'
    proc = subprocess.run([ff,'-nostdin','-hide_banner','-nostats','-xerror','-f','wav','-i',str(file),
        '-filter_complex',graph,'-f','null','-'],stderr=subprocess.PIPE,text=True,timeout=240,
        env=dict(os.environ,LC_ALL='C'))
    def value(pattern):
        vals = re.findall(pattern, proc.stderr)
        if proc.returncode or not vals: raise ValueError('Cannot measure this WAV. Check FFmpeg filters, audio format and signal level.')
        return float(vals[-1])
    loud = value(r'\bI:\s+(-?[\d.]+) LUFS')
    if loud <= -69.9: raise ValueError('Signal below loudness gate. Choose a louder passage.')
    levels = [value(r'astats@r%d [^\n]+RMS level dB:\s+(-?[\d.]+)'%i) for i in range(8)]
    peak = value(r'Peak:\s+(-?[\d.]+) dBFS')
    return dict(seconds=round(duration,2),LUFS=loud,dBTP=peak,LRA=value(r'LRA:\s+([\d.]+) LU'),
                PLR=round(peak-loud,1),RMS=round(levels[-1],2),bands=[round(v-levels[-1],2) for v in levels[:7]])

def compare(src, ref, plugins):
    stages = []
    def add(role, hint):
        candidates = [p for p in plugins if re.search(RULES[role],p['plugin'],re.I)][:4]
        stages.append(dict(name=role,category=role,candidates=candidates,starting_point=hint))
    delta = [round(b-a,2) for a,b in zip(src['bands'],ref['bands'])]
    usable = [i for i,d in enumerate(delta) if abs(d)>=1.5 and min(src['bands'][i],ref['bands'][i])>-46]
    moves = [BANDS[i]+' Hz %+.1f dB'%max(-2,min(2,delta[i]*.45))
             for i in sorted(usable,key=lambda i:-abs(delta[i]))[:2]]
    if moves: add('EQ','Broad curves, Q ≈ 0.7. Try '+', '.join(moves))
    if src['PLR']-ref['PLR']>=2:
        add('Compression','Start at 1.5:1, attack 25 ms, release 120 ms. Set threshold for 1–2 dB reduction.')
    gain = round(ref['LUFS']-src['LUFS'],1)
    if src['dBTP'] + max(gain,0)>-1:
        add('Limiter','For a final mix only. Enable true peak if supported, ceiling −1 dBTP. Reduce input if reduction exceeds 2 dB.')
    return dict(source=src,reference=ref,labels=BANDS,delta=delta,level_delta=gain,inventory_count=len(plugins),
        stages=stages,trim_before_fx_db=round(min(0,-1-src['dBTP']),1),
        audition='Attenuate the louder file by %.1f dB for comparison.'%abs(gain) if gain else 'Levels already match.',
        dynamics='Try less compression on the original tracks.' if src['PLR']<ref['PLR']-2 else '')
