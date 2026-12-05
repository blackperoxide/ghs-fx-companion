#include "MidiLink.h"
#include <algorithm>

namespace MidiLink
{
    namespace
    {
        const char* const actionIds[(int) Action::numActions] = {
            "chordPad", "chordLoop", "chordAllOff", "flip", "flipReverse", "flipBack",
            "flipHeart", "flipPlay", "rackBypass", "presetNext", "presetPrev", "katanaChannel",
        };

        juce::File defaultFolder()
        {
            return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
#if JUCE_MAC
                .getChildFile("Application Support")
#endif
                .getChildFile("GHS FX Companion");
        }
    }

    juce::String actionId(Action a)
    {
        const int i = (int) a;
        return juce::isPositiveAndBelow(i, (int) Action::numActions) ? actionIds[i] : "";
    }

    Action actionFromId(const juce::String& id)
    {
        for (int i = 0; i < (int) Action::numActions; ++i)
            if (id == actionIds[i])
                return (Action) i;
        return Action::numActions;
    }

    bool isMomentary(Action a) { return a == Action::chordPad; }

    juce::String katanaChannelName(int index)
    {
        static const char* const names[numKatanaChannels] = { "Panel", "A1", "A2", "A3", "A4", "B1", "B2", "B3", "B4" };
        return juce::isPositiveAndBelow(index, numKatanaChannels) ? names[index] : "";
    }

    // ------------------------------------------------------------ Trigger

    Trigger Trigger::fromMessage(const juce::MidiMessage& m)
    {
        Trigger t;
        t.channel = juce::jlimit(1, 16, m.getChannel());
        if (m.isNoteOn())
        {
            t.kind = note; t.number = m.getNoteNumber(); t.pressed = true;
        }
        else if (m.isNoteOff()) // includes note-on with velocity 0
        {
            t.kind = note; t.number = m.getNoteNumber(); t.pressed = false;
        }
        else if (m.isController())
        {
            // Pedals send 127 when pressed and 0 when released (or 127 only, for latching ones).
            t.kind = cc; t.number = m.getControllerNumber(); t.pressed = m.getControllerValue() >= 64;
        }
        else if (m.isProgramChange())
        {
            t.kind = program; t.number = m.getProgramChangeNumber(); t.pressed = true;
        }
        return t;
    }

    juce::String Trigger::describe() const
    {
        switch (kind)
        {
            case note:    return "Note " + juce::MidiMessage::getMidiNoteName(number, true, true, 3) + " ch " + juce::String(channel);
            case cc:      return "CC " + juce::String(number) + " ch " + juce::String(channel);
            case program: return "PC " + juce::String(number) + " ch " + juce::String(channel);
            case none:
            default:      return {};
        }
    }

    // ------------------------------------------------------------ Hub

    Hub::Hub() : Hub(defaultFolder()) {}

    Hub::Hub(const juce::File& settingsFolderOverride) : folder(settingsFolderOverride)
    {
        load();
        tryOpen();
        startTimer(2000);
    }

    Hub::~Hub()
    {
        stopTimer();
        closePorts();
    }

    juce::File Hub::settingsFile() const { return folder.getChildFile("MidiLink.json"); }

    void Hub::closePorts()
    {
        // MidiInput::stop() waits for an in-flight callback, which takes portLock: stop outside it.
        std::unique_ptr<juce::MidiInput> oldIn;
        std::unique_ptr<juce::MidiOutput> oldOut;
        {
            std::lock_guard<std::mutex> g(portLock);
            oldIn = std::move(input);
            oldOut = std::move(output);
        }
        if (oldIn != nullptr)
            oldIn->stop();
    }

