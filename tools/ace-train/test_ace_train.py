"""Pipeline checks on synthetic audio and fake folder trees. No Mac, GPU or network needed:
    python3 -B -m unittest test_ace_train   (needs numpy, soundfile, librosa, av)"""
import json, shutil, struct, subprocess, sys, tempfile, unittest
from pathlib import Path

import numpy as np
import soundfile as sf

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import analyze, audio_io, clean, flag_ai, merge_captions, pick_files, pick_stems, prepare, rebalance, transcribe

SR = 48000


def tone(seconds, freq=220.0, amp=0.3, sr=SR, stereo=False):
    t = np.arange(int(seconds * sr)) / sr
    y = (amp * np.sin(2 * np.pi * freq * t)).astype("float32")
    return np.stack([y, y], 1) if stereo else y


def write(path, data, sr=SR):
    path.parent.mkdir(parents=True, exist_ok=True)
    fmt = None if path.suffix.lower() in (".wav", ".flac") else "WAV"   # names only matter for picking
    sf.write(str(path), data, sr, subtype="PCM_16", format=fmt)
    return path


def wav_with_info(path, text, seconds=1.0):
    """A WAV with a LIST/INFO comment chunk, the way some generators tag exports."""
    write(path, tone(seconds))
    raw = path.read_bytes()
    note = b"ICMT" + struct.pack("<I", len(text) + 1) + text.encode() + b"\0" + (b"\0" if (len(text) + 1) % 2 else b"")
    chunk = b"LIST" + struct.pack("<I", 4 + len(note)) + b"INFO" + note
    body = raw[12:] + chunk
    path.write_bytes(b"RIFF" + struct.pack("<I", 4 + len(body)) + b"WAVE" + body)
    return path


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.data = self.root / "data"
        (self.data / "dataset").mkdir(parents=True)

    def tearDown(self):
        self.tmp.cleanup()


class Decode(Base):
    def test_decode_wav_and_mp3(self):
        src = write(self.root / "in.wav", tone(2.0, sr=44100), sr=44100)
        out = audio_io.decode_to_wav(src, self.root / "out.wav")
        info = sf.info(str(out))
        self.assertEqual((info.samplerate, info.channels, info.subtype), (48000, 1, "PCM_16"))
        self.assertAlmostEqual(info.frames / info.samplerate, 2.0, places=2)
        mp3 = self.root / "in.mp3"
        subprocess.run(["ffmpeg", "-loglevel", "error", "-i", str(src), "-ac", "2", str(mp3)], check=True)
        info = sf.info(str(audio_io.decode_to_wav(mp3, self.root / "mp3.wav")))
        self.assertEqual(info.channels, 2)
        self.assertAlmostEqual(info.frames / info.samplerate, 2.0, delta=0.1)

    def test_opus_in_m4a(self):
        src = write(self.root / "in.wav", tone(2.0))
        mp4, m4a = self.root / "memo.mp4", self.root / "memo.m4a"          # MP4 muxer, renamed like a phone memo
        subprocess.run(["ffmpeg", "-loglevel", "error", "-i", str(src), "-c:a", "libopus", "-strict", "-2", str(mp4)],
                       check=True)
        mp4.rename(m4a)
        info = sf.info(str(audio_io.decode_to_wav(m4a, self.root / "memo.wav")))
        self.assertAlmostEqual(info.frames / info.samplerate, 2.0, delta=0.1)

    def test_names(self):
        self.assertEqual(audio_io.clean_name("12\\18\\23 paint: him / bad?"), "12 18 23 paint him bad")
        self.assertEqual(audio_io.category_of("memo - x part 2.wav"), "memo")
        self.assertIsNone(audio_io.category_of("other - x.wav"))


