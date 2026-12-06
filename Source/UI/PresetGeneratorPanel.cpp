#include "PresetGeneratorPanel.h"
#include "WavethingsLookAndFeel.h"
#include "../Core/Text.h"

namespace wt
{
    //==============================================================================
    /** Runs the generation (renders and analyses several test notes) off the message thread. */
    class PresetGeneratorPanel::Worker : public juce::Thread
    {
    public:
        Worker (PresetGeneratorPanel& p, PresetGenerator::Options o)
            : juce::Thread ("Preset generator"), panel (p), options (std::move (o)) {}

        ~Worker() override { stopThread (30000); }

        void run() override
        {
            juce::Component::SafePointer<PresetGeneratorPanel> safe (&panel);
            const auto result = panel.generator.generate (options, [this, safe] (int, const juce::String& info)
            {
                juce::MessageManager::callAsync ([safe, info] { if (safe != nullptr) safe->setStatus (info); });
                return ! threadShouldExit();
            });
            juce::MessageManager::callAsync ([safe, result] { if (safe != nullptr) safe->generationFinished (result); });
        }

    private:
        PresetGeneratorPanel& panel;
        PresetGenerator::Options options;
    };

    //==============================================================================
    PresetGeneratorPanel::PresetGeneratorPanel (AudioEngine& e) : engine (e), generator (e)
    {
        modeBox.addItem ("Aleatorio con límites"_u8, 1);
        modeBox.addItem ("Desde referencias", 2);
        modeBox.addItem ("Variar el sonido actual", 3);
        modeBox.setSelectedId (1, juce::dontSendNotification);
        modeBox.setTooltip ("Aleatorio: valores nuevos (con intensidad, cuánto se aleja del sonido actual). "_u8
                            "Desde referencias: mezcla y muta presets que hayas capturado de esta categoría. "_u8
                            "Variar: cambios pequeños sobre el sonido actual"_u8);
        modeBox.onChange = [this]
        {
            // sensible starting intensity for each mode
            const int mode = modeBox.getSelectedId();
            amountSlider.setValue (mode == 1 ? 70.0 : (mode == 2 ? 25.0 : 20.0), juce::dontSendNotification);
            updateButtons();
        };
        addAndMakeVisible (modeBox);

        categoryBox.addItemList (PresetGenerator::getCategories(), 1);
        categoryBox.setSelectedId (1, juce::dontSendNotification);
        categoryBox.setTooltip ("Tipo de sonido: da nombre al preset y elige qué referencias se usan. "_u8
                                "FX y Percusión no exigen que el sonido esté afinado"_u8);
        categoryBox.onChange = [this] { nameEditor.setText (suggestName(), false); updateButtons(); };
        addAndMakeVisible (categoryBox);

        amountLabel.setText ("Intensidad", juce::dontSendNotification);
        amountLabel.setColour (juce::Label::textColourId, Colours::textDim);
        addAndMakeVisible (amountLabel);
        amountSlider.setSliderStyle (juce::Slider::LinearHorizontal);
        amountSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 48, 20);
        amountSlider.setRange (0.0, 100.0, 1.0);
        amountSlider.setTextValueSuffix (" %");
        amountSlider.setValue (70.0, juce::dontSendNotification);
        amountSlider.setTooltip ("Cuánto cambia el sonido: poco = parecido al actual (o a las referencias), 100 % = totalmente nuevo"_u8);
        addAndMakeVisible (amountSlider);

        groupsButton.setButtonText ("Qué variar..."_u8);
        groupsButton.setTooltip ("Elige qué partes del sinte se cambian (osciladores, filtro, envolventes, modulación, efectos). "_u8
                                 "La afinación, el volumen general y los controles FIJOS no se tocan nunca"_u8);
        groupsButton.onClick = [this] { showGroupsMenu(); };
        addAndMakeVisible (groupsButton);

        generateButton.setButtonText ("GENERAR");
        generateButton.setColour (juce::TextButton::buttonColourId, Colours::accent);
        generateButton.setColour (juce::TextButton::textColourOffId, juce::Colours::black);
        generateButton.setTooltip ("Genera un sonido, lo comprueba con una nota de prueba y lo toca para que lo escuches");
        generateButton.onClick = [this] { if (worker != nullptr) worker->signalThreadShouldExit(); else generate(); };
        addAndMakeVisible (generateButton);

