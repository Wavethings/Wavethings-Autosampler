#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <set>
#include "AudioEngine.h"

namespace wt
{
    /** Generates presets for the loaded plug-in: random within limits, mixing captured references,
        or varying the current sound. Each candidate is rendered offline (one test note) and rejected
        if it is silent, much too loud, out of tune, never stops... until one passes.

        Also captures references, keeps a history of generated sounds and saves presets
        (.vstpreset for VST3, .aupreset for AU on macOS, and .wtpreset that Autosampler reloads). */
    class PresetGenerator
    {
    public:
        enum class Group { oscillator = 0, filter, envelope, modulation, effects, other, numGroups };
        enum class Mode { random = 0, references, vary };

        struct ParamInfo
        {
            int index = -1;
            juce::String name;
            int numSteps = 0;              // 0 = continuous
            bool isBoolean = false;
            Group group = Group::other;
            bool excluded = false;         // never touched: tuning, master volume, MIDI helpers, bypass...
            juce::String excludedReason;
        };

        struct Analysis
        {
            bool rendered = false;
            float peakDb = -120.0f, rmsDb = -120.0f;
            double pitchHz = 0.0, centsOff = 0.0, pitchConfidence = 0.0;
            double attackSeconds = 0.0, tailSeconds = 0.0;
            float endLevelDb = -120.0f;    // level at the end of the release window, relative to the peak
            float brightness = 0.0f;       // zero crossings per second / 1000 (rough)
            float dcOffset = 0.0f;
            juce::String rejection;        // empty = it passes

            juce::String describe() const;
        };

        struct Options
        {
            Mode mode = Mode::random;
            juce::String category = "Otro";
            float amount = 1.0f;                       // 0-1: how far from the base sound
            std::set<Group> groups { Group::oscillator, Group::filter, Group::envelope,
                                     Group::modulation, Group::effects, Group::other };
            bool checkAudio = true;
            bool requireInTune = true;
            int maxAttempts = 30;
            int testNote = 60;
            std::vector<std::pair<int, float>> locked; // (parameter, value) kept fixed (e.g. delay off)
            juce::uint32 seed = 0;                     // 0 = random
        };

        struct Result
        {
            bool ok = false;
            int attempts = 0;
            Analysis analysis;
            juce::StringArray rejections;
            juce::String message;
        };

        struct Reference
        {
            juce::String category, name;
            juce::MemoryBlock state;
            std::vector<float> values;     // all parameter values
        };

        explicit PresetGenerator (AudioEngine& engine);

        /** Reads the parameters of the loaded plug-in and loads its references. */
        void analysePlugin();
        const std::vector<ParamInfo>& getParameters() const { return params; }
        int getNumVariable() const;
        static Group guessGroup (const juce::String& name);
        static juce::String getGroupName (Group g);
        static juce::StringArray getCategories();

        /** Generates one sound. Call from a background thread (plug-in state changes go through the
            message thread) or from the message thread. progress returns false to cancel. */
        Result generate (const Options& options, std::function<bool (int attempt, const juce::String& info)> progress = nullptr);

        /** Renders the test note offline with the current settings and analyses it. */
        Analysis renderAndAnalyse (int note, bool requireInTune, bool checkAudio = true);

        // References ---------------------------------------------------------------------------
        void captureReference (const juce::String& category, const juce::String& name);
        int getNumReferences (const juce::String& category) const;
        const std::vector<Reference>& getReferences() const { return references; }
        void removeReference (int index);
        juce::File getReferenceFile() const;

        // History of the sounds of this session -------------------------------------------------
        void pushHistory();                // stores the current state
        bool canGoBack() const { return historyIndex > 0; }
        bool canGoForward() const { return historyIndex + 1 < (int) history.size(); }
        bool goBack();
        bool goForward();

        // Presets ------------------------------------------------------------------------------
        /** Saves name.vstpreset (VST3) / name.aupreset (AU, macOS) and always name.wtpreset. */
        static juce::StringArray savePresetFiles (juce::AudioPluginInstance& plugin, const juce::File& folder, const juce::String& name);
        /** Loads a .wtpreset or .vstpreset into the plug-in. */
        static bool loadPresetFile (juce::AudioPluginInstance& plugin, const juce::File& file, juce::String& error);

        /** Folder for the references and settings of the generator. */
        static juce::File getDataFolder();

    private:
        void runOnMessageThread (std::function<void()> fn);
        juce::MemoryBlock getState();
        void setState (const juce::MemoryBlock& state);
        std::vector<float> getValues();
        void setValues (const std::vector<float>& values, const std::vector<std::pair<int, float>>& locked);
        std::vector<float> makeCandidate (const Options& options, const std::vector<float>& current, juce::Random& random, const Reference*& baseReference);
        float randomValue (const ParamInfo& p, juce::Random& random) const;
        float quantise (const ParamInfo& p, float value) const;
        void loadReferences();
        void saveReferences() const;

        AudioEngine& engine;
        std::vector<ParamInfo> params;
        std::vector<Reference> references;
        juce::String pluginKey;
        std::vector<juce::MemoryBlock> history;
        int historyIndex = -1;
    };
}