class Pick(Base):
    def test_pick_files(self):
        r = self.root / "icloud"
        for rel in ("Song One.wav", "Unknown Album/Song Two.aif", "1.8.24 idea.m4a", "guitar riff 6.1.wav",
                    "Unknown Album/1.8.24 idea copy.m4a", "Some Artist - Beat Instrumental.mp3",
                    "voicemail-1234.m4a", "notes.wav", "Logic/p1/Audio Files/Bugera#01.wav",
                    "Logic/p1/Audio Files/DI#01.wav", "Logic/p1/p1.logicx/Media/Audio Files/Bugera#01.wav"):
            write(r / rel, tone(1.0 + len(rel) / 100))
        shutil.copyfile(r / "1.8.24 idea.m4a", r / "Unknown Album/1.8.24 idea copy.m4a")  # same size = duplicate
        (self.root / "songs.txt").write_text("# mine\nSong One.wav\nUnknown Album/Song Two.aif\nMissing.wav\n")
        (self.root / "ex.txt").write_text("^notes\n")
        rows = pick_files.main(["--root", str(r), "--songs", str(self.root / "songs.txt"),
                                "--exclude", str(self.root / "ex.txt"), "--out", str(self.data / "m.tsv")])
        got = sorted((c, p.relative_to(r).as_posix()) for c, p in rows)
        self.assertEqual(got, [("guitar", "Logic/p1/Audio Files/Bugera#01.wav"), ("guitar", "guitar riff 6.1.wav"),
                               ("memo", "1.8.24 idea.m4a"), ("song", "Song One.wav"),
                               ("song", "Unknown Album/Song Two.aif")])
        self.assertEqual(len(audio_io.read_tsv(self.data / "m.tsv")), 5)

    def test_pick_stems(self):
        ssd = self.root / "ssd"
        big = tone(40.0)  # ~3.8 MB as 16-bit mono 48 kHz, over the 3 MB floor
        for rel, data in (("A/A.logicx/Media/Audio Files/Main Vx 1#01.wav", big),
                          ("A/A.logicx/Media/Audio Files/Main Vx 1#02.wav", tone(45.0)),
                          ("A/Audio Files/Guitar 1#01.wav", tone(50.0)),
                          ("A/Audio Files/ReAmp 2#01.wav", big),
                          ("A/Audio Files/DI#01.wav", tone(60.0)),
                          ("B/Audio Files/Bass Amp#03.wav", big),
                          ("B/Audio Files/Main Vx 2#01.wav", tone(5.0)),
                          ("DRAKE VOCAL PRESET/Audio Files/Big Drip (lead vocal)#01.wav", big)):
            write(ssd / rel, data)
        best = pick_stems.main(["--root", str(ssd), "--out", str(self.data / "s.tsv")])
        a, b = best[str(ssd / "A")], best[str(ssd / "B")]
        self.assertTrue(a["vocal"][2].endswith("Main Vx 1#02.wav"))
        self.assertTrue(a["guitar"][2].endswith("ReAmp 2#01.wav"))  # amped beats a longer plain take
        self.assertEqual(set(b), {"bass"})                           # 5 s vocal under the size floor
        self.assertEqual(len(best), 2)


class PrepareAndClean(Base):
    def make_manifest(self):
        r = self.root / "Mobile Documents/com~apple~CloudDocs"
        rows = [("song", write(r / "My Song.wav", tone(10.0, stereo=True))),
                ("memo", write(r / "short.wav", tone(3.0))),
                ("guitar", write(self.root / "ssd/Logic/1:8:24/1:8:24.logicx/Media/Audio Files/Guitar 1#01.wav",
                                 tone(6.0)))]
        (self.data / "manifest.tsv").write_text("".join(f"{c}\t{p.stat().st_size}\t{p}\n" for c, p in rows))
        return r

    def test_prepare_split_and_rerun(self):
        self.make_manifest()
        args = ["--data", str(self.data), "--max", "4", "--min", "4", "--root", str(self.root / "ssd")]
        self.assertEqual(prepare.main(args), 0)
        names = sorted(p.name for p in (self.data / "dataset").glob("*.wav"))
        self.assertEqual(names, ["guitar - 1 8 24 Guitar 1 01 part 1.wav", "guitar - 1 8 24 Guitar 1 01 part 2.wav",
                                 "song - My Song part 1.wav", "song - My Song part 2.wav", "song - My Song part 3.wav"])
        self.assertTrue((self.data / "_src/001.wav").exists())               # iCloud copy, original untouched
        rows = audio_io.read_tsv(self.data / "sources.tsv")
        self.assertEqual(len(rows), 5)
        self.assertEqual(rows[0][2], "My Song.wav")
        self.assertAlmostEqual(sum(float(r[4]) for r in rows if r[1] == "song"), 10.0, delta=0.2)
        prepare.main(args)
        self.assertEqual(len(audio_io.read_tsv(self.data / "sources.tsv")), 5)

    def test_clean(self):
        ds = self.data / "dataset"
        write(ds / "memo - loud.wav", tone(3.0))
        write(ds / "memo - silent.wav", np.zeros(SR * 3, "float32"))
        (ds / "memo - silent.lyrics.txt").write_text("[Instrumental]\n")
        write(ds / "guitar - take (s7).wav", tone(3.0, 330))
        write(ds / "guitar - take.wav", tone(3.0, 330))
        for k in range(1, 7):
            write(ds / f"memo - long part {k}.wav", tone(2.0, amp=0.02 * k))
        (self.data / "sources.tsv").write_text("".join(f"memo - long part {k}.wav\tmemo\tlong.m4a\t{k}/6\t2\tx\n"
                                                       for k in range(1, 7)))
        res = clean.main(["--data", str(self.data), "--cap", "4"])
        self.assertEqual((res["silent"], res["dupes"], res["capped"]), (1, 1, 2))
        self.assertTrue((self.data / "_rejected/memo - silent.lyrics.txt").exists())
        self.assertTrue((ds / "guitar - take.wav").exists())
        self.assertFalse((ds / "memo - long part 1.wav").exists())          # quietest parts go
        self.assertTrue((ds / "memo - long part 6.wav").exists())

    def test_rebalance(self):
        ds = self.data / "dataset"
        src = []
        for i in range(5):
            for part in (1, 2):
                name = f"guitar - p{i} {'ReAmp' if i < 2 else 'Guitar 1'} part {part}.wav"
                write(ds / name, tone(1.0))
                src.append(f"{name}\tguitar\tp{i}.wav\t{part}/2\t1\tx\n")
        write(ds / "memo - keep.wav", tone(1.0))
        (self.data / "sources.tsv").write_text("".join(src))
        (self.data / "clean-checked.tsv").write_text("".join(f"{l.split(chr(9))[0]}\t0.{9 if 'part 2' in l else 5}\n" for l in src))
        counts = rebalance.main(["--data", str(self.data), "--cap", "guitar=3"])
        self.assertEqual(counts["guitar"], 3)
        self.assertEqual(counts["memo"], 1)
        left = sorted(p.name for p in ds.glob("guitar*.wav"))
        self.assertIn("guitar - p0 ReAmp part 2.wav", left)
        self.assertIn("guitar - p1 ReAmp part 2.wav", left)
        self.assertTrue(all("part 2" in n for n in left))


