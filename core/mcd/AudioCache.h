#pragma once

#include "AudioStore.h"

namespace mcd
{
    // Son des selections capturees, garde sur le disque : il survit a la fermeture du plug-in et de la session.
    // Un fichier par capture, nomme d'apres son identifiant. Les plus anciens sont effaces d'eux-memes.
    struct AudioCache
    {
        static constexpr juce::int64 maxTotalBytes = (juce::int64) 2 << 30;     // 2 Go en tout
        static constexpr int maxDays = 30;

        // Modifiable par les tests
        static juce::File& folder()
        {
           #if JUCE_MAC
            static juce::File f = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Caches/MCD Plugin Suite");
           #else
            static juce::File f = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("MCD Plugin Suite/Cache");
           #endif
            return f;
        }
        static juce::File fileFor (juce::int64 id) { return folder().getChildFile (juce::String::toHexString (id) + ".mcdaudio"); }

        static bool save (const AudioStore::Snapshot& s, const std::function<bool()>& stillValid)
        {
            const auto target = fileFor (s.id);
            if (! folder().createDirectory() || folder().getBytesFreeOnVolume() < 2 * s.bytes())
                return false;
            const juce::TemporaryFile temp (target);
            {
                juce::FileOutputStream out (temp.getFile());
                if (! out.openedOk())
                    return false;
                out.writeInt (magic);
                out.writeInt (s.channels);
                out.writeInt64 (s.length);
                out.writeDouble (s.rate);
                for (const auto& b : s.blocks)
                    if (! stillValid() || ! out.write (b.get(), s.blockBytes()))
                        return false;
                out.flush();
                if (out.getStatus().failed())
                    return false;
            }
            if (! stillValid() || ! temp.overwriteTargetFileWithTemporary())
                return false;
            purge (target);
            return true;
        }

        static bool load (juce::int64 id, AudioStore::Snapshot& s)
        {
            const auto file = fileFor (id);
            juce::FileInputStream in (file);
            if (! in.openedOk() || in.readInt() != magic)
                return false;
            s.id = id;
            s.channels = in.readInt();
            s.length = in.readInt64();
            s.rate = in.readDouble();
            if (s.channels < 1 || s.channels > maxChannels || s.length < 1 || s.bytes() > AudioStore::maxBytes
                || in.getTotalLength() != in.getPosition() + s.bytes())
                return false;
            for (juce::int64 k = 0; k < s.numBlocks(); ++k)
            {
                AudioStore::Block b (new float[s.blockBytes() / sizeof (float)]);
                if (in.read (b.get(), (int) s.blockBytes()) != (int) s.blockBytes())
                    return false;
                s.blocks.push_back (std::move (b));
            }
            file.setLastModificationTime (juce::Time::getCurrentTime());      // encore utile : garde plus longtemps
            return true;
        }

        static void purge (const juce::File& keep)
        {
            auto files = folder().findChildFiles (juce::File::findFiles, false, "*.mcdaudio");
            std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
            const auto oldest = juce::Time::getCurrentTime() - juce::RelativeTime::days (maxDays);
            juce::int64 total = keep.getSize();
            for (const auto& f : files)
                if (f != keep)
                {
                    total += f.getSize();
                    if (total > maxTotalBytes || f.getLastModificationTime() < oldest)
                        f.deleteFile();
                }
        }

    private:
        static constexpr int magic = 0x3144434d;       // "MCD1"
    };
}
