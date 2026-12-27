#include "ArrangementImport.h"
#include <algorithm>
#include <map>
#include <vector>

namespace ArrangementImport
{
    namespace
    {
        constexpr int guitarOpen[6] = { 40, 45, 50, 55, 59, 64 }; // E2 A2 D3 G3 B3 E4
        constexpr int bassOpen[4] = { 28, 33, 38, 43 };          // E1 A1 D2 G2

        struct RawNote
        {
            double time = 0, sustain = 0;
            int string = 0, fret = 0, flags = 0;
            int chordEvent = -1;
            bool linkNext = false;
        };

        struct ChordEvent { double time; int templateId; };
        struct Anchor { double time; int fret; double width; };

        struct Collected
        {
            std::vector<RawNote> notes;
            std::vector<ChordEvent> chords;
            std::vector<Anchor> anchors;
        };

        struct ChordTemplate { juce::String name; int frets[6] { -1, -1, -1, -1, -1, -1 }; };

        bool on(const juce::XmlElement& e, const char* attr) { return e.getIntAttribute(attr, 0) > 0; }

        int flagsOf(const juce::XmlElement& e)
        {
            int f = 0;
            if (on(e, "hammerOn")) f |= hammerOn;
            if (on(e, "pullOff")) f |= pullOff;
            if (e.getIntAttribute("slideTo", -1) >= 0 || e.getIntAttribute("slideUnpitchTo", -1) >= 0) f |= slide;
            if (e.getDoubleAttribute("bend", 0.0) > 0.0 || e.getChildByName("bendValues") != nullptr) f |= bend;
            if (on(e, "palmMute")) f |= palmMute;
            if (on(e, "harmonic")) f |= harmonic;
            if (on(e, "harmonicPinch")) f |= pinchHarmonic;
            if (on(e, "mute") || on(e, "fretHandMute")) f |= fretHandMute;
            if (on(e, "tremolo")) f |= tremolo;
            if (on(e, "vibrato")) f |= vibrato;
            if (on(e, "accent")) f |= accent;
            if (on(e, "tap")) f |= tap;
            return f;
        }

        bool inRange(double t, double t0, double t1) { return t >= t0 - 1e-6 && t < t1 - 1e-6; }

        /** Notes, chords and anchors from one difficulty level (or the transcription track) within [t0, t1). */
        void collect(const juce::XmlElement& level, double t0, double t1,
                     const std::vector<ChordTemplate>& templates, Collected& out)
        {
            if (auto* notes = level.getChildByName("notes"))
                for (auto* n : notes->getChildWithTagNameIterator("note"))
                {
                    const double t = n->getDoubleAttribute("time");
                    if (!inRange(t, t0, t1) || on(*n, "ignore"))
                        continue;
                    RawNote r;
                    r.time = t;
                    r.sustain = n->getDoubleAttribute("sustain", 0.0);
                    r.string = n->getIntAttribute("string", 0);
                    r.fret = n->getIntAttribute("fret", 0);
                    r.flags = flagsOf(*n);
                    r.linkNext = on(*n, "linkNext");
                    out.notes.push_back(r);
                }

            if (auto* chords = level.getChildByName("chords"))
                for (auto* c : chords->getChildWithTagNameIterator("chord"))
                {
                    const double t = c->getDoubleAttribute("time");
                    if (!inRange(t, t0, t1) || on(*c, "ignore"))
                        continue;
                    const int templateId = c->getIntAttribute("chordId", -1);
                    const int event = (int) out.chords.size();
                    out.chords.push_back({ t, templateId });
                    const int chordFlags = flagsOf(*c);

                    bool any = false;
                    for (auto* cn : c->getChildWithTagNameIterator("chordNote"))
                    {
                        RawNote r;
                        r.time = t;
                        r.sustain = cn->getDoubleAttribute("sustain", 0.0);
                        r.string = cn->getIntAttribute("string", 0);
                        r.fret = cn->getIntAttribute("fret", 0);
                        r.flags = flagsOf(*cn) | chordFlags;
                        r.linkNext = on(*cn, "linkNext");
                        r.chordEvent = event;
                        out.notes.push_back(r);
                        any = true;
                    }
                    // Repeated ("high density") chords often carry no chordNotes: use the template's shape.
                    if (!any && juce::isPositiveAndBelow(templateId, (int) templates.size()))
                        for (int s = 0; s < 6; ++s)
                            if (templates[(size_t) templateId].frets[s] >= 0)
                            {
                                RawNote r;
                                r.time = t;
                                r.string = s;
                                r.fret = templates[(size_t) templateId].frets[s];
                                r.flags = chordFlags;
                                r.chordEvent = event;
                                out.notes.push_back(r);
                            }
                }

            if (auto* anchors = level.getChildByName("anchors"))
                for (auto* a : anchors->getChildWithTagNameIterator("anchor"))
                {
                    const double t = a->getDoubleAttribute("time");
                    if (inRange(t, t0, t1))
                        out.anchors.push_back({ t, a->getIntAttribute("fret", 1), a->getDoubleAttribute("width", 4.0) });
                }
        }