class FlagAI(Base):
    def test_markers(self):
        tagged = wav_with_info(self.root / "tagged.wav", "made with suno.com")
        plain = write(self.root / "plain.wav", tone(1.0))
        noise = self.root / "noise.wav"                                     # 'suno' spelled by sample values only
        pcm = (b"suno" * 2000)
        noise.write_bytes(b"RIFF" + struct.pack("<I", 36 + len(pcm)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, SR, SR * 2, 2, 16)
                          + b"data" + struct.pack("<I", len(pcm)) + pcm)
        mp3 = self.root / "tagged.mp3"
        subprocess.run(["ffmpeg", "-loglevel", "error", "-i", str(plain), "-metadata", "comment=Created with Suno",
                        str(mp3)], check=True)
        self.assertEqual(flag_ai.ai_markers(tagged), ["suno"])
        self.assertEqual(flag_ai.ai_markers(plain), [])
        self.assertEqual(flag_ai.ai_markers(noise), [])
        self.assertEqual(flag_ai.ai_markers(mp3), ["suno"])
        self.assertEqual(flag_ai.ai_markers(self.root / "missing.wav"), [])

    def test_move(self):
        tagged = wav_with_info(self.root / "src/AI song.wav", "SUNO export")
        mine = write(self.root / "src/My song.wav", tone(1.0))
        ds = self.data / "dataset"
        for n in ("song - AI song part 1", "song - AI song part 2", "song - My song"):
            write(ds / f"{n}.wav", tone(1.0))
            (ds / f"{n}.json").write_text("{}")
        (self.data / "sources.tsv").write_text(
            f"song - AI song part 1.wav\tsong\tAI song.wav\t1/2\t1\t{tagged}\n"
            f"song - AI song part 2.wav\tsong\tAI song.wav\t2/2\t1\t{tagged}\n"
            f"song - My song.wav\tsong\tMy song.wav\t1/1\t1\t{mine}\n")
        flagged = flag_ai.main(["--data", str(self.data)])
        self.assertEqual(list(flagged), [str(tagged)])
        self.assertEqual(len(list(ds.glob("*.wav"))), 3)                     # report only by default
        flag_ai.main(["--data", str(self.data), "--move"])
        self.assertEqual([p.name for p in ds.glob("*.wav")], ["song - My song.wav"])
        self.assertTrue((self.data / "_held-ai/song - AI song part 2.json").exists())