    void Hub::tryOpen()
    {
        auto find = [](const juce::Array<juce::MidiDeviceInfo>& devices, const juce::String& name) -> juce::String
        {
            for (const auto& d : devices)
                if (name.isNotEmpty() && d.name == name)
                    return d.identifier;
            return {};
        };
        const auto inId = find(juce::MidiInput::getAvailableDevices(), inputName);
        const auto outId = find(juce::MidiOutput::getAvailableDevices(), outputName);

        bool needIn, needOut;
        {
            std::lock_guard<std::mutex> g(portLock);
            needIn = input == nullptr && inId.isNotEmpty();
            needOut = output == nullptr && outId.isNotEmpty();
        }
        // Opened and started outside the lock (a started input can call back at
        // once, and the callback never touches the port members), then installed.
        std::unique_ptr<juce::MidiInput> newIn = needIn ? juce::MidiInput::openDevice(inId, this) : nullptr;
        std::unique_ptr<juce::MidiOutput> newOut = needOut ? juce::MidiOutput::openDevice(outId) : nullptr;
        if (newIn != nullptr)
            newIn->start();
        {
            std::lock_guard<std::mutex> g(portLock);
            if (newIn != nullptr && input == nullptr) input = std::move(newIn);
            if (newOut != nullptr && output == nullptr) output = std::move(newOut);
        }
        if (newIn != nullptr) // lost a race with another open: not needed
            newIn->stop();
    }

    void Hub::timerCallback()
    {
        juce::String inId, outId;
        {
            std::lock_guard<std::mutex> g(portLock);
            if (input != nullptr) inId = input->getIdentifier();
            if (output != nullptr) outId = output->getIdentifier();
        }
        auto present = [](const juce::Array<juce::MidiDeviceInfo>& devices, const juce::String& id)
        {
            for (const auto& d : devices)
                if (d.identifier == id)
                    return true;
            return false;
        };
        const bool inGone = inId.isNotEmpty() && !present(juce::MidiInput::getAvailableDevices(), inId);
        const bool outGone = outId.isNotEmpty() && !present(juce::MidiOutput::getAvailableDevices(), outId);
        if (inGone || outGone)
        {
            std::unique_ptr<juce::MidiInput> oldIn;
            std::unique_ptr<juce::MidiOutput> oldOut;
            {
                std::lock_guard<std::mutex> g(portLock);
                if (inGone) oldIn = std::move(input);
                if (outGone) oldOut = std::move(output);
            }
            if (oldIn != nullptr)
                oldIn->stop();
        }
        tryOpen();
    }

    void Hub::registerOwner(void* key, Perform perform)
    {
        owners.emplace_back(key, std::move(perform));
        if (owner == nullptr)
            owner = key;
    }

    void Hub::unregisterOwner(void* key)
    {
        owners.erase(std::remove_if(owners.begin(), owners.end(), [key](const auto& o) { return o.first == key; }), owners.end());
        if (owner == key)
            owner = owners.empty() ? nullptr : owners.back().first;
    }

    void Hub::claim(void* key)
    {
        for (const auto& o : owners)
            if (o.first == key)
                owner = key;
    }

    void Hub::setDevices(const juce::String& in, const juce::String& out)
    {
        closePorts();
        inputName = in;
        outputName = out;
        save();
        tryOpen();
    }

    void Hub::startLearn(Action a, int arg)
    {
        learning = true;
        learnAction = a;
        learnArg = arg;
    }

    void Hub::cancelLearn() { learning = false; }

    void Hub::removeMapping(int index)
    {
        if (juce::isPositiveAndBelow(index, (int) mappings.size()))
        {
            mappings.erase(mappings.begin() + index);
            save();
        }
    }

    void Hub::setKatanaConfig(int midiChannel, const std::array<int, numKatanaChannels>& programs)
    {
        katanaMidiChannel = juce::jlimit(1, 16, midiChannel);
        for (int i = 0; i < numKatanaChannels; ++i)
            katanaPrograms[(size_t) i] = juce::jlimit(0, 127, programs[(size_t) i]);
        save();
    }

    bool Hub::sendKatanaChannel(int index)
    {
        if (!juce::isPositiveAndBelow(index, numKatanaChannels))
            return false;
        std::lock_guard<std::mutex> g(portLock);
        if (output == nullptr)
            return false;
        output->sendMessageNow(juce::MidiMessage::programChange(katanaMidiChannel, katanaPrograms[(size_t) index]));
        currentKatanaChannel = index;
        return true;
    }