        backButton.setTooltip ("Sonido anterior");
        forwardButton.setTooltip ("Sonido siguiente");
        backButton.onClick = [this] { if (generator.goBack()) { setStatus ("Sonido anterior"); playTestNote(); } updateButtons(); };
        forwardButton.onClick = [this] { if (generator.goForward()) { setStatus ("Sonido siguiente"); playTestNote(); } updateButtons(); };
        addAndMakeVisible (backButton);
        addAndMakeVisible (forwardButton);

        playButton.setButtonText ("Escuchar");
        playButton.setTooltip ("Toca la nota de prueba (C3) con el sonido actual");
        playButton.onClick = [this] { playTestNote(); };
        addAndMakeVisible (playButton);

        captureButton.setButtonText ("Capturar referencia");
        captureButton.setTooltip ("Guarda el sonido actual del plugin (p. ej. un preset de fábrica que te guste) como referencia de la categoría elegida"_u8);
        captureButton.onClick = [this] { captureReference(); };
        addAndMakeVisible (captureButton);

        referencesButton.onClick = [this] { showReferencesMenu(); };
        referencesButton.setTooltip ("Referencias capturadas para este plugin");
        addAndMakeVisible (referencesButton);

        checkToggle.setButtonText ("Comprobar el audio");
        checkToggle.setToggleState (true, juce::dontSendNotification);
        checkToggle.setTooltip ("Descarta los intentos que no suenan, saturan, están desafinados, tardan en sonar o no paran al soltar la nota"_u8);
        addAndMakeVisible (checkToggle);

        nameLabel.setText ("Nombre", juce::dontSendNotification);
        nameLabel.setColour (juce::Label::textColourId, Colours::textDim);
        addAndMakeVisible (nameLabel);
        nameEditor.setTooltip ("Nombre del preset (y del instrumento sampleado)");
        addAndMakeVisible (nameEditor);

        presetButton.setButtonText ("Guardar preset...");
        presetButton.setTooltip ("Guarda el preset (.vstpreset / .aupreset y .wtpreset) o abre uno guardado");
        presetButton.onClick = [this] { showPresetMenu(); };
        addAndMakeVisible (presetButton);

        statusLabel.setFont (juce::FontOptions (12.0f));
        statusLabel.setColour (juce::Label::textColourId, Colours::accent2);
        addAndMakeVisible (statusLabel);