class Lyrics(unittest.TestCase):
    def seg(self, text, ns=0.05, lp=-0.3, cr=1.2):
        return dict(text=text, no_speech_prob=ns, avg_logprob=lp, compression_ratio=cr)

    def test_hallucinations_become_instrumental(self):
        segs = [self.seg("Thank you."), self.seg(" . . ."), self.seg("piano plays softly"), self.seg("Thank you.")]
        self.assertEqual(transcribe.lyrics_from_segments(segs, strict=False), ("[Instrumental]", 0))

    def test_real_lyrics_kept_repeats_collapsed(self):
        line = "I walk the long road home tonight"
        segs = [self.seg(line)] * 4 + [self.seg("and the river knows my name"), self.seg("unsure", ns=0.9)]
        text, uniq = transcribe.lyrics_from_segments(segs, strict=False)
        self.assertEqual(text.splitlines(), [line, line, "and the river knows my name"])
        self.assertEqual(uniq, 12)

    def test_strict_for_guitar(self):
        segs = [self.seg("hey hey come on now yeah let me hear you sing", lp=-0.8)] * 3
        self.assertEqual(transcribe.lyrics_from_segments(segs, strict=False)[0].count("hey"), 4)
        self.assertEqual(transcribe.lyrics_from_segments(segs, strict=True)[0], "[Instrumental]")


class Analysis(Base):
    def test_key_profiles(self):
        a_minor = np.roll(analyze.MINOR, 9)
        self.assertEqual(analyze.key_of(a_minor)[0], "A minor")
        self.assertEqual(analyze.key_of(np.roll(analyze.MAJOR, 2))[0], "D major")
        self.assertEqual([analyze.fold_bpm(b) for b in (60, 66.4, 240, 128)], [120, 133, 120, 128])

    def test_click_track_and_chord(self):
        sr = 22050
        y = np.zeros(sr * 12, "float32")
        for k in range(24):                                                  # 120 BPM clicks
            i = int(k * 0.5 * sr)
            y[i:i + 400] += np.hanning(400).astype("float32")
        t = np.arange(len(y)) / sr
        for f in (220.0, 261.63, 329.63):                                    # A minor triad
            y += 0.1 * np.sin(2 * np.pi * f * t).astype("float32")
        wav = write(self.data / "dataset/song - test.wav", y, sr=sr)
        meta, conf, *_ = analyze.analyze(wav)
        self.assertAlmostEqual(meta["bpm"], 120, delta=3)
        self.assertEqual(meta.get("keyscale"), "A minor")
        vocal = write(self.data / "dataset/vocal - take.wav", y, sr=sr)
        self.assertNotIn("bpm", analyze.analyze(vocal)[0])


class Merge(Base):
    def test_merge(self):
        ds = self.data / "dataset"
        for name, lyr in (("song - One", "I walk the long road home tonight"),
                          ("memo - Two", "[Instrumental]"), ("guitar - Three", None), ("vocal - Four", "la la sing")):
            write(ds / f"{name}.wav", tone(2.0))
            if lyr:
                (ds / f"{name}.lyrics.txt").write_text(lyr + "\n")
        (ds / "song - One.json").write_text(json.dumps({"bpm": 72, "keyscale": "A minor", "timesignature": "4", "language": "en"}))
        labeled = {"metadata": {"name": "x"}, "samples": [
            {"id": "abc12345", "filename": "song - One.wav", "audio_path": "/old/path.wav",
             "caption": "Slow trip-hop with dusty keys. " + "Very long sentence about the mix. " * 40,
             "genre": "trip hop", "bpm": 90, "keyscale": "C major", "duration": 2}]}
        lab = self.root / "labeled.json"
        lab.write_text(json.dumps(labeled))
        voice = "Soulful baritone vocal with falsetto lifts"
        out = self.data / "dataset.json"
        res = merge_captions.main(["--data", str(self.data), "--labeled", str(lab), "--out", str(out), "--relative",
                                   "--voice", str(self.write_text("voice.txt", voice))])
        s = {x["filename"]: x for x in json.loads(out.read_text())["samples"]}
        one = s["song - One.wav"]
        self.assertEqual(one["id"], "abc12345")
        self.assertTrue(one["caption"].startswith("finished studio mix. Slow trip-hop with dusty keys."))
        self.assertTrue(one["caption"].endswith(voice + "."))
        self.assertLessEqual(len(one["caption"]), merge_captions.MAX_CAPTION + 2)
        self.assertEqual((one["bpm"], one["keyscale"], one["is_instrumental"], one["language"]), (72, "A minor", False, "en"))
        self.assertEqual(one["audio_path"], "dataset/song - One.wav")
        self.assertNotIn(voice, s["memo - Two.wav"]["caption"])                # no singing, no voice tag
        self.assertTrue(s["memo - Two.wav"]["is_instrumental"])
        self.assertEqual(s["guitar - Three.wav"]["caption"], "raw solo electric guitar recording through an amp, no band.")
        self.assertIn(voice, s["vocal - Four.wav"]["caption"])
        self.assertEqual(s["vocal - Four.wav"]["duration"], 2)
        self.assertFalse(res["metadata"]["all_instrumental"])
        self.assertEqual(json.loads(lab.read_text()), labeled)                 # input untouched
        with self.assertRaises(SystemExit):
            merge_captions.main(["--data", str(self.data), "--labeled", str(lab), "--out", str(lab)])

    def write_text(self, name, text):
        p = self.root / name
        p.write_text(text)
        return p


