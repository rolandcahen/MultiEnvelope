#pragma once

#include "CursorReplay.h"
#include "Style.h"

namespace mcd
{
    // Curseur, barre d'origine et les deux modes de lecture, identiques dans tous les plug-ins dynamiques.
    // L'editeur appelle attach() une fois, layout() quand sa taille change, update() a chaque image.
    class CursorLane
    {
    public:
        explicit CursorLane (CursorReplay& r, SelectionTimeline& t) : replay (r), timeline (t)
        {
            resumeBtn.setButtonText ("Pause / reprise");
            originBtn.setButtonText ("Origine fixe");
            resumeBtn.setTooltip (T ("La barre d'espace du DAW met en pause et reprend au même endroit. Un clic dans la règle déplace aussitôt la lecture.\n"
                                     "Cliquez de nouveau sur le bouton pour réentendre le son du DAW."));
            originBtn.setTooltip (T ("Chaque lecture repart de la barre orange. Un clic dans la règle déplace la barre et la lecture.\n"
                                     "Cliquez de nouveau sur le bouton pour réentendre le son du DAW."));
            resumeBtn.setColour (juce::TextButton::buttonOnColourId, style::wave.withAlpha (0.55f));
            originBtn.setColour (juce::TextButton::buttonOnColourId, style::global.withAlpha (0.6f));
            resumeBtn.setConnectedEdges (juce::Button::ConnectedOnRight);
            originBtn.setConnectedEdges (juce::Button::ConnectedOnLeft);
            resumeBtn.onClick = [this] { choose (PlayMode::resume); };
            originBtn.onClick = [this] { choose (PlayMode::origin); };
        }

        juce::TextButton resumeBtn, originBtn;
        std::function<void (const juce::String&)> onMessage;

        // Apres les pistes : les reperes passent au-dessus
        void attach (juce::Component& editor)
        {
            editor.addAndMakeVisible (resumeBtn);
            editor.addAndMakeVisible (originBtn);
            editor.addChildComponent (start);
            editor.addChildComponent (cursor);
        }

        // Prend sa place a droite de la ligne d'outils
        void layout (juce::Rectangle<int>& tools)
        {
            originBtn.setBounds (tools.removeFromRight (94));
            resumeBtn.setBounds (tools.removeFromRight (112));
        }

        void setVisible (bool shouldShow)
        {
            resumeBtn.setVisible (shouldShow);
            originBtn.setVisible (shouldShow);
            replay.setShown (shouldShow);
            if (! shouldShow)
            {
                start.setVisible (false);
                cursor.setVisible (false);
            }
        }

        // `area` : zone de temps des pistes, regle comprise, dans l'editeur
        void update (juce::Rectangle<int> area, bool dragging)
        {
            const float pos = timeline.viewPhase();
            const bool playing = timeline.isPlaying() && pos >= 0.0f && pos <= 1.0f;
            if (playing && ! dragging && timeline.isPositionReliable())
                replay.cursor = pos;               // a l'arret, le curseur reste la ou on s'est arrete

            place (cursor, area, replay.cursor);
            if (std::exchange (cursor.playing, playing) != playing)
                cursor.repaint();
            cursor.setVisible (true);

            const bool marked = replay.getMode() == PlayMode::origin;
            if (marked)
                place (start, area, replay.getOrigin());
            start.setVisible (marked);
            showMode();
        }

        const juce::Component& startMark() const noexcept { return start; }      // pour les tests

    private:
        static constexpr int halfWidth = 7;

        // Position de lecture : trait blanc et pointe vers le bas
        struct Cursor : juce::Component
        {
            Cursor() { setInterceptsMouseClicks (false, false); }
            void paint (juce::Graphics& g) override
            {
                const float x = (float) halfWidth + 0.5f;
                g.setColour (juce::Colours::white.withAlpha (playing ? 1.0f : 0.75f));
                g.fillRect (x - 0.75f, 8.0f, 1.5f, (float) getHeight() - 8.0f);
                juce::Path p;
                p.addTriangle (x - 6.0f, 6.0f, x + 6.0f, 6.0f, x, 17.0f);
                g.fillPath (p);
            }
            bool playing = false;
        };

        // Origine : barre orange fixe et drapeau
        struct Start : juce::Component
        {
            Start() { setInterceptsMouseClicks (false, false); }
            void paint (juce::Graphics& g) override
            {
                const float x = (float) halfWidth + 0.5f;
                g.setColour (style::global);
                g.fillRect (x - 1.0f, 0.0f, 2.0f, (float) getHeight());
                juce::Path p;
                p.addTriangle (x, 0.0f, x + 7.0f, 5.0f, x, 10.0f);
                g.fillPath (p);
            }
        };

        static void place (juce::Component& c, juce::Rectangle<int> area, double phase)
        {
            const int x = area.getX() + juce::roundToInt (phase * area.getWidth());
            c.setBounds (x - halfWidth, area.getY(), 2 * halfWidth + 1, area.getHeight());
        }

        void showMode()
        {
            resumeBtn.setToggleState (replay.getMode() == PlayMode::resume, juce::dontSendNotification);
            originBtn.setToggleState (replay.getMode() == PlayMode::origin, juce::dontSendNotification);
        }

        void choose (PlayMode m)
        {
            replay.setMode (replay.getMode() == m ? PlayMode::daw : m);
            showMode();
            if (replay.getMode() == PlayMode::daw)
                say (T ("Vous entendez le son du DAW."));
            else if (! replay.available())
                say (T ("Capturez d'abord la sélection (étape 2) : c'est ce son que ce mode fait réécouter."));
            else if (! timeline.isPlaying())
                say (m == PlayMode::resume ? T ("Lancez la lecture dans le DAW : elle partira du curseur blanc et y reprendra après chaque pause.")
                                           : T ("Lancez la lecture dans le DAW : elle partira toujours de la barre orange."));
        }
        void say (const juce::String& s) { if (onMessage) onMessage (s); }

        CursorReplay& replay;
        SelectionTimeline& timeline;
        Start start;
        Cursor cursor;
    };
}