    void Hub::linkPreset(const juce::String& presetName, int katanaIndex)
    {
        if (presetName.isEmpty())
            return;
        if (juce::isPositiveAndBelow(katanaIndex, numKatanaChannels))
            presetLinks[presetName] = katanaIndex;
        else
            presetLinks.erase(presetName);
        save();
    }

    void Hub::presetLoaded(const juce::String& presetName)
    {
        if (const auto it = presetLinks.find(presetName); it != presetLinks.end())
            sendKatanaChannel(it->second);
    }

    std::vector<Mapping> Hub::match(const std::vector<Mapping>& all, const Trigger& t)
    {
        std::vector<Mapping> hits;
        if (t.kind == Trigger::none)
            return hits;
        for (const auto& m : all)
        {
            if (!m.trigger.sameSource(t))
                continue;
            // Toggles and one-shots fire on press only; a pad follows press and release.
            if (t.pressed || isMomentary(m.action))
                hits.push_back(m);
        }
        return hits;
    }

    void Hub::handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage& m)
    {
        const auto t = Trigger::fromMessage(m);
        if (t.kind == Trigger::none)
            return;
        // Everything else happens on the message thread: mappings, owners and the
        // engines they drive all live there. The weak reference covers a Hub that
        // has gone away before the call runs.
        juce::WeakReference<Hub> weak(this);
        juce::MessageManager::callAsync([weak, t]
        {
            if (auto* hub = weak.get())
                hub->handleOnMessageThread(t);
        });
    }

    void Hub::handleOnMessageThread(const Trigger& t)
    {
        lastHeard = t;

        if (learning)
        {
            if (!t.pressed)
                return; // learn from the press, not the release that follows it
            mappings.erase(std::remove_if(mappings.begin(), mappings.end(),
                                          [&t](const Mapping& m) { return m.trigger.sameSource(t); }),
                           mappings.end());
            mappings.push_back({ t, learnAction, learnArg });
            learning = false;
            save();
            return;
        }

        const auto hits = match(mappings, t);
        for (const auto& hit : hits)
        {
            if (hit.action == Action::katanaChannel)
            {
                sendKatanaChannel(hit.arg); // the Hub owns the output - no instance needed
                continue;
            }
            for (const auto& o : owners)
                if (o.first == owner && o.second)
                    o.second(hit.action, hit.arg, t.pressed);
        }
    }

    // ------------------------------------------------------------ state

    juce::var Hub::getState() const
    {
        auto* o = new juce::DynamicObject();

        juce::Array<juce::var> ins, outs;
        for (const auto& d : juce::MidiInput::getAvailableDevices()) ins.add(d.name);
        for (const auto& d : juce::MidiOutput::getAvailableDevices()) outs.add(d.name);
        o->setProperty("inputs", ins);
        o->setProperty("outputs", outs);
        o->setProperty("input", inputName);
        o->setProperty("output", outputName);
        {
            std::lock_guard<std::mutex> g(portLock);
            o->setProperty("inputOpen", input != nullptr);
            o->setProperty("outputOpen", output != nullptr);
        }

        juce::Array<juce::var> maps;
        for (const auto& m : mappings)
        {
            auto* mo = new juce::DynamicObject();
            mo->setProperty("trigger", m.trigger.describe());
            mo->setProperty("action", actionId(m.action));
            mo->setProperty("arg", m.arg);
            maps.add(juce::var(mo));
        }
        o->setProperty("mappings", maps);

        o->setProperty("learning", learning);
        o->setProperty("learnAction", actionId(learnAction));
        o->setProperty("learnArg", learnArg);
        o->setProperty("lastHeard", lastHeard.describe());

        o->setProperty("katanaMidiChannel", katanaMidiChannel);
        juce::Array<juce::var> programs, names;
        for (int i = 0; i < numKatanaChannels; ++i)
        {
            programs.add(katanaPrograms[(size_t) i]);
            names.add(katanaChannelName(i));
        }
        o->setProperty("katanaPrograms", programs);
        o->setProperty("katanaNames", names);
        o->setProperty("katanaCurrent", currentKatanaChannel);

        auto* links = new juce::DynamicObject();
        for (const auto& [name, index] : presetLinks)
            links->setProperty(name, index);
        o->setProperty("presetLinks", juce::var(links));
        return juce::var(o);
    }

    juce::var Hub::getLiveState() const
    {
        auto* o = new juce::DynamicObject();
        o->setProperty("learning", learning);
        o->setProperty("lastHeard", lastHeard.describe());
        o->setProperty("katanaCurrent", currentKatanaChannel);
        o->setProperty("mappingCount", (int) mappings.size());
        {
            std::lock_guard<std::mutex> g(portLock);
            o->setProperty("inputOpen", input != nullptr);
            o->setProperty("outputOpen", output != nullptr);
        }
        return juce::var(o);
    }

    void Hub::load()
    {
        const auto v = juce::JSON::parse(settingsFile());
        if (!v.isObject())
            return;
        inputName = v.getProperty("input", "").toString();
        outputName = v.getProperty("output", "").toString();
        katanaMidiChannel = juce::jlimit(1, 16, (int) v.getProperty("katanaMidiChannel", 1));
        if (const auto* arr = v.getProperty("katanaPrograms", juce::var()).getArray())
            for (int i = 0; i < numKatanaChannels && i < arr->size(); ++i)
                katanaPrograms[(size_t) i] = juce::jlimit(0, 127, (int) (*arr)[i]);

        mappings.clear();
        if (const auto* arr = v.getProperty("mappings", juce::var()).getArray())
            for (const auto& mv : *arr)
            {
                Mapping m;
                m.action = actionFromId(mv.getProperty("action", "").toString());
                if (m.action == Action::numActions)
                    continue;
                m.arg = (int) mv.getProperty("arg", 0);
                const auto kind = mv.getProperty("kind", "").toString();
                m.trigger.kind = kind == "note" ? Trigger::note : kind == "cc" ? Trigger::cc
                               : kind == "program" ? Trigger::program : Trigger::none;
                m.trigger.channel = juce::jlimit(1, 16, (int) mv.getProperty("channel", 1));
                m.trigger.number = juce::jlimit(0, 127, (int) mv.getProperty("number", 0));
                if (m.trigger.kind != Trigger::none)
                    mappings.push_back(m);
            }

        presetLinks.clear();
        if (auto* links = v.getProperty("presetLinks", juce::var()).getDynamicObject())
            for (const auto& p : links->getProperties())
                presetLinks[p.name.toString()] = (int) p.value;
    }

    void Hub::save() const
    {
        auto* o = new juce::DynamicObject();
        o->setProperty("input", inputName);
        o->setProperty("output", outputName);
        o->setProperty("katanaMidiChannel", katanaMidiChannel);
        juce::Array<juce::var> programs;
        for (int p : katanaPrograms)
            programs.add(p);
        o->setProperty("katanaPrograms", programs);

        juce::Array<juce::var> maps;
        for (const auto& m : mappings)
        {
            auto* mo = new juce::DynamicObject();
            mo->setProperty("action", actionId(m.action));
            mo->setProperty("arg", m.arg);
            mo->setProperty("kind", m.trigger.kind == Trigger::note ? "note" : m.trigger.kind == Trigger::cc ? "cc" : "program");
            mo->setProperty("channel", m.trigger.channel);
            mo->setProperty("number", m.trigger.number);
            maps.add(juce::var(mo));
        }
        o->setProperty("mappings", maps);

        auto* links = new juce::DynamicObject();
        for (const auto& [name, index] : presetLinks)
            links->setProperty(name, index);
        o->setProperty("presetLinks", juce::var(links));

        folder.createDirectory();
        juce::TemporaryFile tmp(settingsFile());
        if (tmp.getFile().replaceWithText(juce::JSON::toString(juce::var(o))))
            tmp.overwriteTargetFileWithTemporary();
    }
}
