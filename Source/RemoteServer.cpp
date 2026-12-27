#include "RemoteServer.h"
#include <algorithm>
#include <unistd.h>

namespace Remote
{
    namespace
    {
        constexpr int firstPort = 8780, lastPort = 8789;
        constexpr int maxHeaderBytes = 16 * 1024, maxBodyBytes = 64 * 1024;
        constexpr int maxFailedCodes = 5;

        juce::File defaultFolder()
        {
            return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
#if JUCE_MAC
                .getChildFile("Application Support")
#endif
                .getChildFile("GHS FX Companion");
        }

        juce::String statusText(int status)
        {
            switch (status)
            {
                case 200: return "OK";
                case 400: return "Bad Request";
                case 401: return "Unauthorized";
                case 403: return "Forbidden";
                case 404: return "Not Found";
                case 413: return "Payload Too Large";
                case 503: return "Service Unavailable";
                default:  return "Error";
            }
        }

        juce::String json(const juce::var& v) { return juce::JSON::toString(v, true); }

        juce::var errorVar(const juce::String& message)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty("error", message);
            return juce::var(o);
        }

        bool safeResourceName(const juce::String& name)
        {
            return name.isNotEmpty() && name.containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")
                   && !name.startsWith(".");
        }
    }

    Server::Server() : Server(defaultFolder()) {}

    Server::Server(const juce::File& settingsFolderOverride) : juce::Thread("GHS phone remote"), folder(settingsFolderOverride)
    {
        load();
    }

    Server::~Server()
    {
        alive->store(false);
        stopListening(); // quitting isn't "turn the remote off" - it comes back next time
        pool.removeAllJobs(true, 2000);
    }

    void Server::stopListening()
    {
        signalThreadShouldExit();
        if (listener != nullptr)
            listener->close(); // unblocks the accept loop
        stopThread(3000);
        listener.reset();
        port.store(0);
    }

    // ------------------------------------------------------------ owners

    void Server::registerOwner(void* key, Dispatch dispatch)
    {
        std::lock_guard<std::mutex> g(lock);
        owners.emplace_back(key, std::move(dispatch));
        if (owner == nullptr)
            owner = key;
    }

    void Server::unregisterOwner(void* key)
    {
        std::lock_guard<std::mutex> g(lock);
        owners.erase(std::remove_if(owners.begin(), owners.end(), [key](const auto& o) { return o.first == key; }), owners.end());
        if (owner == key)
            owner = owners.empty() ? nullptr : owners.back().first;
    }

    void Server::claim(void* key)
    {
        bool startNow = false;
        {
            std::lock_guard<std::mutex> g(lock);
            for (const auto& o : owners)
                if (o.first == key)
                    owner = key;
            startNow = enabled && port.load() == 0;
        }
        // Only started once a GHS window is opened - never while a host is just
        // scanning/validating the plugin.
        if (startNow)
            setEnabled(true);
    }

    // ------------------------------------------------------------ lifecycle

    bool Server::setEnabled(bool shouldRun)
    {
        if (!shouldRun)
        {
            stopListening();
            std::lock_guard<std::mutex> g(lock);
            if (enabled)
            {
                enabled = false;
                save();
            }
            return true;
        }

        if (port.load() > 0)
            return true;

        auto socket = std::make_unique<juce::StreamingSocket>();
        int opened = 0;
        for (int p = firstPort; p <= lastPort && opened == 0; ++p)
            if (socket->createListener(p, {})) // all interfaces: the phone is on the LAN
                opened = p;

        std::lock_guard<std::mutex> g(lock);
        enabled = true;
        if (opened == 0)
        {
            lastError = "Couldn't open a network port (" + juce::String(firstPort) + "-" + juce::String(lastPort) + " all busy).";
            save();
            return false;
        }
        lastError = {};
        if (pairingCode.isEmpty())
            pairingCode = randomCode();
        listener = std::move(socket);
        port.store(opened);
        save();
        startThread();
        return true;
    }

    void Server::newPairingCode()
    {
        std::lock_guard<std::mutex> g(lock);
        pairingCode = randomCode();
        failedAttempts = 0;
    }

    void Server::forgetPhones()
    {
        std::lock_guard<std::mutex> g(lock);
        tokens.clear();
        pairingCode = randomCode();
        failedAttempts = 0;
        save();
    }

    juce::var Server::getStatus() const
    {
        auto* o = new juce::DynamicObject();
        const int p = port.load();
        juce::Array<juce::var> urls;
        if (p > 0)
        {
            char host[256] = {};
            if (gethostname(host, sizeof(host) - 1) == 0)
            {
                juce::String name(host);
                if (name.isNotEmpty() && !name.containsChar(' '))
                    urls.add("http://" + (name.endsWithIgnoreCase(".local") ? name : name + ".local") + ":" + juce::String(p) + "/");
            }
            for (const auto& ip : juce::IPAddress::getAllAddresses(false))
                if (!ip.toString().startsWith("127.") && !ip.toString().startsWith("169.254."))
                    urls.add("http://" + ip.toString() + ":" + juce::String(p) + "/");
        }
        std::lock_guard<std::mutex> g(lock);
        o->setProperty("enabled", enabled);
        o->setProperty("running", p > 0);
        o->setProperty("port", p);
        o->setProperty("urls", urls);
        o->setProperty("code", p > 0 ? pairingCode : juce::String());
        o->setProperty("phones", tokens.size());
        o->setProperty("error", lastError);
        return juce::var(o);
    }

    // ------------------------------------------------------------ networking

    void Server::run()
    {
        while (!threadShouldExit())
        {
            auto* l = listener.get();
            if (l == nullptr || !l->isConnected())
                break;
            if (l->waitUntilReady(true, 250) != 1)
                continue;
            std::shared_ptr<juce::StreamingSocket> client(l->waitForNextConnection());
            if (client == nullptr)
                continue;
            pool.addJob([this, client, stillAlive = alive]
            {
                if (stillAlive->load())
                    serve(*client);
            });
        }
    }

    void Server::serve(juce::StreamingSocket& client)
    {
        // Read the request head (and body, by Content-Length). A slow or silent client gets 3 s.
        juce::MemoryBlock in;
        int headerEnd = -1;
        char buf[4096];
        while (headerEnd < 0)
        {
            if (client.waitUntilReady(true, 3000) != 1)
                return;
            const int n = client.read(buf, (int) sizeof(buf), false);
            if (n <= 0)
                return;
            in.append(buf, (size_t) n);
            const auto text = in.toString();
            headerEnd = text.indexOf("\r\n\r\n");
            if (headerEnd < 0 && (int) in.getSize() > maxHeaderBytes)
                return;
        }

        const auto all = in.toString();
        const auto head = all.substring(0, headerEnd);
        juce::StringArray lines;
        lines.addLines(head);
        const auto requestLine = juce::StringArray::fromTokens(lines[0], " ", "");
        const auto method = requestLine[0];
        const auto path = requestLine[1].upToFirstOccurrenceOf("?", false, false);

        juce::StringPairArray headers(true);
        for (int i = 1; i < lines.size(); ++i)
            if (lines[i].containsChar(':'))
                headers.set(lines[i].upToFirstOccurrenceOf(":", false, false).trim().toLowerCase(),
                            lines[i].fromFirstOccurrenceOf(":", false, false).trim());

        const int contentLength = headers["content-length"].getIntValue();
        int status = 200;
        juce::MemoryBlock binary;
        juce::String mime = "application/json";
        juce::String body;

        if (contentLength > maxBodyBytes)
        {
            status = 413;
            body = json(errorVar("Too large."));
        }
        else
        {
            // The body may still be arriving.
            juce::MemoryBlock bodyBytes;
            const int already = (int) in.getSize() - (headerEnd + 4);
            if (already > 0)
                bodyBytes.append(static_cast<const char*>(in.getData()) + headerEnd + 4, (size_t) already);
            while ((int) bodyBytes.getSize() < contentLength)
            {
                if (client.waitUntilReady(true, 3000) != 1)
                    return;
                const int n = client.read(buf, (int) sizeof(buf), false);
                if (n <= 0)
                    return;
                bodyBytes.append(buf, (size_t) n);
            }
            body = respond(method, path, headers, bodyBytes.toString(), binary, mime, status);
        }

        const bool isBinary = binary.getSize() > 0;
        const auto payloadSize = isBinary ? binary.getSize() : (size_t) body.getNumBytesAsUTF8();
        juce::String response = "HTTP/1.1 " + juce::String(status) + " " + statusText(status) + "\r\n"
                                "Content-Type: " + mime + "\r\n"
                                "Content-Length: " + juce::String((juce::int64) payloadSize) + "\r\n"
                                "Cache-Control: no-store\r\n"
                                "X-Content-Type-Options: nosniff\r\n"
                                "Connection: close\r\n\r\n";
        client.write(response.toRawUTF8(), (int) response.getNumBytesAsUTF8());
        if (isBinary)
            client.write(binary.getData(), (int) binary.getSize());
        else
            client.write(body.toRawUTF8(), (int) body.getNumBytesAsUTF8());
    }

    juce::String Server::handleRequestForTest(const juce::String& raw)
    {
        const int headerEnd = raw.indexOf("\r\n\r\n");
        juce::StringArray lines;
        lines.addLines(raw.substring(0, headerEnd));
        const auto requestLine = juce::StringArray::fromTokens(lines[0], " ", "");
        juce::StringPairArray headers(true);
        for (int i = 1; i < lines.size(); ++i)
            if (lines[i].containsChar(':'))
                headers.set(lines[i].upToFirstOccurrenceOf(":", false, false).trim().toLowerCase(),
                            lines[i].fromFirstOccurrenceOf(":", false, false).trim());
        juce::MemoryBlock binary;
        juce::String mime;
        int status = 200;
        const auto body = respond(requestLine[0], requestLine[1], headers, raw.substring(headerEnd + 4), binary, mime, status);
        return juce::String(status) + " " + (binary.getSize() > 0 ? mime + " " + juce::String((int) binary.getSize()) + " bytes" : body);
    }

    juce::String Server::respond(const juce::String& method, const juce::String& path,
                                 const juce::StringPairArray& headers, const juce::String& body,
                                 juce::MemoryBlock& binaryOut, juce::String& mimeOut, int& statusOut)
    {
        mimeOut = "application/json";

        if (method == "GET" && !path.startsWith("/api/"))
        {
            auto name = path.fromFirstOccurrenceOf("/", false, false);
            if (name.isEmpty())
                name = "remote.html";
            Resources r;
            {
                std::lock_guard<std::mutex> g(lock);
                r = resources;
            }
            if (safeResourceName(name) && r)
                if (auto res = r(name))
                {
                    binaryOut = res->data;
                    mimeOut = res->mime;
                    return {};
                }
            statusOut = 404;
            return json(errorVar("Not found."));
        }

        if (method == "POST" && path == "/api/pair")
        {
            const auto code = juce::JSON::parse(body).getProperty("code", "").toString().trim();
            std::lock_guard<std::mutex> g(lock);
            if (code.isNotEmpty() && code == pairingCode)
            {
                const auto token = randomHex(16);
                tokens.add(token);
                failedAttempts = 0;
                save();
                auto* o = new juce::DynamicObject();
                o->setProperty("token", token);
                return json(juce::var(o));
            }
            if (++failedAttempts >= maxFailedCodes)
            {
                pairingCode = randomCode(); // stop guessing: the Mac now shows a new code
                failedAttempts = 0;
            }
            statusOut = 403;
            return json(errorVar("That code didn't match - check the Rig tab on your Mac."));
        }

        if (path == "/api/call" || path == "/api/live")
        {
            if (!tokenValid(headers["x-ghs-token"]))
            {
                statusOut = 401;
                return json(errorVar("Not paired."));
            }
            juce::var result;
            if (path == "/api/live")
            {
                result = callOnMessageThread("live", {});
            }
            else
            {
                if (method != "POST")
                {
                    statusOut = 400;
                    return json(errorVar("POST expected."));
                }
                const auto request = juce::JSON::parse(body);
                result = callOnMessageThread(request.getProperty("name", "").toString(), request.getProperty("args", juce::var()));
            }
            if (result.isObject() && result.hasProperty("error") && result.getDynamicObject()->getProperties().size() == 1)
                statusOut = result["error"].toString() == "busy" ? 503 : 400;
            return json(result);
        }

        statusOut = 404;
        return json(errorVar("Not found."));
    }

    juce::var Server::callOnMessageThread(const juce::String& name, const juce::var& args)
    {
        auto runIt = [this, name, args]() -> juce::var
        {
            Dispatch d;
            {
                std::lock_guard<std::mutex> g(lock);
                for (const auto& o : owners)
                    if (o.first == owner)
                        d = o.second;
            }
            return d ? d(name, args) : errorVar("No GHS window has been opened yet.");
        };

        auto* mm = juce::MessageManager::getInstanceWithoutCreating();
        if (mm == nullptr)
            return errorVar("busy");
        if (mm->isThisTheMessageThread())
            return runIt();

        struct Shared { juce::WaitableEvent done; juce::var result; };
        auto shared = std::make_shared<Shared>();
        auto stillAlive = alive;
        juce::MessageManager::callAsync([shared, stillAlive, runIt]
        {
            if (stillAlive->load())
                shared->result = runIt();
            shared->done.signal();
        });
        if (!shared->done.wait(2000))
            return errorVar("busy");
        return shared->result;
    }

    bool Server::tokenValid(const juce::String& token) const
    {
        if (token.length() < 16)
            return false;
        std::lock_guard<std::mutex> g(lock);
        return port.load() > 0 && tokens.contains(token);
    }

    // ------------------------------------------------------------ settings + randomness

    void Server::load()
    {
        const auto v = juce::JSON::parse(folder.getChildFile("Remote.json"));
        enabled = (bool) v.getProperty("enabled", false); // started on the first claim(), not here
        tokens.clear();
        if (const auto* arr = v.getProperty("tokens", juce::var()).getArray())
            for (const auto& t : *arr)
                tokens.add(t.toString());
    }

    void Server::save() const
    {
        auto* o = new juce::DynamicObject();
        o->setProperty("enabled", enabled);
        juce::Array<juce::var> t;
        for (const auto& token : tokens)
            t.add(token);
        o->setProperty("tokens", t);
        folder.createDirectory();
        const auto file = folder.getChildFile("Remote.json");
        juce::TemporaryFile tmp(file);
        if (tmp.getFile().replaceWithText(juce::JSON::toString(juce::var(o))))
            tmp.overwriteTargetFileWithTemporary();
    }

    juce::String Server::randomHex(int bytes)
    {
        juce::MemoryBlock mb;
        juce::FileInputStream urandom(juce::File("/dev/urandom"));
        if (urandom.openedOk())
            urandom.readIntoMemoryBlock(mb, (size_t) bytes);
        if ((int) mb.getSize() != bytes)
        {
            mb.setSize((size_t) bytes);
            juce::Random r; // fallback only; /dev/urandom exists on macOS and Linux
            r.setSeedRandomly();
            r.fillBitsRandomly(mb.getData(), mb.getSize());
        }
        return juce::String::toHexString(mb.getData(), (int) mb.getSize(), 0);
    }

    juce::String Server::randomCode()
    {
        const auto hex = randomHex(4);
        const auto value = (juce::uint32) hex.getHexValue64();
        return juce::String(100000 + (int) (value % 900000u));
    }
}