        const juce::XmlElement* findLevel(const juce::XmlElement& levels, int difficulty)
        {
            for (auto* l : levels.getChildWithTagNameIterator("level"))
                if (l->getIntAttribute("difficulty", -2) == difficulty)
                    return l;
            return nullptr;
        }

        juce::String textOf(const juce::XmlElement& root, const char* tag)
        {
            if (auto* e = root.getChildByName(tag))
                return e->getAllSubText().trim();
            return {};
        }
    }

    Result parse(const juce::String& xmlText, const juce::String& fallbackTitle)
    {
        Result result;
        auto root = juce::XmlDocument::parse(xmlText);
        if (root == nullptr)
        {
            result.error = "Not readable XML.";
            return result;
        }
        if (!root->hasTagName("song") || root->getChildByName("levels") == nullptr)
        {
            result.error = "Not a guitar/bass arrangement (vocals and showlights files are skipped).";
            return result;
        }

        // --- what the arrangement is ---
        const auto arrangementName = textOf(*root, "arrangement");
        bool isBass = arrangementName.containsIgnoreCase("bass");
        if (auto* props = root->getChildByName("arrangementProperties"))
            isBass = isBass || on(*props, "pathBass");
        const int stringCount = isBass ? 4 : 6;

        int offsets[6] = { 0, 0, 0, 0, 0, 0 };
        if (auto* tuning = root->getChildByName("tuning"))
            for (int s = 0; s < 6; ++s)
                offsets[s] = tuning->getIntAttribute("string" + juce::String(s), 0);
        const int capo = juce::jmax(0, textOf(*root, "capo").getIntValue());

        std::vector<ChordTemplate> templates;
        if (auto* cts = root->getChildByName("chordTemplates"))
            for (auto* ct : cts->getChildWithTagNameIterator("chordTemplate"))
            {
                ChordTemplate t;
                t.name = ct->getStringAttribute("displayName", ct->getStringAttribute("chordName"));
                if (t.name.isEmpty())
                    t.name = ct->getStringAttribute("chordName");
                for (int s = 0; s < 6; ++s)
                    t.frets[s] = ct->getIntAttribute("fret" + juce::String(s), -1);
                templates.push_back(t);
            }

        // --- the notes: the full-difficulty version of every phrase ---
        Collected c;
        const auto& levels = *root->getChildByName("levels");
        const int levelCount = levels.getNumChildElements();

        if (levelCount == 1)
        {
            collect(*levels.getChildElement(0), -1.0e9, 1.0e9, templates, c);
        }
        else if (levelCount > 1)
        {
            // Dynamic-difficulty charts: each phrase iteration takes its notes
            // from that phrase's highest level.
            std::vector<int> maxDifficulty;
            if (auto* phrases = root->getChildByName("phrases"))
                for (auto* p : phrases->getChildWithTagNameIterator("phrase"))
                    maxDifficulty.push_back(p->getIntAttribute("maxDifficulty", 0));

            std::vector<std::pair<double, int>> iterations;
            if (auto* pis = root->getChildByName("phraseIterations"))
                for (auto* pi : pis->getChildWithTagNameIterator("phraseIteration"))
                    iterations.push_back({ pi->getDoubleAttribute("time"), pi->getIntAttribute("phraseId", 0) });
            std::sort(iterations.begin(), iterations.end());

            if (iterations.empty())
            {
                int top = 0;
                for (auto* l : levels.getChildWithTagNameIterator("level"))
                    top = juce::jmax(top, l->getIntAttribute("difficulty", 0));
                if (auto* l = findLevel(levels, top))
                    collect(*l, -1.0e9, 1.0e9, templates, c);
            }
            else
            {
                for (size_t i = 0; i < iterations.size(); ++i)
                {
                    const double t0 = i == 0 ? -1.0e9 : iterations[i].first;
                    const double t1 = i + 1 < iterations.size() ? iterations[i + 1].first : 1.0e9;
                    const int phraseId = iterations[i].second;
                    int difficulty = juce::isPositiveAndBelow(phraseId, (int) maxDifficulty.size()) ? maxDifficulty[(size_t) phraseId] : 0;
                    const juce::XmlElement* level = nullptr;
                    while (level == nullptr && difficulty >= 0)
                        level = findLevel(levels, difficulty--);
                    if (level != nullptr)
                        collect(*level, t0, t1, templates, c);
                }
            }
        }

        // Some charts keep the full transcription separately - use it if the levels gave nothing.
        if (c.notes.empty())
            if (auto* tt = root->getChildByName("transcriptionTrack"))
                collect(*tt, -1.0e9, 1.0e9, templates, c);

        if (c.notes.empty())
        {
            result.error = "No notes found in this arrangement.";
            return result;
        }

        // --- tidy: linked notes are one held note, not a new pluck ---
        std::sort(c.notes.begin(), c.notes.end(), [](const RawNote& a, const RawNote& b)
                  { return a.time != b.time ? a.time < b.time : a.string < b.string; });
        std::vector<RawNote> notes;
        std::map<int, size_t> linkedFrom; // string -> index in `notes` of a note that links on
        for (const auto& n : c.notes)
        {
            if (n.string < 0 || n.string >= stringCount)
                continue;
            if (auto it = linkedFrom.find(n.string); it != linkedFrom.end())
            {
                auto& held = notes[it->second];
                held.sustain = juce::jmax(held.sustain, n.time + n.sustain - held.time);
                held.flags |= n.flags & (slide | bend | vibrato);
                if (!n.linkNext)
                    linkedFrom.erase(it);
                continue;
            }
            notes.push_back(n);
            if (n.linkNext)
                linkedFrom[n.string] = notes.size() - 1;
        }

        // --- build the chart ---
        juce::Array<juce::var> tuningVar;
        int open[6];
        for (int s = 0; s < stringCount; ++s)
        {
            open[s] = (isBass ? bassOpen[s] : guitarOpen[s]) + offsets[s];
            tuningVar.add(open[s]);
        }

        juce::Array<juce::var> noteVars;
        for (const auto& n : notes)
        {
            // Under a capo an open string sounds (and is shown) at the capo fret.
            const int fret = n.fret == 0 && capo > 0 ? capo : juce::jmax(0, n.fret);
            const double dur = n.sustain > 0.05 ? n.sustain : 0.12;
            noteVars.add(juce::Array<juce::var> {
                std::round(n.time * 1000) / 1000, std::round(dur * 1000) / 1000,
                open[n.string] + fret, n.string, fret, n.flags, n.chordEvent });
        }

        juce::Array<juce::var> chordVars;
        for (const auto& ch : c.chords)
        {
            const auto name = juce::isPositiveAndBelow(ch.templateId, (int) templates.size())
                                  ? templates[(size_t) ch.templateId].name : juce::String();
            chordVars.add(juce::Array<juce::var> { std::round(ch.time * 1000) / 1000, name });
        }

        std::sort(c.anchors.begin(), c.anchors.end(), [](const Anchor& a, const Anchor& b) { return a.time < b.time; });
        juce::Array<juce::var> anchorVars;
        for (const auto& a : c.anchors)
            anchorVars.add(juce::Array<juce::var> { std::round(a.time * 1000) / 1000, a.fret, a.width });

        juce::Array<juce::var> sectionVars;
        if (auto* sections = root->getChildByName("sections"))
            for (auto* s : sections->getChildWithTagNameIterator("section"))
            {
                auto name = s->getStringAttribute("name").replaceCharacter('_', ' ');
                name = name.substring(0, 1).toUpperCase() + name.substring(1);
                sectionVars.add(juce::Array<juce::var> { std::round(s->getDoubleAttribute("startTime") * 1000) / 1000, name });
            }

        double bpm = textOf(*root, "averageTempo").getDoubleValue();
        if (bpm <= 0)
        {
            std::vector<double> beats;
            if (auto* eb = root->getChildByName("ebeats"))
                for (auto* b : eb->getChildWithTagNameIterator("ebeat"))
                    beats.push_back(b->getDoubleAttribute("time"));
            if (beats.size() > 2)
                bpm = 60.0 * (double) (beats.size() - 1) / (beats.back() - beats.front());
        }

        auto title = textOf(*root, "title");
        if (title.isEmpty())
            title = fallbackTitle;
        const auto artist = textOf(*root, "artistName");
        const auto instrument = isBass ? juce::String("Bass")
                              : arrangementName.isNotEmpty() ? arrangementName + " guitar" : juce::String("Guitar");

        auto* o = new juce::DynamicObject();
        o->setProperty("riffChart", 1);
        o->setProperty("title", artist.isNotEmpty() ? artist + " - " + title : title);
        o->setProperty("instrument", instrument);
        o->setProperty("bpm", bpm > 0 ? std::round(bpm) : 120.0);
        o->setProperty("source", "arrangement-xml");
        o->setProperty("part", "");
        o->setProperty("backing", juce::Array<juce::var>());
        o->setProperty("notes", noteVars);
        o->setProperty("positions", true); // notes carry real string/fret
        o->setProperty("tuning", tuningVar);
        o->setProperty("capo", capo);
        o->setProperty("stringCount", stringCount);
        o->setProperty("chords", chordVars);
        o->setProperty("anchors", anchorVars);
        o->setProperty("sections", sectionVars);
        o->setProperty("arrangement", arrangementName);
        result.chart = juce::var(o);
        return result;
    }

