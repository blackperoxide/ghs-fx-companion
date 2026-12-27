#pragma once

#include <juce_events/juce_events.h>
#include <atomic>
#include <functional>
#include <mutex>
#include <optional>

/**
 * Phone remote: a tiny HTTP server on the home network, so a phone's
 * browser can play the chord pads, drive Flip and flip Rack bypasses -
 * the sound stays on the Mac. Off until the user turns it on (Rig tab).
 *
 * Safety model, kept deliberately simple:
 *  - Pairing: the Mac shows a 6-digit code; a phone that enters it gets a
 *    random 128-bit token (kept in that phone's browser). Every API call
 *    must carry the token. Five wrong codes in a row -> a new code.
 *  - Only a fixed list of calls exists (see the processor's remote
 *    dispatcher) - no file access, no plugin loading, nothing outside GHS.
 *  - Plain HTTP on the local network (no TLS): fine for a home Wi-Fi,
 *    not for a public one. Said so in the UI.
 *
 * One server per process (SharedResourcePointer), like MidiLink: calls go
 * to the GHS instance whose window was opened most recently.
 */
namespace Remote
{
    class Server : private juce::Thread
    {
    public:
        Server();
        explicit Server(const juce::File& settingsFolderOverride); // tests
        ~Server() override;

        /** Message thread. Runs a remote call for the active instance. */
        using Dispatch = std::function<juce::var(const juce::String& name, const juce::var& args)>;
        /** Serves the phone page's files by path ("index.html", ...): bytes + MIME type. */
        struct Resource { juce::MemoryBlock data; juce::String mime; };
        using Resources = std::function<std::optional<Resource>(const juce::String& path)>;

        // --- message thread ---
        void registerOwner(void* key, Dispatch dispatch);
        void unregisterOwner(void* key);
        void claim(void* key);
        void setResources(Resources r) { std::lock_guard<std::mutex> g(lock); resources = std::move(r); }

        bool setEnabled(bool shouldRun); // false if no port could be opened
        bool isRunning() const { return port.load() > 0; }
        void newPairingCode();
        void forgetPhones();
        juce::var getStatus() const; // enabled, running, port, urls, code, phones, error

        /** For tests: handle one raw HTTP request as if it came off the socket. */
        juce::String handleRequestForTest(const juce::String& raw);

    private:
        void run() override; // accept loop
        void stopListening(); // closes the port; leaves the saved on/off choice alone
        void serve(juce::StreamingSocket& client);
        juce::String respond(const juce::String& method, const juce::String& path,
                             const juce::StringPairArray& headers, const juce::String& body,
                             juce::MemoryBlock& binaryOut, juce::String& mimeOut, int& statusOut);
        juce::var callOnMessageThread(const juce::String& name, const juce::var& args);
        bool tokenValid(const juce::String& token) const;
        void load();
        void save() const;
        static juce::String randomHex(int bytes);
        static juce::String randomCode();

        juce::File folder;
        std::unique_ptr<juce::StreamingSocket> listener;
        juce::ThreadPool pool { 4 };
        std::atomic<int> port { 0 };

        mutable std::mutex lock; // everything below
        bool enabled = false;
        juce::String pairingCode;
        int failedAttempts = 0;
        juce::StringArray tokens;
        juce::String lastError;
        Resources resources;
        std::vector<std::pair<void*, Dispatch>> owners;
        void* owner = nullptr;

        std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);

        JUCE_DECLARE_NON_COPYABLE(Server)
    };
}
