#include "PluginEditor.h"

using namespace me;
namespace style = mcd::style;

namespace
{
    const char* const dynamicHelp = "Clic : ajouter un point · Glisser : déplacer (Maj = fin, Cmd = sans aimant) · Cmd-glisser : dessin libre · "
                                    "Double-clic : effacer · Clic droit : outils · Clic dans la règle : placer le curseur";
    const char* const channelHelp = "Clic : ajouter un point · Glisser : déplacer (Maj = fin) · Double-clic : effacer · Clic droit : outils · "
                                    "Clic sur un numéro : choisir (Cmd : plusieurs, Maj : une suite) · Canaux choisis : modifiés ensemble, Option pour un seul";
}

//==============================================================================
MultiEnvelopeEditor::MultiEnvelopeEditor (MultiEnvelopeProcessor& p)
    : AudioProcessorEditor (&p), view (p), staticView (p), lane (p.getReplay(), p.getTimeline()), proc (p), meters (p, p.levels)
{
    setLookAndFeel (&lnf);
    meters.predicted = &view.predictedPeak;
    staticView.outLevels = &meters.outLevels;

    staticBtn.setButtonText ("Statique");
    dynamicBtn.setButtonText ("Dynamique");
    globalBtn.setButtonText ("Global");
    channelsBtn.setButtonText ("Canaux");
    style::makeSwitch (staticBtn, dynamicBtn, style::wave);
    style::makeSwitch (globalBtn, channelsBtn, style::channel);
    staticBtn.onClick   = [this] { setMode (false, proc.showChannels); };
    dynamicBtn.onClick  = [this] { setMode (true, proc.showChannels); };
    globalBtn.onClick   = [this] { setMode (proc.showDynamic, false); };
    channelsBtn.onClick = [this] { setMode (proc.showDynamic, true); };

    style::makeSwitch (allBtn, chosenBtn, style::channel);
    allBtn.setButtonText ("Tous");
    allBtn.setTooltip (T ("Affiche la globale et tous les canaux"));
    chosenBtn.setButtonText (T ("Canaux choisis"));
    chosenBtn.setTooltip (T ("N'affiche que les canaux choisis, en grand. La globale reste en pointillés.\n"
                             "Une modification faite sur l'un d'eux s'applique à tous ; avec Option (Alt), à lui seul."));
    pickBtn.setButtonText (T ("Choisir ▾"));
    pickBtn.setTooltip (T ("Liste des canaux. On peut aussi cliquer sur leur numéro à gauche des pistes : "
                           "Cmd-clic pour en ajouter ou en retirer, Maj-clic pour une suite.\n"
                           "« Modifier ensemble » décoché : chaque canal choisi se modifie seul."));
    allBtn.onClick    = [this] { setChosen (false); };
    chosenBtn.onClick = [this] { setChosen (true); };
    pickBtn.onClick   = [this] { showChannelMenu(); };

    workflow.onReset = [this] { proc.setEnvelopes (EnvSet {}, true); };
    workflow.onCapture = [this]
    {
        if (proc.getCaptureState() == CaptureState::idle) proc.armCapture();
        else                                               proc.stopCapture();
        refreshWorkflow();
    };

    undoBtn.setButtonText ("Annuler");
    redoBtn.setButtonText (T ("Rétablir"));
    fileBtn.setButtonText (T ("Fichier ▾"));
    undoBtn.onClick = [this] { proc.undo(); };
    redoBtn.onClick = [this] { proc.redo(); };
    fileBtn.onClick = [this] { showFileMenu(); };

    const auto name = [] (juce::Label& l, const char* text) { l.setText (T (text), juce::dontSendNotification); };
    name (curveLabel, "Courbe");
    name (rangeLabel, "Plage (dB)");
    name (durLabel, "Durée (s)");
    name (timeLabel, "Temps");
    name (inLabel, "Entrée");
    name (outLabel, "Sortie");

    curveBox.setTooltip (T ("Droites : segments droits à l'écran (en dB)\n"
                            "Linéaire : l'amplitude varie régulièrement, courbe à l'écran\n"
                            "Exponentielle : départ ou fin très progressifs, côté faible\n"
                            "Spline : passe en douceur par tous les points"));
    curveBox.onChange = [this] { if (curveBox.getSelectedId() > 0) curveAtt->setValueAsCompleteGesture ((float) (curveBox.getSelectedId() - 1)); };
    timeBox.addItemList ({ T ("Début du rendu"), T ("Timeline du DAW"), "Automatique" }, 1);
    timeBox.setTooltip (T ("Automatique : suit la timeline du DAW quand la sélection y a été capturée, sinon part du début du rendu."));
    floorBtn.setButtonText (T ("Plancher = silence"));
    envOnBtn.setButtonText (T ("Enveloppes actives"));

    for (auto* s : { &minSlider, &maxSlider })
    {
        s->setSliderStyle (juce::Slider::IncDecButtons);
        s->setTextBoxStyle (juce::Slider::TextBoxLeft, false, 46, 22);
        s->setIncDecButtonsMode (juce::Slider::incDecButtonsDraggable_Vertical);
    }
    for (auto* s : { &inSlider, &outSlider })
    {
        s->setSliderStyle (juce::Slider::LinearHorizontal);
        s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);
        s->setDoubleClickReturnValue (true, 0.0);
        s->setTextValueSuffix (" dB");
    }

    durEditor.setInputRestrictions (12, "0123456789.,:");
    durEditor.setJustification (juce::Justification::centredRight);
    durEditor.onReturnKey = durEditor.onFocusLost = [this] { applyTypedDuration(); };

    restartBtn.setButtonText (T ("↺ Début"));
    restartBtn.setTooltip (T ("Reprend au début de la sélection, ou à la barre orange en origine fixe"));
    restartBtn.onClick = [this] { proc.restartPosition(); };
    clipResetBtn.setButtonText (T ("Effacer les clips"));
    clipResetBtn.onClick = [this] { proc.resetAllClips(); };
    flatBtn.setButtonText (T ("Tous les canaux à 0 dB"));
    flatBtn.onClick = [this] { staticView.resetAll(); };

    message.setColour (juce::Label::textColourId, style::text.withAlpha (0.55f));
    message.setFont (juce::FontOptions (11.5f));
    message.setMinimumHorizontalScale (0.7f);

    for (auto* c : std::initializer_list<juce::Component*> {
             &staticBtn, &dynamicBtn, &globalBtn, &channelsBtn, &undoBtn, &redoBtn, &fileBtn, &workflow, &allBtn, &chosenBtn, &pickBtn,
             &curveLabel, &curveBox, &floorBtn, &envOnBtn, &rangeLabel, &minSlider, &maxSlider, &timeLabel, &timeBox,
             &durLabel, &durEditor, &restartBtn, &clipResetBtn, &flatBtn, &message,
             &inLabel, &inSlider, &outLabel, &outSlider, &view, &staticView, &meters })
        addAndMakeVisible (c);
    lane.attach (*this);
    lane.onMessage = [this] (const juce::String& s) { showMessage (s); };
    proc.getReplay().setEditorOpen (true);

    curveAtt = std::make_unique<juce::ParameterAttachment> (*proc.apvts.getParameter (ParamID::curve), [this] (float v) { showCurve (juce::roundToInt (v)); });
    curveAtt->sendInitialUpdate();
    timeAtt  = std::make_unique<APVTS::ComboBoxAttachment> (proc.apvts, ParamID::timeBase, timeBox);
    floorAtt = std::make_unique<APVTS::ButtonAttachment> (proc.apvts, ParamID::floorOff, floorBtn);
    envOnAtt = std::make_unique<APVTS::ButtonAttachment> (proc.apvts, ParamID::envOn, envOnBtn);
    minAtt   = std::make_unique<APVTS::SliderAttachment> (proc.apvts, ParamID::rangeMin, minSlider);
    maxAtt   = std::make_unique<APVTS::SliderAttachment> (proc.apvts, ParamID::rangeMax, maxSlider);
    inAtt    = std::make_unique<APVTS::SliderAttachment> (proc.apvts, ParamID::inGain, inSlider);
    outAtt   = std::make_unique<APVTS::SliderAttachment> (proc.apvts, ParamID::outGain, outSlider);

    setWantsKeyboardFocus (true);
    setResizable (true, true);
    setResizeLimits (900, 520, 2600, 1800);
    setSize (1200, 720);
    setMode (proc.showDynamic, proc.showChannels);
    refreshDuration();
    view.refreshIfNeeded();
    refreshWorkflow();
    startTimerHz (30);
}