    juce::Array<juce::File> findArrangementFiles(const juce::File& fileOrFolder)
    {
        auto looksLikeArrangement = [](const juce::File& f)
        {
            juce::FileInputStream in(f);
            if (!in.openedOk())
                return false;
            juce::MemoryBlock start;
            in.readIntoMemoryBlock(start, 4000);
            const auto head = start.toString();
            return head.contains("<song") && !head.contains("<vocals") && !head.contains("<showlights");
        };

        juce::Array<juce::File> found;
        if (fileOrFolder.existsAsFile())
        {
            if (fileOrFolder.hasFileExtension("xml"))
                found.add(fileOrFolder);
            return found;
        }
        for (const auto& dir : { fileOrFolder, fileOrFolder.getChildFile("arrangements") })
            if (dir.isDirectory())
                for (const auto& f : dir.findChildFiles(juce::File::findFiles, false, "*.xml"))
                    if (looksLikeArrangement(f))
                        found.add(f);
        return found;
    }

    juce::File findAudioNear(const juce::File& xmlFile)
    {
        const juce::StringArray exts { "wav", "ogg", "mp3", "flac", "m4a", "aiff", "aif" };
        const auto base = xmlFile.getFileNameWithoutExtension();
        // Beside the XML; for an "arrangements" subfolder, the song folder above it too - never wider.
        juce::Array<juce::File> dirs { xmlFile.getParentDirectory() };
        if (xmlFile.getParentDirectory().getFileName().equalsIgnoreCase("arrangements"))
            dirs.add(xmlFile.getParentDirectory().getParentDirectory());
        for (const auto& dir : dirs)
        {
            for (const auto& ext : exts)
                if (auto f = dir.getChildFile(base + "." + ext); f.existsAsFile())
                    return f;
            // Otherwise the folder's one song file (skipping the short preview clip packs carry).
            for (const auto& ext : exts)
                for (const auto& f : dir.findChildFiles(juce::File::findFiles, false, "*." + ext))
                    if (!f.getFileName().containsIgnoreCase("preview"))
                        return f;
        }
        return {};
    }
}