        pluginChanged();
    }

    PresetGeneratorPanel::~PresetGeneratorPanel()
    {
        worker.reset();
    }

    void PresetGeneratorPanel::stop()
    {
        worker.reset();
        updateButtons();
    }

    void PresetGeneratorPanel::pluginChanged()
    {
        worker.reset();
        generator.analysePlugin();
        pendingPreset = false;
        nameEditor.setText (suggestName(), false);
        if (engine.getPlugin() == nullptr)
            setStatus ("Carga un plugin para generar presets");
        else
            setStatus (juce::String (generator.getNumVariable()) + " parámetros que se pueden variar (de "_u8
                       + juce::String ((int) generator.getParameters().size()) + "). Elige el tipo de sonido y pulsa GENERAR");
        updateButtons();
    }

    void PresetGeneratorPanel::setStatus (const juce::String& text, bool important)
    {
        statusLabel.setText (text, juce::dontSendNotification);
        statusLabel.setColour (juce::Label::textColourId, important ? Colours::accent : Colours::accent2);
    }

    void PresetGeneratorPanel::updateButtons()
    {
        const bool plugin = engine.getPlugin() != nullptr;
        const bool busy = worker != nullptr;
        generateButton.setButtonText (busy ? "Cancelar" : "GENERAR");
        generateButton.setEnabled (plugin);
        for (auto* c : { (juce::Component*) &modeBox, (juce::Component*) &categoryBox, (juce::Component*) &amountSlider,
                         (juce::Component*) &groupsButton, (juce::Component*) &captureButton, (juce::Component*) &referencesButton,
                         (juce::Component*) &presetButton, (juce::Component*) &playButton, (juce::Component*) &checkToggle })
            c->setEnabled (plugin && ! busy);
        backButton.setEnabled (plugin && ! busy && generator.canGoBack());
        forwardButton.setEnabled (plugin && ! busy && generator.canGoForward());
        const auto category = categoryBox.getText();
        const int refs = generator.getNumReferences (category);
        referencesButton.setButtonText ("Referencias (" + juce::String (refs) + ")");
    }

    PresetGenerator::Options PresetGeneratorPanel::makeOptions() const
    {
        PresetGenerator::Options o;
        o.mode = (PresetGenerator::Mode) juce::jlimit (0, 2, modeBox.getSelectedId() - 1);
        o.category = categoryBox.getText();
        o.amount = (float) amountSlider.getValue() / 100.0f;
        o.groups = groups;
        o.checkAudio = checkToggle.getToggleState();
        o.locked = engine.getMidiLearn().getLockedValues();   // e.g. the delay fixed at 0
        return o;
    }

    void PresetGeneratorPanel::generate()
    {
        if (engine.getPlugin() == nullptr || groups.empty())
        {
            setStatus (groups.empty() ? "Elige al menos un grupo en «Qué variar...»"_u8 : "Carga un plugin", true);
            return;
        }
        engine.sendAllNotesOff();
        setStatus ("Generando...");
        worker = std::make_unique<Worker> (*this, makeOptions());
        updateButtons();
        worker->startThread();
    }

    void PresetGeneratorPanel::generationFinished (const PresetGenerator::Result& result)
    {
        worker.reset();
        updateButtons();
        setStatus (result.message, ! result.ok);
        if (log) log ("Generador: " + result.message);

        if (result.ok)
        {
            pendingPreset = true;
            nameEditor.setText (suggestName(), false);
            if (onGenerated) onGenerated (getPresetName());
            playTestNote();
        }
    }

    void PresetGeneratorPanel::playTestNote()
    {
        auto& keys = engine.getKeyboardState();
        keys.allNotesOff (1);
        keys.noteOn (1, 60, 0.8f);
        juce::Component::SafePointer<PresetGeneratorPanel> safe (this);
        juce::Timer::callAfterDelay (1300, [safe] { if (safe != nullptr) safe->engine.getKeyboardState().noteOff (1, 60, 0.0f); });
    }

    juce::File PresetGeneratorPanel::getLibraryFolder() const
    {
        auto root = getLibraryRoot ? getLibraryRoot()
                                   : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Wavethings Autosampler").getChildFile ("Presets");
        const auto pluginName = engine.getPlugin() != nullptr ? engine.getPlugin()->getPluginDescription().name : juce::String ("Plugin");
        return root.getChildFile (juce::File::createLegalFileName (pluginName));
    }

    juce::String PresetGeneratorPanel::suggestName() const
    {
        auto prefix = categoryBox.getText().replace (" / ", "-");
        if (prefix.isEmpty()) prefix = "Preset";
        const auto folder = getLibraryFolder();
        for (int i = 1; i < 1000; ++i)
        {
            const auto name = prefix + " " + juce::String (i).paddedLeft ('0', 2);
            if (! folder.getChildFile (juce::File::createLegalFileName (name) + ".wtpreset").exists())
                return name;
        }
        return prefix;
    }

    juce::StringArray PresetGeneratorPanel::savePendingPreset (const juce::File& extraFolder)
    {
        juce::StringArray written;
        auto* plugin = engine.getPlugin();
        if (plugin == nullptr)
            return written;
        const auto name = getPresetName().isNotEmpty() ? getPresetName() : suggestName();
        written.addArray (PresetGenerator::savePresetFiles (*plugin, getLibraryFolder(), name));
        if (extraFolder != juce::File())
            written.addArray (PresetGenerator::savePresetFiles (*plugin, extraFolder, name));
        pendingPreset = false;
        nameEditor.setText (suggestName(), false);
        return written;
    }

    void PresetGeneratorPanel::captureReference()
    {
        const auto category = categoryBox.getText();
        juce::String name = "Referencia " + juce::String (generator.getNumReferences (category) + 1);
        if (auto* p = engine.getPlugin())
            if (p->getNumPrograms() > 1)
                if (const auto program = p->getProgramName (p->getCurrentProgram()).trim(); program.isNotEmpty())
                    name = program;
        generator.captureReference (category, name);
        setStatus ("Referencia de " + category + " capturada: " + name + ". Con 2 o más, «Desde referencias» las mezcla"_u8);
        if (modeBox.getSelectedId() != 2 && generator.getNumReferences (category) >= 2)
            setStatus ("Referencia de " + category + " capturada (" + juce::String (generator.getNumReferences (category))
                       + "). Elige el modo «Desde referencias» para mezclarlas"_u8);
        updateButtons();
    }

    void PresetGeneratorPanel::showGroupsMenu()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Qué variar al generar"_u8);
        for (int g = 0; g < (int) PresetGenerator::Group::numGroups; ++g)
        {
            const auto group = (PresetGenerator::Group) g;
            int count = 0;
            for (auto& p : generator.getParameters())
                count += (! p.excluded && p.group == group) ? 1 : 0;
            menu.addItem (1 + g, PresetGenerator::getGroupName (group) + "  (" + juce::String (count) + ")", count > 0, groups.count (group) > 0);
        }
        menu.addSeparator();
        int excluded = 0;
        for (auto& p : generator.getParameters())
            excluded += (p.excluded && ! MidiLearn::isHelperParameterName (p.name)) ? 1 : 0;
        menu.addItem (100, "Nunca se tocan: " + juce::String (excluded) + " (afinación, volumen general, bypass...) y los FIJOS"_u8, false, false);

        juce::Component::SafePointer<PresetGeneratorPanel> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (groupsButton), [safe] (int result)
        {
            if (safe == nullptr || result < 1 || result > (int) PresetGenerator::Group::numGroups)
                return;
            const auto group = (PresetGenerator::Group) (result - 1);
            if (safe->groups.count (group) > 0) safe->groups.erase (group);
            else                                safe->groups.insert (group);
            safe->showGroupsMenu();   // stay open to tick several
        });
    }

    void PresetGeneratorPanel::showReferencesMenu()
    {
        const auto category = categoryBox.getText();
        const auto& refs = generator.getReferences();
        juce::PopupMenu menu, others;
        menu.addSectionHeader ("Referencias de " + category);
        for (int i = 0; i < (int) refs.size(); ++i)
            if (refs[(size_t) i].category == category)
                menu.addItem (1 + i, refs[(size_t) i].name);

        juce::PopupMenu remove;
        for (int i = 0; i < (int) refs.size(); ++i)
            remove.addItem (1000 + i, refs[(size_t) i].category + ": " + refs[(size_t) i].name);
        menu.addSeparator();
        menu.addSubMenu ("Borrar", remove, ! refs.empty());
        if (refs.empty())
            menu.addItem (2000, "Aún no hay referencias. Elige un preset en el plugin y pulsa «Capturar referencia»"_u8, false, false);

        juce::Component::SafePointer<PresetGeneratorPanel> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (referencesButton), [safe] (int result)
        {
            if (safe == nullptr) return;
            auto& gen = safe->generator;
            if (result >= 1 && result <= (int) gen.getReferences().size())
            {
                // load it to listen
                const auto& r = gen.getReferences()[(size_t) (result - 1)];
                if (auto* p = safe->engine.getPlugin())
                    p->setStateInformation (r.state.getData(), (int) r.state.getSize());
                safe->setStatus ("Referencia cargada: " + r.name);
                safe->playTestNote();
            }
            else if (result >= 1000 && result < 2000)
            {
                gen.removeReference (result - 1000);
                safe->updateButtons();
            }
        });
    }

    void PresetGeneratorPanel::showPresetMenu()
    {
        juce::PopupMenu menu;
        menu.addItem (1, "Guardar \"" + (getPresetName().isNotEmpty() ? getPresetName() : suggestName()) + "\" en la biblioteca");
        menu.addItem (2, "Guardar en otra carpeta...");
        menu.addSeparator();
        menu.addItem (3, "Abrir un preset (.wtpreset / .vstpreset)...");
        menu.addItem (4, "Abrir la carpeta de presets de este plugin");

        juce::Component::SafePointer<PresetGeneratorPanel> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presetButton), [safe] (int result)
        {
            if (safe == nullptr) return;
            auto* plugin = safe->engine.getPlugin();
            if (plugin == nullptr) return;
            const auto name = safe->getPresetName().isNotEmpty() ? safe->getPresetName() : safe->suggestName();

            if (result == 1)
            {
                const auto files = PresetGenerator::savePresetFiles (*plugin, safe->getLibraryFolder(), name);
                safe->pendingPreset = false;
                safe->setStatus ("Guardado: " + name + "  (" + juce::String (files.size()) + " archivos en " + safe->getLibraryFolder().getFullPathName() + ")");
                if (safe->log) safe->log ("Preset guardado: " + files.joinIntoString (", "));
                safe->nameEditor.setText (safe->suggestName(), false);
            }
            else if (result == 2)
            {
                auto chooser = std::make_shared<juce::FileChooser> ("Carpeta para el preset", safe->getLibraryFolder());
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                      [safe, chooser, name] (const juce::FileChooser& fc)
                {
                    if (safe == nullptr || fc.getResult() == juce::File() || safe->engine.getPlugin() == nullptr) return;
                    const auto files = PresetGenerator::savePresetFiles (*safe->engine.getPlugin(), fc.getResult(), name);
                    safe->setStatus ("Guardado: " + name + " en " + fc.getResult().getFullPathName());
                });
            }
            else if (result == 3)
            {
                auto chooser = std::make_shared<juce::FileChooser> ("Abrir preset", safe->getLibraryFolder(), "*.wtpreset;*.vstpreset");
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                      [safe, chooser] (const juce::FileChooser& fc)
                {
                    if (safe == nullptr || ! fc.getResult().existsAsFile() || safe->engine.getPlugin() == nullptr) return;
                    juce::String error;
                    if (PresetGenerator::loadPresetFile (*safe->engine.getPlugin(), fc.getResult(), error))
                    {
                        safe->setStatus ("Preset cargado: " + fc.getResult().getFileNameWithoutExtension());
                        safe->nameEditor.setText (fc.getResult().getFileNameWithoutExtension(), false);
                        safe->playTestNote();
                    }
                    else
                        safe->setStatus (error, true);
                });
            }
            else if (result == 4)
            {
                safe->getLibraryFolder().createDirectory();
                safe->getLibraryFolder().startAsProcess();
            }
        });
    }

    void PresetGeneratorPanel::resized()
    {
        auto b = getLocalBounds();
        auto row = [&b] { auto r = b.removeFromTop (26); b.removeFromTop (4); return r; };
        {
            auto r = row();
            modeBox.setBounds (r.removeFromLeft (180));
            r.removeFromLeft (6);
            categoryBox.setBounds (r.removeFromLeft (150));
            r.removeFromLeft (10);
            groupsButton.setBounds (r.removeFromRight (104));
            r.removeFromRight (6);
            amountLabel.setBounds (r.removeFromLeft (70));
            amountSlider.setBounds (r);
        }
        {
            auto r = row();
            generateButton.setBounds (r.removeFromLeft (104));
            r.removeFromLeft (4);
            backButton.setBounds (r.removeFromLeft (24).reduced (2, 5));
            forwardButton.setBounds (r.removeFromLeft (24).reduced (2, 5));
            r.removeFromLeft (4);
            playButton.setBounds (r.removeFromLeft (80));
            r.removeFromLeft (10);
            captureButton.setBounds (r.removeFromLeft (140));
            r.removeFromLeft (4);
            referencesButton.setBounds (r.removeFromLeft (118));
            r.removeFromLeft (8);
            checkToggle.setBounds (r);
        }
        {
            auto r = row();
            nameLabel.setBounds (r.removeFromLeft (56));
            presetButton.setBounds (r.removeFromRight (130));
            r.removeFromRight (6);
            nameEditor.setBounds (r);
        }
        statusLabel.setBounds (b.removeFromTop (20));
    }
}