class PodCaptions(unittest.TestCase):
    def test_label_resumes_skips_and_applies(self):
        import tempfile
        import apply_captions, label_pod
        names = ["song - a.flac", "guitar - b.flac", "memo - c.flac"]
        samples = [dict(filename=n, is_instrumental=n.startswith("guitar"), lyrics="x", bpm=90, keyscale="C major") for n in names]
        with tempfile.TemporaryDirectory() as d:
            out = Path(d) / "labeled.json"
            calls = []

            def cap(path):
                calls.append(path.name)
                if path.name == names[2]:
                    raise RuntimeError("bad clip")
                return "Warm sound.", "soul"
            self.assertEqual(label_pod.label(samples, Path(d), out, cap), (2, [names[2]]))
            calls.clear()
            label_pod.label(samples, Path(d), out, cap)
            self.assertEqual(calls, [names[2]])  # finished clips are not paid for twice
            r = apply_captions.apply({"samples": samples}, json.loads(out.read_text()), "Baritone voice")["samples"]
        self.assertEqual(r[0]["caption"], "finished studio mix. Warm sound. Baritone voice.")
        self.assertNotIn("Baritone", r[1]["caption"])
        self.assertIn("voice memo", r[2]["caption"])
        self.assertEqual((r[0]["bpm"], r[0]["lyrics"]), (90, "x"))

    def test_label_time_limit(self):
        import tempfile, itertools
        import label_pod
        t = itertools.count(0, 50)
        with tempfile.TemporaryDirectory() as d:
            n, _ = label_pod.label([dict(filename=str(i)) for i in range(9)], Path(d), Path(d) / "o.json",
                                   lambda p: ("c", ""), stop_after=120, clock=lambda: next(t))
        self.assertEqual(n, 2)


class Pack(unittest.TestCase):
    def test_lossless_and_tidy(self):
        import tempfile
        import pack
        import soundfile as sf
        with tempfile.TemporaryDirectory() as d:
            ds, out = Path(d) / "ds", Path(d) / "out"
            ds.mkdir()
            x = (np.random.default_rng(1).integers(-9000, 9000, (4800, 2))).astype("int16")
            for n in ("memo - v1.1.wav", "song - b.wav"):
                sf.write(ds / n, x, 48000, subtype="PCM_16")
            js = {"metadata": {}, "samples": [{"filename": "memo - v1.1.wav"}, {"filename": "song - b.wav"}]}
            pack.pack(ds, js, None, out)
            y, _ = sf.read(out / "dataset" / "memo - v1.1.flac", dtype="int16")
            self.assertTrue((x == y).all())
            js["samples"].pop()
            pack.pack(ds, js, None, out)
            self.assertEqual([f.name for f in (out / "dataset").iterdir()], ["memo - v1.1.flac"])
            self.assertTrue((ds / "song - b.wav").exists())
            self.assertEqual(json.loads((out / "dataset.json").read_text())["samples"][0]["filename"], "memo - v1.1.flac")


class Consistent(unittest.TestCase):
    def test_drops_what_the_clip_is_not(self):
        from caption_text import compose
        c = compose("memo", "A gentle instrumental piece led by a clean piano. It is calm.", "Baritone", True)
        self.assertEqual(c, "lo-fi phone voice memo sketch, roomy and raw. Baritone.")
        c = compose("guitar", "A gritty riff with heavy distortion. Drums drive the song. Dark mood.", "Baritone", False)
        self.assertIn("gritty riff", c)
        self.assertIn("Dark mood", c)
        self.assertNotIn("Drums", c)
        c = compose("song", "An instrumental duet of violin and guitar. It soars.", "Baritone", True)
        self.assertNotIn("violin", c)
        self.assertNotIn("soars", c)
        c = compose("song", "An instrumental duet of violin and guitar of increasing force.", "Baritone", True)
        self.assertNotIn("violin", c)
        c = compose("guitar", "Sharp, organic, upbeat strings ring out.", "Baritone", False)
        self.assertIn("Sharp, organic, upbeat strings", c)
        c = compose("song", "A soulful male voice over drums and piano.", "Baritone", True)
        self.assertIn("over drums and piano", c)


if __name__ == "__main__":
    unittest.main()
