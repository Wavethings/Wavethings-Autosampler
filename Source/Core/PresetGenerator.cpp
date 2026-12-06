#include "PresetGenerator.h"
#include "Text.h"

namespace wt
{
    // AuPresetWriter.cpp (macOS only): kAudioUnitProperty_ClassInfo -> .aupreset plist
    bool writeAuPreset (void* audioUnit, const juce::File& file, const juce::String& name);

    namespace
    {
        juce::StringArray splitWords (const juce::String& name)
        {
            // "Filt1Cut" / "Osc 2 Wave" / "ENV_ATTACK" -> lower-case words
            juce::String spaced;
            for (int i = 0; i < name.length(); ++i)
            {
                const auto c = name[i];
                const auto prev = i > 0 ? name[i - 1] : ' ';
                if (! juce::CharacterFunctions::isLetter (c))
                {
                    spaced << ' ';
                    continue;
                }
                if (juce::CharacterFunctions::isUpperCase (c) && juce::CharacterFunctions::isLowerCase (prev))
                    spaced << ' ';
                spaced << juce::CharacterFunctions::toLowerCase (c);
            }
            return juce::StringArray::fromTokens (spaced, " ", "");
        }

        bool hasWord (const juce::StringArray& words, std::initializer_list<const char*> list)
        {
            for (auto* w : list)
                if (words.contains (w))
                    return true;
            return false;
        }

        bool hasPart (const juce::String& lower, std::initializer_list<const char*> list)
        {
            for (auto* p : list)
                if (lower.contains (p))
                    return true;
            return false;
        }

        juce::String exclusionReason (const juce::String& name, const juce::AudioProcessorParameter& p)
        {
            const auto lower = name.toLowerCase();
            const auto words = splitWords (name);

            if (lower.startsWith ("midi cc ") || words.contains ("midi") || words.contains ("learn"))
                return "MIDI";
            if (words.contains ("bypass") || words.contains ("power"))
                return "bypass";
            if (hasWord (words, { "program", "preset", "bank", "patch" }))
                return "programa";
            if (hasWord (words, { "tune", "tuning", "fine", "finetune", "transpose", "octave", "oct", "semi", "semitone",
                                  "semitones", "coarse", "pitch", "bend", "pb", "cent", "cents", "key", "note" })
                && ! hasWord (words, { "track", "tracking", "keytrack", "env", "envelope", "mod", "lfo", "amount", "amt", "follow" }))
                return "afinación"_u8;
            if (hasWord (words, { "master", "main", "global" }) && hasWord (words, { "vol", "volume", "gain", "level", "out", "output", "amp" }))
                return "volumen general";
            if (hasWord (words, { "output", "out" }) && hasWord (words, { "gain", "level", "vol", "volume" }))
                return "volumen general";
            if (hasWord (words, { "wheel", "aftertouch", "pedal", "expression", "sustainpedal", "modwheel", "pitchwheel" }))
                return "control de interpretación"_u8;
            if (hasWord (words, { "polyphony", "voices", "tempo", "bpm" }) && ! hasWord (words, { "unison", "uni" }))
                return "voces / tempo";
            if (! p.isAutomatable() || p.isMetaParameter())
                return "no automatizable";
            if (! name.containsNonWhitespaceChars() || words.isEmpty())
                return "sin nombre";
            return {};
        }

        // one test note: hold, then release window
        constexpr double holdSeconds = 1.5, releaseWindowSeconds = 3.0;

