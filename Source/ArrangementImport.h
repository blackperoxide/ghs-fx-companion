#pragma once

#include <juce_core/juce_core.h>

/**
 * Riff House chart import from Rocksmith-style arrangement XML - the open,
 * plain-text format that community charting tools write (EOF, DLC Builder:
 * on a Mac, DLC Builder saves these XML files when it opens a custom song).
 * Unlike pitch-only charts (MIDI, audio transcription), these carry the real
 * fingering: string and fret for every note, chords with names, techniques
 * (hammer-on, pull-off, slide, bend, palm mute, harmonic...), the hand
 * position (anchors) and song sections.
 *
 * Reads the XML only. It never opens .psarc archives or anything encrypted:
 * the user brings the XML (and, optionally, the song audio as WAV/OGG/MP3
 * next to it, used as the play-along backing).
 *
 * Output: a normal Riff House chart (riffChart JSON) whose notes are
 *   [time, duration, midi, string, fret, techniqueFlags, chordIndex]
 * - the first three are what every chart has, so the rest of Riff House
 * keeps working; the neck view uses the extra fields when present.
 * string 0 = the lowest string. chordIndex -1 = a single note.
 */
namespace ArrangementImport
{
    enum TechniqueFlags
    {
        hammerOn = 1 << 0, pullOff = 1 << 1, slide = 1 << 2, bend = 1 << 3,
        palmMute = 1 << 4, harmonic = 1 << 5, fretHandMute = 1 << 6, tremolo = 1 << 7,
        vibrato = 1 << 8, accent = 1 << 9, tap = 1 << 10, pinchHarmonic = 1 << 11,
    };

    struct Result
    {
        juce::var chart;   // void on failure
        juce::String error;
    };

    /** Parses one arrangement XML. Not an arrangement (vocals, showlights...) = error, chart void. */
    Result parse(const juce::String& xmlText, const juce::String& fallbackTitle);

    /** A single .xml file, or every arrangement .xml in a folder (one level deep, plus an "arrangements" subfolder). */
    juce::Array<juce::File> findArrangementFiles(const juce::File& fileOrFolder);

    /** The song audio to use as backing: an audio file beside the XML (same name first), or none. */
    juce::File findAudioNear(const juce::File& xmlFile);
}