MultiEnvelopeEditor::~MultiEnvelopeEditor()
{
    stopTimer();
    proc.getReplay().setEditorOpen (false);
    setLookAndFeel (nullptr);
}

void MultiEnvelopeEditor::setMode (bool dynamic, bool perChannel)
{
    proc.showDynamic = dynamic;
    proc.showChannels = perChannel;
    style::setSwitch (staticBtn, dynamicBtn, dynamic);
    style::setSwitch (globalBtn, channelsBtn, perChannel);
    if (view.isPerChannel() != perChannel)
        view.setPerChannel (perChannel);

    for (auto* c : std::initializer_list<juce::Component*> {
             &globalBtn, &channelsBtn, &undoBtn, &redoBtn, &workflow, &curveLabel, &curveBox, &floorBtn, &envOnBtn,
             &rangeLabel, &minSlider, &maxSlider, &timeLabel, &timeBox, &durLabel, &durEditor, &restartBtn, &view })
        c->setVisible (dynamic);
    for (auto* c : { &allBtn, &chosenBtn, &pickBtn })
        c->setVisible (dynamic && perChannel);
    style::setSwitch (allBtn, chosenBtn, proc.showChosen);
    staticView.setVisible (! dynamic);
    flatBtn.setVisible (! dynamic);
    lane.setVisible (dynamic);
    messageUntil = 0;
    message.setText (helpText(), juce::dontSendNotification);
    resized();
    repaint();
}