        /** McLeod normalised square difference: (frequency, clarity 0-1). */
        std::pair<double, double> detectPitch (const float* x, int n, double sr)
        {
            const int minLag = juce::jmax (2, (int) (sr / 2000.0));
            const int maxLag = juce::jmin (n / 2, (int) (sr / 30.0));
            if (maxLag <= minLag + 2)
                return { 0.0, 0.0 };

            std::vector<double> nsdf ((size_t) maxLag + 1, 0.0);
            for (int lag = minLag; lag <= maxLag; ++lag)
            {
                double acf = 0.0, energy = 0.0;
                const int len = n - lag;
                for (int i = 0; i < len; ++i)
                {
                    acf += (double) x[i] * x[i + lag];
                    energy += (double) x[i] * x[i] + (double) x[i + lag] * x[i + lag];
                }
                nsdf[(size_t) lag] = energy > 0.0 ? 2.0 * acf / energy : 0.0;
            }

            // key maxima between positive zero crossings; take the first one close to the highest
            std::vector<std::pair<int, double>> peaks;
            int lag = minLag;
            while (lag < maxLag && nsdf[(size_t) lag] > 0.0) ++lag;   // skip the first lobe
            while (lag < maxLag)
            {
                while (lag < maxLag && nsdf[(size_t) lag] <= 0.0) ++lag;
                int best = lag;
                while (lag < maxLag && nsdf[(size_t) lag] > 0.0)
                {
                    if (nsdf[(size_t) lag] > nsdf[(size_t) best]) best = lag;
                    ++lag;
                }
                if (best < maxLag && nsdf[(size_t) best] > 0.0)
                    peaks.push_back ({ best, nsdf[(size_t) best] });
            }
            if (peaks.empty())
                return { 0.0, 0.0 };

            double highest = 0.0;
            for (auto& p : peaks) highest = juce::jmax (highest, p.second);
            for (auto& p : peaks)
                if (p.second >= 0.9 * highest)
                {
                    // parabolic interpolation around the peak
                    const int l = p.first;
                    const double a = nsdf[(size_t) l - 1], b = nsdf[(size_t) l], c = nsdf[(size_t) juce::jmin (maxLag, l + 1)];
                    const double denom = a - 2.0 * b + c;
                    const double shift = std::abs (denom) > 1.0e-12 ? 0.5 * (a - c) / denom : 0.0;
                    return { sr / ((double) l + shift), p.second };
                }
            return { 0.0, 0.0 };
        }
    }

    //==============================================================================
    juce::String PresetGenerator::Analysis::describe() const
    {
        if (! rendered)
            return "sin analizar";
        juce::String s;
        s << "pico " << juce::String (peakDb, 1) << " dB";
        if (pitchConfidence > 0.85)
            s << ", " << (std::abs (centsOff) <= 10.0 ? juce::String ("afinado") : juce::String (juce::roundToInt (centsOff)) + " cents");
        else
            s << ", sin tono claro";
        s << ", ataque " << juce::String (juce::roundToInt (attackSeconds * 1000.0)) << " ms";
        s << ", cola " << (tailSeconds >= releaseWindowSeconds - 0.01 ? "> " + juce::String (juce::roundToInt (releaseWindowSeconds)) + " s" : juce::String (tailSeconds, 1) + " s");
        return s;
    }

    PresetGenerator::PresetGenerator (AudioEngine& e) : engine (e) {}

