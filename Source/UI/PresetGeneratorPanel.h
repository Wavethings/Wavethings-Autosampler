#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../Core/PresetGenerator.h"

namespace wt
{
    /** "Generador de presets" tab: generate a sound for the loaded plug-in (random within limits,
        from captured references or varying the current one), listen, go back, save the preset. */
    class PresetGeneratorPanel : public juce::Component
    {
    public:
        explicit PresetGeneratorPanel (AudioEngine& engine);
        ~PresetGeneratorPanel() override;

        /** Call when a plug-in is loaded or unloaded. */
        void pluginChanged();

        /** A generated sound that hasn't been sampled/saved yet. */
        bool hasPendingPreset() const { return pendingPreset; }
        juce::String getPresetName() const { return nameEditor.getText().trim(); }
        /** Saves the preset files (library + an extra folder) and clears "pending". Returns the files written. */
        juce::StringArray savePendingPreset (const juce::File& extraFolder);
        void clearPending() { pendingPreset = false; }
        bool isGenerating() const { return worker != nullptr; }
        /** Stops a generation in progress (before unloading the plug-in, for instance). */
        void stop();

        std::function<juce::File()> getLibraryRoot;            // e.g. <output folder>/Presets
        std::function<void (const juce::String& name)> onGenerated;
        std::function<void (const juce::String&)> log;

        void resized() override;

    private:
        class Worker;

        void generate();
        void generationFinished (const PresetGenerator::Result& result);
        void playTestNote();
        void showGroupsMenu();
        void showReferencesMenu();
        void showPresetMenu();
        void captureReference();
        void updateButtons();
        void setStatus (const juce::String& text, bool important = false);
        juce::String suggestName() const;
        juce::File getLibraryFolder() const;
        PresetGenerator::Options makeOptions() const;

        AudioEngine& engine;
        PresetGenerator generator;
        std::unique_ptr<Worker> worker;
        std::set<PresetGenerator::Group> groups { PresetGenerator::Group::oscillator, PresetGenerator::Group::filter,
                                                  PresetGenerator::Group::envelope, PresetGenerator::Group::modulation,
                                                  PresetGenerator::Group::effects, PresetGenerator::Group::other };
        bool pendingPreset = false;

        juce::ComboBox modeBox, categoryBox;
        juce::Label amountLabel, nameLabel, statusLabel;
        juce::Slider amountSlider;
        juce::TextButton groupsButton, generateButton, playButton, captureButton, referencesButton, presetButton;
        juce::ArrowButton backButton { "back", 0.5, juce::Colours::white }, forwardButton { "forward", 0.0, juce::Colours::white };
        juce::ToggleButton checkToggle;
        juce::TextEditor nameEditor;
    };
}
