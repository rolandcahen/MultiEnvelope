#include "DiagnosticLog.h"
#include <cstring>

namespace mcd
{
DiagnosticLog::DiagnosticLog (const juce::String& pluginName) : name (pluginName)
{
    static std::atomic<int> counter { 0 };
    instance = ++counter;
}

DiagnosticLog::~DiagnosticLog()
{
    stopTimer();
    flush();
}

juce::File DiagnosticLog::getFile() const
{
    return presetFolder (name).getChildFile (name + " diagnostic.txt");
}

void DiagnosticLog::setEnabled (bool enable, const juce::String& header)
{
    if (enable == isEnabled())
        return;

    if (enable)
    {
        if (ring.empty())
            ring.resize (capacity);
        read = written.load();
        auto f = getFile();
        f.getParentDirectory().createDirectory();
        juce::String head;
        head << "\n===== instance #" << instance << " | " << juce::Time::getCurrentTime().toString (true, true, true, true)
             << " | hote : " << juce::PluginHostType().getHostDescription() << " | " << header << "\n"
             << "inst kind      wall(ms)    n     nonRT host play time(s)      loop  loop ppq        bpm     pos(samples) capture  t(env)   crete sortie\n";
        f.appendText (head);
        marker().create();
        on = true;
        startTimer (250);
    }
    else
    {
        on = false;
        stopTimer();
        flush();
        marker().deleteFile();
    }
}

void DiagnosticLog::push (const Event& e) noexcept
{
    if (! isEnabled())
        return;
    const auto w = written.load (std::memory_order_relaxed);
    if (w - read.load (std::memory_order_acquire) >= capacity)       // plein : on perd l'evenement
        return;
    ring[(size_t) (w % capacity)] = e;
    written.store (w + 1, std::memory_order_release);
}

void DiagnosticLog::push (Kind kind, const char* reason, const SelectionTimeline& timeline, const char* info) noexcept
{
    if (! isEnabled())
        return;
    Event e;
    e.kind = kind;
    e.host.wallMs = juce::Time::getMillisecondCounterHiRes();
    e.position = timeline.getPosition();
    e.capture = timeline.capture.getState();
    e.phase = timeline.getPlayPhase();
    std::strncpy (e.reason, reason, sizeof (e.reason) - 1);
    if (info != nullptr)
        std::strncpy (e.info, info, sizeof (e.info) - 1);
    push (e);
}

void DiagnosticLog::flush()
{
    const auto w = written.load (std::memory_order_acquire);
    auto r = read.load (std::memory_order_relaxed);
    if (w == r || ring.empty())
        return;

    static const char* kinds[] = { "block", "PREPARE", "RESET", "START", "CAPT-END", "CREATE", "STATE" };
    static const char* caps[]  = { "idle", "armed", "rec" };
    juce::String out;
    for (; r != w; ++r)
    {
        const auto& e = ring[(size_t) (r % capacity)];
        const auto& h = e.host;
        out << ("#" + juce::String (instance)).paddedRight (' ', 5)
            << juce::String (kinds[(int) e.kind]).paddedRight (' ', 9)
            << juce::String (h.wallMs, 1).paddedLeft (' ', 11) << " ";
        if (e.kind == block)
            out << juce::String (e.numSamples).paddedLeft (' ', 5) << " "
                << (h.nonRealtime ? "  yes" : "   no") << " "
                << (h.known ? " yes" : "  no") << " "
                << (h.playing ? " yes" : "  no") << " "
                << (h.hasTime ? juce::String (h.seconds, 6) : juce::String ("-")).paddedLeft (' ', 13) << " "
                << (h.looping ? "  yes" : "   no") << " "
                << (h.hasLoop ? juce::String (h.loopStart, 3) + "-" + juce::String (h.loopEnd, 3) : juce::String ("-")).paddedLeft (' ', 15) << " "
                << juce::String (h.bpm, 1).paddedLeft (' ', 7) << " ";
        else
            out << "reason=" << e.reason << "  t=" << juce::String (e.phase, 4) << " ";

        out << juce::String (e.position).paddedLeft (' ', 14) << " " << juce::String (caps[(int) e.capture]).paddedRight (' ', 6);
        if (e.kind == block)
            out << juce::String (e.phase, 4).paddedLeft (' ', 8) << "  "
                << juce::String (juce::Decibels::gainToDecibels (e.outPeak, -120.0f), 1).paddedLeft (' ', 6) << " dBFS";
        if (e.info[0] != 0)
            out << "  | " << e.info;
        out << "\n";
    }
    read.store (r, std::memory_order_release);
    getFile().appendText (out);
}
}