    juce::File PresetGenerator::getDataFolder()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
            .getChildFile ("Wavethings Autosampler").getChildFile ("Preset Generator");
    }

    juce::StringArray PresetGenerator::getCategories()
    {
        return { "Bajo", "Lead", "Pad", "Pluck", "Keys", "Cuerdas / Metales", "Arp / Secuencia", "FX", "Percusión"_u8, "Otro" };
    }

    juce::String PresetGenerator::getGroupName (Group g)
    {
        switch (g)
        {
            case Group::oscillator: return "Osciladores";
            case Group::filter:     return "Filtro";
            case Group::envelope:   return "Envolventes";
            case Group::modulation: return "Modulación (LFO, matriz...)"_u8;
            case Group::effects:    return "Efectos";
            default:                return "Otros";
        }
    }

    PresetGenerator::Group PresetGenerator::guessGroup (const juce::String& name)
    {
        const auto lower = name.toLowerCase();
        const auto words = splitWords (name);

        if (hasPart (lower, { "delay", "reverb", "verb", "chorus", "flang", "phaser", "echo", "crush", "ensemble", "rotary",
                              "tremolo", "distort", "overdrive", "compress", "plate", "hall" })
            || hasWord (words, { "fx", "eq", "wet", "dry", "dist", "comp", "room" }))
            return Group::effects;
        if (hasPart (lower, { "attack", "decay", "sustain", "release", "envelope", "adsr" })
            || hasWord (words, { "env", "eg", "atk", "att", "dec", "dcy", "sus", "rel", "hold" }))
            return Group::envelope;
        if (hasPart (lower, { "filt", "cutoff", "reson", "vcf" }) || hasWord (words, { "cut", "res", "reso", "q", "flt", "lpf", "hpf", "bpf" }))
            return Group::filter;
        if (hasPart (lower, { "lfo", "matrix", "modul", "depth", "arp", "sequenc" }) || hasWord (words, { "mod", "rate", "amount", "amt", "seq", "step", "vel" }))
            return Group::modulation;
        if (hasPart (lower, { "osc", "wave", "shape", "pulse", "unison", "detune", "noise", "phase", "sync", "ring", "warp", "table", "spread", "voice" })
            || hasWord (words, { "pw", "wt", "fm", "sub", "uni", "vco", "saw", "sqr", "tri", "sine" }))
            return Group::oscillator;
        return Group::other;
    }

    void PresetGenerator::analysePlugin()
    {
        params.clear();
        references.clear();
        history.clear();
        historyIndex = -1;

        auto* plugin = engine.getPlugin();
        if (plugin == nullptr)
            return;

        const auto desc = plugin->getPluginDescription();
        pluginKey = juce::File::createLegalFileName (desc.name) + "_" + juce::String::toHexString (desc.createIdentifierString().hashCode64());

        const auto& all = plugin->getParameters();
        for (int i = 0; i < all.size(); ++i)
        {
            auto* p = all[i];
            ParamInfo info;
            info.index = i;
            info.name = p->getName (64).trim();
            const int steps = p->getNumSteps();
            info.isBoolean = p->isBoolean();
            info.numSteps = info.isBoolean ? 2 : ((p->isDiscrete() || steps <= 128) && steps > 1 && steps < 0x7fffffff ? steps : 0);
            info.group = guessGroup (info.name);
            info.excludedReason = exclusionReason (info.name, *p);
            info.excluded = info.excludedReason.isNotEmpty();
            params.push_back (info);
        }

        loadReferences();
    }

    int PresetGenerator::getNumVariable() const
    {
        int n = 0;
        for (auto& p : params)
            n += p.excluded ? 0 : 1;
        return n;
    }

    //==============================================================================
    void PresetGenerator::runOnMessageThread (std::function<void()> fn)
    {
        auto* mm = juce::MessageManager::getInstanceWithoutCreating();
        if (mm == nullptr || mm->isThisTheMessageThread())
        {
            fn();
            return;
        }

        // 0 = waiting, 1 = running, 2 = done, 3 = abandoned (the generation was cancelled before it ran)
        struct Task
        {
            std::function<void()> fn;
            std::atomic<int> stage { 0 };
            juce::WaitableEvent done;
        };
        auto task = std::make_shared<Task>();
        task->fn = std::move (fn);
        juce::MessageManager::callAsync ([task]
        {
            int expected = 0;
            if (task->stage.compare_exchange_strong (expected, 1))
            {
                task->fn();
                task->stage = 2;
            }
            task->done.signal();
        });

        while (! task->done.wait (20))
        {
            if (juce::Thread::currentThreadShouldExit())
            {
                int expected = 0;
                if (task->stage.compare_exchange_strong (expected, 3))
                    return;   // never ran: safe to leave (the message thread may be waiting for us to stop)
            }
        }
    }

    juce::MemoryBlock PresetGenerator::getState()
    {
        juce::MemoryBlock mb;
        runOnMessageThread ([this, &mb]
        {
            if (auto* p = engine.getPlugin())
                p->getStateInformation (mb);
        });
        return mb;
    }

    void PresetGenerator::setState (const juce::MemoryBlock& state)
    {
        if (state.isEmpty())
            return;
        runOnMessageThread ([this, &state]
        {
            if (auto* p = engine.getPlugin())
                p->setStateInformation (state.getData(), (int) state.getSize());
        });
    }

    std::vector<float> PresetGenerator::getValues()
    {
        std::vector<float> values;
        if (auto* p = engine.getPlugin())
            for (auto* param : p->getParameters())
                values.push_back (param->getValue());
        return values;
    }

    void PresetGenerator::setValues (const std::vector<float>& values, const std::vector<std::pair<int, float>>& locked)
    {
        runOnMessageThread ([&]
        {
            auto* p = engine.getPlugin();
            if (p == nullptr)
                return;
            const auto& all = p->getParameters();
            for (int i = 0; i < all.size() && i < (int) values.size(); ++i)
                if (std::abs (all[i]->getValue() - values[(size_t) i]) > 1.0e-6f)
                    all[i]->setValueNotifyingHost (values[(size_t) i]);
            for (auto& [index, value] : locked)
                if (juce::isPositiveAndBelow (index, all.size()))
                    all[index]->setValueNotifyingHost (value);
        });
    }

    float PresetGenerator::quantise (const ParamInfo& p, float value) const
    {
        value = juce::jlimit (0.0f, 1.0f, value);
        if (p.numSteps > 1)
            value = std::round (value * (float) (p.numSteps - 1)) / (float) (p.numSteps - 1);
        return value;
    }

    float PresetGenerator::randomValue (const ParamInfo& p, juce::Random& random) const
    {
        if (p.numSteps > 1)
            return (float) random.nextInt (p.numSteps) / (float) (p.numSteps - 1);
        return random.nextFloat();
    }

    std::vector<float> PresetGenerator::makeCandidate (const Options& o, const std::vector<float>& current,
                                                       juce::Random& random, const Reference*& baseReference)
    {
        std::vector<float> values = current;
        baseReference = nullptr;
        const float amount = juce::jlimit (0.0f, 1.0f, o.amount);

        std::set<int> locked;
        for (auto& l : o.locked) locked.insert (l.first);
        auto variable = [&] (const ParamInfo& p)
        {
            return ! p.excluded && o.groups.count (p.group) > 0 && locked.count (p.index) == 0 && p.index < (int) values.size();
        };

        if (o.mode == Mode::references)
        {
            std::vector<const Reference*> pool;
            for (auto& r : references)
                if (r.category == o.category && r.values.size() == values.size())
                    pool.push_back (&r);
            if (pool.empty())
                return {};

            const auto* a = pool[(size_t) random.nextInt ((int) pool.size())];
            const auto* b = pool.size() > 1 ? pool[(size_t) random.nextInt ((int) pool.size())] : a;
            baseReference = a;
            values = a->values;

            for (auto& p : params)
            {
                if (! variable (p)) continue;
                const auto i = (size_t) p.index;
                float v;
                if (p.numSteps > 1)
                    v = random.nextBool() ? a->values[i] : b->values[i];
                else
                    v = a->values[i] + (b->values[i] - a->values[i]) * random.nextFloat();

                // mutation on top of the mix
                if (p.numSteps > 1) { if (random.nextFloat() < amount * 0.2f) v = randomValue (p, random); }
                else v += (random.nextFloat() * 2.0f - 1.0f) * amount * 0.3f;
                values[i] = quantise (p, v);
            }
            return values;
        }

        for (auto& p : params)
        {
            if (! variable (p)) continue;
            const auto i = (size_t) p.index;
            float v = current[i];
            if (o.mode == Mode::random)
            {
                if (p.numSteps > 1) { if (random.nextFloat() < amount) v = randomValue (p, random); }
                else v = current[i] + (random.nextFloat() - current[i]) * amount;
            }
            else   // vary
            {
                if (p.numSteps > 1) { if (random.nextFloat() < amount * 0.25f) v = randomValue (p, random); }
                else v += (random.nextFloat() * 2.0f - 1.0f) * amount * 0.35f;
            }
            values[i] = quantise (p, v);
        }
        return values;
    }

    //==============================================================================
    PresetGenerator::Result PresetGenerator::generate (const Options& o, std::function<bool (int, const juce::String&)> progress)
    {
        Result result;
        if (engine.getPlugin() == nullptr)
        {
            result.message = "No hay ningún plugin cargado"_u8;
            return result;
        }
        if (params.empty())
            analysePlugin();

        if (o.mode == Mode::references && getNumReferences (o.category) == 0)
        {
            result.message = "No hay referencias de \"" + o.category + "\". Busca un preset de ese tipo en el plugin y pulsa «Capturar referencia»."_u8;
            return result;
        }

        if (history.empty())
            pushHistory();   // the original sound, to come back to

        // scramble the seed (JUCE's generator gives almost the same first numbers for close seeds)
        auto mix = [] (juce::uint64 x) { x ^= x >> 33; x *= 0xff51afd7ed558ccdULL; x ^= x >> 33; x *= 0xc4ceb9fe1a85ec53ULL; x ^= x >> 33; return x; };
        juce::Random random ((juce::int64) (mix (o.seed != 0 ? (juce::uint64) o.seed : (juce::uint64) juce::Time::getHighResolutionTicks()) & 0xffffffffffffULL));
        const auto startState = getState();
        const auto startValues = getValues();

        for (int attempt = 1; attempt <= juce::jmax (1, o.maxAttempts); ++attempt)
        {
            result.attempts = attempt;
            if (progress && ! progress (attempt, "Intento " + juce::String (attempt) + "..."))
            {
                result.message = "Cancelado";
                break;
            }

            const Reference* base = nullptr;
            auto candidate = makeCandidate (o, startValues, random, base);
            if (candidate.empty())
                break;
            if (base != nullptr)
                setState (base->state);   // what the parameters don't reach (wavetables, samples...) comes from the reference
            setValues (candidate, o.locked);

            if (! o.checkAudio)
            {
                result.ok = true;
                break;
            }

            result.analysis = renderAndAnalyse (o.testNote, o.requireInTune && o.category != "FX" && o.category != "Percusión"_u8);
            if (result.analysis.rejection.isEmpty())
            {
                result.ok = true;
                break;
            }
            result.rejections.add (result.analysis.rejection);
            if (progress) progress (attempt, "Intento " + juce::String (attempt) + " descartado: " + result.analysis.rejection);
        }

        if (result.ok)
        {
            pushHistory();
            result.message = "Generado en " + juce::String (result.attempts) + (result.attempts == 1 ? " intento" : " intentos")
                             + (result.analysis.rendered ? " (" + result.analysis.describe() + ")" : juce::String());
        }
        else
        {
            setState (startState);
            setValues (startValues, {});
            if (result.message.isEmpty())
                result.message = "Ningún intento pasó la comprobación ("_u8 + juce::String (result.attempts) + "). Prueba con menos intensidad, "
                                 "menos grupos o desde referencias. Último motivo: "_u8 + result.rejections.joinIntoString (", ").fromLastOccurrenceOf (", ", false, false);
        }
        return result;
    }

    PresetGenerator::Analysis PresetGenerator::renderAndAnalyse (int note, bool requireInTune, bool checkAudio)
    {
        Analysis a;
        auto* plugin = engine.getPlugin();
        if (plugin == nullptr)
            return a;

        const double sr = engine.getSampleRate() > 0 ? engine.getSampleRate() : 48000.0;
        const int block = juce::jlimit (64, 2048, engine.getBlockSize() > 0 ? engine.getBlockSize() : 512);
        if (! engine.isPrepared())
            engine.prepareOffline (sr, block);   // no audio device running: the plug-in was never prepared
        const bool wasOffline = engine.isOffline();
        if (! wasOffline)
            engine.setOfflineMode (true);

        juce::AudioBuffer<float> buffer (2, block);
        juce::MidiBuffer midi;

        // clean start: no tails from the previous candidate
        engine.sendAllNotesOff();
        plugin->reset();
        for (int i = 0; i < (int) (2.0 * sr / block); ++i)
        {
            midi.clear();
            engine.processOffline (buffer, midi);
            if (buffer.getMagnitude (0, block) < 1.0e-4f && i > 2)
                break;
        }

        const int holdFrames = (int) (holdSeconds * sr);
        const int totalFrames = holdFrames + (int) (releaseWindowSeconds * sr);
        std::vector<float> mono ((size_t) totalFrames, 0.0f);

        for (int pos = 0; pos < totalFrames; pos += block)
        {
            midi.clear();
            if (pos == 0) midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
            if (pos <= holdFrames && holdFrames < pos + block) midi.addEvent (juce::MidiMessage::noteOff (1, note), holdFrames - pos);
            buffer.clear();
            engine.processOffline (buffer, midi);
            const int n = juce::jmin (block, totalFrames - pos);
            for (int i = 0; i < n; ++i)
                mono[(size_t) (pos + i)] = 0.5f * (buffer.getSample (0, i) + buffer.getSample (juce::jmin (1, buffer.getNumChannels() - 1), i));
        }

        engine.sendAllNotesOff();
        midi.clear();
        engine.processOffline (buffer, midi);
        if (! wasOffline)
            engine.setOfflineMode (false);

        // Measurements -------------------------------------------------------------------------
        a.rendered = true;
        float peak = 0.0f;
        double sumSq = 0.0, sum = 0.0;
        for (int i = 0; i < holdFrames; ++i)
        {
            const float v = mono[(size_t) i];
            peak = juce::jmax (peak, std::abs (v));
            sumSq += (double) v * v;
            sum += v;
        }
        for (int i = holdFrames; i < totalFrames; ++i)
            peak = juce::jmax (peak, std::abs (mono[(size_t) i]));

        a.peakDb = juce::Decibels::gainToDecibels (peak, -120.0f);
        a.rmsDb = juce::Decibels::gainToDecibels ((float) std::sqrt (sumSq / holdFrames), -120.0f);
        a.dcOffset = (float) (sum / holdFrames);

        if (peak > 0.0f)
        {
            int attack = 0;
            while (attack < totalFrames && std::abs (mono[(size_t) attack]) < peak * 0.5f) ++attack;
            a.attackSeconds = attack / sr;

            int last = holdFrames;
            for (int i = totalFrames - 1; i >= holdFrames; --i)
                if (std::abs (mono[(size_t) i]) > peak * 0.001f) { last = i; break; }
            a.tailSeconds = (last - holdFrames) / sr;

            const int endLen = (int) (0.1 * sr);
            double endSq = 0.0;
            for (int i = totalFrames - endLen; i < totalFrames; ++i) endSq += (double) mono[(size_t) i] * mono[(size_t) i];
            a.endLevelDb = juce::Decibels::gainToDecibels ((float) std::sqrt (endSq / endLen) / peak, -120.0f);

            int crossings = 0;
            for (int i = 1; i < holdFrames; ++i)
                if ((mono[(size_t) i - 1] < 0.0f) != (mono[(size_t) i] < 0.0f)) ++crossings;
            a.brightness = (float) (crossings / holdSeconds / 1000.0);

            // pitch, in the middle of the held note (after the attack)
            const int window = juce::jmin (4096, holdFrames / 3);
            const int start = juce::jlimit (0, holdFrames - window, juce::jmax ((int) (0.4 * sr), attack));
            const auto [hz, clarity] = detectPitch (mono.data() + start, window, sr);
            a.pitchHz = hz;
            a.pitchConfidence = clarity;
            if (hz > 0.0)
            {
                const double expected = juce::MidiMessage::getMidiNoteInHertz (note);
                const double cents = 1200.0 * std::log2 (hz / expected);
                a.centsOff = cents - 1200.0 * std::round (cents / 1200.0);   // any octave of the note is fine
            }
        }

        if (! checkAudio)
            return a;

        if (a.peakDb < -50.0f)
            a.rejection = "no suena";
        else if (a.peakDb > 12.0f)
            a.rejection = "demasiado fuerte (" + juce::String (juce::roundToInt (a.peakDb)) + " dB)";
        else if (std::abs (a.dcOffset) > 0.25f)
            a.rejection = "offset de continua";
        else if (a.attackSeconds > holdSeconds * 0.9)
            a.rejection = "tarda demasiado en sonar";
        else if (a.endLevelDb > -20.0f && a.tailSeconds >= releaseWindowSeconds - 0.05)
            a.rejection = "no deja de sonar al soltar la nota";
        else if (requireInTune && a.pitchConfidence > 0.85 && std::abs (a.centsOff) > 40.0)
            a.rejection = "desafinado (" + juce::String (juce::roundToInt (a.centsOff)) + " cents)";
        return a;
    }

    //==============================================================================
    juce::File PresetGenerator::getReferenceFile() const
    {
        return getDataFolder().getChildFile ("References").getChildFile (pluginKey + ".xml");
    }

    void PresetGenerator::loadReferences()
    {
        references.clear();
        if (auto xml = juce::XmlDocument::parse (getReferenceFile()))
            for (auto* e : xml->getChildWithTagNameIterator ("Reference"))
            {
                Reference r;
                r.category = e->getStringAttribute ("category", "Otro");
                r.name = e->getStringAttribute ("name");
                r.state.fromBase64Encoding (e->getStringAttribute ("state"));
                for (auto& v : juce::StringArray::fromTokens (e->getStringAttribute ("values"), ",", ""))
                    r.values.push_back (v.getFloatValue());
                references.push_back (std::move (r));
            }
    }

    void PresetGenerator::saveReferences() const
    {
        juce::XmlElement root ("PresetGeneratorReferences");
        for (auto& r : references)
        {
            auto* e = root.createNewChildElement ("Reference");
            e->setAttribute ("category", r.category);
            e->setAttribute ("name", r.name);
            juce::StringArray values;
            for (auto v : r.values) values.add (juce::String (v, 5));
            e->setAttribute ("values", values.joinIntoString (","));
            e->setAttribute ("state", r.state.toBase64Encoding());
        }
        getReferenceFile().getParentDirectory().createDirectory();
        root.writeTo (getReferenceFile());
    }

    void PresetGenerator::captureReference (const juce::String& category, const juce::String& name)
    {
        if (engine.getPlugin() == nullptr)
            return;
        if (params.empty())
            analysePlugin();
        Reference r;
        r.category = category;
        r.name = name;
        r.state = getState();
        r.values = getValues();
        references.push_back (std::move (r));
        saveReferences();
    }

    int PresetGenerator::getNumReferences (const juce::String& category) const
    {
        int n = 0;
        for (auto& r : references)
            n += r.category == category ? 1 : 0;
        return n;
    }

    void PresetGenerator::removeReference (int index)
    {
        if (juce::isPositiveAndBelow (index, (int) references.size()))
        {
            references.erase (references.begin() + index);
            saveReferences();
        }
    }

    //==============================================================================
    void PresetGenerator::pushHistory()
    {
        auto state = getState();
        if (state.isEmpty())
            return;
        if (historyIndex + 1 < (int) history.size())
            history.erase (history.begin() + historyIndex + 1, history.end());
        history.push_back (std::move (state));
        historyIndex = (int) history.size() - 1;
    }

    bool PresetGenerator::goBack()
    {
        if (! canGoBack()) return false;
        setState (history[(size_t) --historyIndex]);
        return true;
    }

    bool PresetGenerator::goForward()
    {
        if (! canGoForward()) return false;
        setState (history[(size_t) ++historyIndex]);
        return true;
    }

    //==============================================================================
    juce::StringArray PresetGenerator::savePresetFiles (juce::AudioPluginInstance& plugin, const juce::File& folder, const juce::String& name)
    {
        juce::StringArray written;
        folder.createDirectory();
        const auto safe = juce::File::createLegalFileName (name);

        if (auto* vst3 = plugin.getVST3Client())
        {
            const auto preset = vst3->getPreset();
            const auto file = folder.getChildFile (safe + ".vstpreset");
            if (preset.getSize() > 0 && file.replaceWithData (preset.getData(), preset.getSize()))
                written.add (file.getFullPathName());
        }

       #if JUCE_MAC
        if (auto* au = plugin.getAudioUnitClient())
        {
            const auto file = folder.getChildFile (safe + ".aupreset");
            if (writeAuPreset ((void*) au->getAudioUnitHandle(), file, name))
                written.add (file.getFullPathName());
        }
       #endif

        // our own format: the plug-in's complete state, Autosampler can load it back
        juce::MemoryBlock state;
        plugin.getStateInformation (state);
        juce::XmlElement xml ("WavethingsPreset");
        const auto desc = plugin.getPluginDescription();
        xml.setAttribute ("name", name);
        xml.setAttribute ("plugin", desc.name);
        xml.setAttribute ("format", desc.pluginFormatName);
        xml.setAttribute ("pluginId", desc.createIdentifierString());
        xml.setAttribute ("state", state.toBase64Encoding());
        const auto own = folder.getChildFile (safe + ".wtpreset");
        if (xml.writeTo (own))
            written.add (own.getFullPathName());
        return written;
    }

    bool PresetGenerator::loadPresetFile (juce::AudioPluginInstance& plugin, const juce::File& file, juce::String& error)
    {
        if (file.hasFileExtension ("vstpreset"))
        {
            juce::MemoryBlock data;
            if (auto* vst3 = plugin.getVST3Client(); vst3 != nullptr && file.loadFileAsData (data) && vst3->setPreset (data))
                return true;
            error = "Este .vstpreset no es de un plugin VST3 cargado";
            return false;
        }

        auto xml = juce::XmlDocument::parse (file);
        if (xml == nullptr || ! xml->hasTagName ("WavethingsPreset"))
        {
            error = "No es un preset de Wavethings (.wtpreset)";
            return false;
        }
        if (xml->getStringAttribute ("plugin") != plugin.getPluginDescription().name)
        {
            error = "El preset es de " + xml->getStringAttribute ("plugin") + ", no de " + plugin.getPluginDescription().name;
            return false;
        }
        juce::MemoryBlock state;
        state.fromBase64Encoding (xml->getStringAttribute ("state"));
        plugin.setStateInformation (state.getData(), (int) state.getSize());
        return true;
    }
}