juce::String MultiEnvelopeEditor::helpText() const
{
    return ! proc.showDynamic ? juce::String() : T (proc.showChannels ? channelHelp : dynamicHelp);
}

void MultiEnvelopeEditor::setChosen (bool chosen)
{
    proc.showChosen = chosen;
    if (chosen && ! view.chosenOnly())             // rien de choisi : on commence par le premier canal
        proc.chosen = 1;
    style::setSwitch (allBtn, chosenBtn, chosen);
    view.refreshIfNeeded();
}

// La liste se rouvre après chaque choix, pour en cocher plusieurs ; un clic ailleurs la ferme
void MultiEnvelopeEditor::showChannelMenu()
{
    const int n = view.numChannels();
    juce::PopupMenu m;
    m.addItem (100, T ("Afficher tous les canaux"), proc.showChosen);
    m.addItem (101, T ("Modifier ensemble les canaux choisis"), true, proc.groupEdit);
    m.addSeparator();
    for (int c = 0; c < n; ++c)
        m.addItem (c + 1, T ("Canal ") + mcd::channelName (proc, c), true, proc.isChosen (c));
    juce::Component::SafePointer<MultiEnvelopeEditor> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&pickBtn).withMinimumNumColumns (1 + (n - 1) / 16), [safe] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r == 100) { safe->setChosen (false); return; }
        if (r == 101) { safe->proc.groupEdit = ! safe->proc.groupEdit; safe->view.repaint(); return; }
        safe->pickChannel (r - 1);
        safe->showChannelMenu();
    });
}

void MultiEnvelopeEditor::pickChannel (int ch)
{
    proc.chosen ^= (juce::uint64) 1 << ch;
    proc.showChosen = true;
    proc.showChosen = view.chosenOnly();           // plus aucun canal : retour à tous
    style::setSwitch (allBtn, chosenBtn, proc.showChosen);
    view.refreshIfNeeded();
}

bool MultiEnvelopeEditor::keyPressed (const juce::KeyPress& k)
{
    if (proc.showDynamic && k.getModifiers().isCommandDown() && k.getKeyCode() == 'Z')
    {
        if (k.getModifiers().isShiftDown()) proc.redo();
        else                                proc.undo();
        return true;
    }
    return false;
}

// Le menu propose les quatre courbes ; une courbe de la 1.1 n'y figure que si la session l'utilise encore
void MultiEnvelopeEditor::showCurve (int index)
{
    curveBox.clear (juce::dontSendNotification);
    const auto add = [this] (const char* name, Curve c) { curveBox.addItem (T (name), (int) c + 1); };
    add ("Droites", Curve::straight);
    add ("Linéaire (amplitude)", Curve::linear);
    add ("Exponentielle", Curve::exponential);
    add ("Spline (douce)", Curve::spline);
    if (index < (int) Curve::straight)
    {
        curveBox.addSeparator();
        add (index == 0 ? "Ancienne : linéaire dB" : "Ancienne : douce", (Curve) index);
    }
    curveBox.setSelectedId (index + 1, juce::dontSendNotification);
}

void MultiEnvelopeEditor::applyTypedDuration()
{
    const auto txt = durEditor.getText().replaceCharacter (',', '.');
    const double s = txt.contains (":")
        ? txt.upToFirstOccurrenceOf (":", false, false).getDoubleValue() * 60.0 + txt.fromFirstOccurrenceOf (":", false, false).getDoubleValue()
        : txt.getDoubleValue();
    // Le champ est arrondi : ne pas remplacer la durée exacte si l'utilisateur n'a rien changé
    if (s > 0.0 && std::abs (s - proc.getDurationSeconds()) > 0.0006)
        proc.setDurationSeconds (s);
    lastDuration = -1.0;
}

