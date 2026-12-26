#pragma once
#include <juce_core/juce_core.h>

/**
 * macOS "Optimize Mac Storage" leaves a placeholder on disk and keeps the audio
 * in iCloud. Reading a placeholder from inside a plugin host fails outright, so
 * anything that opens the user's audio asks here first.
 */
namespace CloudFile
{
#if JUCE_MAC
    /** True when only the placeholder is on this Mac. */
    bool isPlaceholder(const juce::File& file);
    /** Downloads it and waits. Background threads only. False = still not here (offline, iCloud full). */
    bool fetch(const juce::File& file);
#else
    inline bool isPlaceholder(const juce::File&) { return false; }
    inline bool fetch(const juce::File&)         { return true; }
#endif
}