void MultiEnvelopeEditor::refreshDuration()
{
    lastDuration = proc.getDurationSeconds();
    if (! durEditor.hasKeyboardFocus (true))
        durEditor.setText (juce::String (lastDuration, 3), false);
}

void MultiEnvelopeEditor::refreshWorkflow()
{
    workflow.setStatus (mcd::WorkflowBar::statusOf (proc.getTimeline(), ! proc.getEnvelopes().isFlatZero(), proc.envelopesOn()));
}

void MultiEnvelopeEditor::updateCursor()
{
    if (proc.showDynamic)
        lane.update ((view.timeArea() + view.getPosition()).withTop (view.getY()), view.isDraggingCursor());
}

void MultiEnvelopeEditor::showMessage (const juce::String& s)
{
    message.setText (s, juce::dontSendNotification);
    messageUntil = juce::Time::getMillisecondCounter() + 5000;
}

//==============================================================================
void MultiEnvelopeEditor::showFileMenu()
{
    juce::PopupMenu m;
    m.addItem (1, T ("Ouvrir des enveloppes…"));
    m.addItem (2, T ("Enregistrer les enveloppes…"));
    m.addItem (5, T ("Effacer la capture"), proc.getWaveView().bins > 0 && proc.getCaptureState() != CaptureState::recording);
    m.addSeparator();
    m.addItem (3, T ("Journal de diagnostic (hôte, transport, position)"), true, proc.getDiagnostics());
    m.addItem (4, T ("Montrer le journal dans le Finder"), proc.getDiagnosticFile().existsAsFile());
    juce::Component::SafePointer<MultiEnvelopeEditor> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&fileBtn), [safe] (int r)
    {
        if (safe == nullptr || r == 0) return;
        auto& pr = safe->proc;
        switch (r)
        {
            case 3:
                pr.setDiagnostics (! pr.getDiagnostics());
                safe->showMessage (pr.getDiagnostics() ? T ("Journal activé : ") + pr.getDiagnosticFile().getFileName() : T ("Journal désactivé"));
                break;
            case 4:  pr.getDiagnosticFile().revealToUser(); break;
            case 5:  pr.clearCapture(); break;
            default: safe->chooseFile (r == 2); break;
        }
    });
}

void MultiEnvelopeEditor::chooseFile (bool save)
{
    auto dir = mcd::presetFolder ("Multi Envelope");
    dir.createDirectory();

    chooser = std::make_unique<juce::FileChooser> (save ? T ("Enregistrer les enveloppes") : T ("Ouvrir des enveloppes"),
                                                   save ? dir.getChildFile ("Enveloppes.menv") : dir, "*.menv");
    const int flags = save ? (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting)
                           : juce::FileBrowserComponent::openMode;

    juce::Component::SafePointer<MultiEnvelopeEditor> safe (this);
    chooser->launchAsync (flags | juce::FileBrowserComponent::canSelectFiles, [safe, save] (const juce::FileChooser& fc)
    {
        if (safe == nullptr) return;
        auto f = fc.getResult();
        if (f == juce::File()) return;
        const bool ok = save ? safe->proc.saveEnvelopeFile (f.withFileExtension ("menv"))
                             : safe->proc.loadEnvelopeFile (f);
        safe->showMessage ((ok ? T ("OK : ") : T ("Échec : ")) + f.getFileName());
    });
}

//==============================================================================
void MultiEnvelopeEditor::timerCallback()
{
    proc.closeCaptureIfSilentHost();
    proc.serviceReplay();
    // Une session rechargée peut avoir changé l'onglet
    if (proc.showDynamic != dynamicBtn.getToggleState() || proc.showChannels != channelsBtn.getToggleState())
        setMode (proc.showDynamic, proc.showChannels);

    if (proc.showChosen != chosenBtn.getToggleState())
        style::setSwitch (allBtn, chosenBtn, proc.showChosen);

    if (proc.getDurationSeconds() != lastDuration)
        refreshDuration();
    undoBtn.setEnabled (proc.canUndo());
    redoBtn.setEnabled (proc.canRedo());

    if (messageUntil != 0 && juce::Time::getMillisecondCounter() > messageUntil)
    {
        messageUntil = 0;
        message.setText (helpText(), juce::dontSendNotification);
    }

    meters.refresh();
    refreshWorkflow();
    view.refreshIfNeeded();
    updateCursor();
    if (staticView.isVisible())
        staticView.repaint();
}

void MultiEnvelopeEditor::paint (juce::Graphics& g)
{
    g.fillAll (style::background);
    g.setColour (style::panel);
    g.fillRect (getLocalBounds().removeFromTop (view.isVisible() ? lane.originBtn.getY() - 6 : style::headerHeight));
    g.fillRect (getLocalBounds().removeFromBottom (64));

    auto title = getLocalBounds().removeFromTop (style::headerHeight).withTrimmedLeft (style::margin).removeFromLeft (170);
    g.setColour (style::text);
    g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
    g.drawText ("MULTI ENVELOPE", title.removeFromTop (28), juce::Justification::bottomLeft);
    g.setColour (style::text.withAlpha (0.45f));
    g.setFont (juce::FontOptions (10.0f));
    g.drawText ("MCD Plugin Suite", title, juce::Justification::topLeft);
}

void MultiEnvelopeEditor::resized()
{
    using namespace style;
    auto r = getLocalBounds();

    // En-tête commun : titre, onglets, vue, annuler, fichier
    auto head = r.removeFromTop (headerHeight).reduced (margin, 8);
    head.removeFromLeft (170);
    staticBtn.setBounds (head.removeFromLeft (92));
    dynamicBtn.setBounds (head.removeFromLeft (92));
    head.removeFromLeft (24);
    globalBtn.setBounds (head.removeFromLeft (76));
    channelsBtn.setBounds (head.removeFromLeft (76));
    fileBtn.setBounds (head.removeFromRight (90));
    head.removeFromRight (gap);
    redoBtn.setBounds (head.removeFromRight (74));
    head.removeFromRight (4);
    undoBtn.setBounds (head.removeFromRight (74));

    if (proc.showDynamic)
    {
        workflow.setBounds (r.removeFromTop (44).reduced (margin - 3, 0));
        auto row = r.removeFromTop (rowHeight + 10).reduced (margin, 5);
        envOnBtn.setBounds (row.removeFromLeft (142));
        durLabel.setBounds (row.removeFromLeft (64));
        durEditor.setBounds (row.removeFromLeft (70).reduced (0, 3));
        row.removeFromLeft (8);
        timeLabel.setBounds (row.removeFromLeft (48));
        timeBox.setBounds (row.removeFromLeft (128).reduced (0, 2));
        row.removeFromLeft (4);
        restartBtn.setBounds (row.removeFromLeft (64).reduced (0, 2));
        row.removeFromLeft (8);
        curveLabel.setBounds (row.removeFromLeft (52));
        curveBox.setBounds (row.removeFromLeft (150).reduced (0, 2));

        // Fenêtre étroite : la plage passe sur une seconde ligne
        if (row.getWidth() < 412)
            row = r.removeFromTop (rowHeight).reduced (margin, 2);
        row.removeFromLeft (8);
        floorBtn.setBounds (row.removeFromLeft (142));
        rangeLabel.setBounds (row.removeFromLeft (70));
        minSlider.setBounds (row.removeFromLeft (92).reduced (0, 4));
        row.removeFromLeft (4);
        maxSlider.setBounds (row.removeFromLeft (92).reduced (0, 4));
    }

    // Bas : volumes, aide
    auto bottom = r.removeFromBottom (64).reduced (margin, 6);
    message.setBounds (bottom.removeFromBottom (20));
    auto volumes = bottom.removeFromTop (rowHeight);
    clipResetBtn.setBounds (volumes.removeFromRight (130).reduced (0, 2));
    volumes.removeFromRight (12);
    if (! proc.showDynamic)
    {
        flatBtn.setBounds (volumes.removeFromRight (170).reduced (0, 2));
        volumes.removeFromRight (12);
    }
    auto a = volumes.removeFromLeft (volumes.getWidth() / 2);
    inLabel.setBounds (a.removeFromLeft (56));
    inSlider.setBounds (a.reduced (4, 0));
    outLabel.setBounds (volumes.removeFromLeft (56));
    outSlider.setBounds (volumes.reduced (4, 0));

    // Centre : vue du mode choisi + vumètres
    auto mid = r.reduced (margin, 6);
    meters.setBounds (mid.removeFromRight (meterWidth));
    mid.removeFromRight (8);
    if (proc.showDynamic)
    {
        auto tools = mid.removeFromTop (24);
        mid.removeFromTop (4);
        lane.layout (tools);
        allBtn.setBounds (tools.removeFromLeft (60));
        chosenBtn.setBounds (tools.removeFromLeft (120));
        tools.removeFromLeft (6);
        pickBtn.setBounds (tools.removeFromLeft (90));
    }
    view.setBounds (mid);
    staticView.setBounds (mid);
    updateCursor();
}
