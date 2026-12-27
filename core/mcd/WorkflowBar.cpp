#include "WorkflowBar.h"

namespace mcd
{
WorkflowBar::Status WorkflowBar::statusOf (const SelectionTimeline& tl, bool drawing, bool processingOn)
{
    Status s;
    s.capture = tl.capture.getState();
    s.autoArmed = tl.capture.isAutoArmed();
    const auto v = tl.capture.getView();
    s.hasCapture = v.bins > 0;
    s.seconds = s.hasCapture ? v.seconds() : 0.0;
    s.hasDrawing = drawing;
    s.processingOn = processingOn;
    return s;
}

void WorkflowBar::setStatus (const Status& s)
{
    if (! (s == status))
    {
        status = s;
        repaint();
    }
}

juce::Rectangle<float> WorkflowBar::cell (int i) const
{
    const float w = (float) getWidth() / 4.0f;
    return juce::Rectangle<float> (w * (float) i, 0.0f, w, (float) getHeight()).reduced (3.0f, 1.0f);
}

int WorkflowBar::clickableAt (juce::Point<float> p) const
{
    for (int i = 0; i < 2; ++i)                 // seules les etapes 1 et 2 sont des actions
        if (cell (i).contains (p))
            return i;
    return -1;
}

void WorkflowBar::paint (juce::Graphics& g)
{
    const bool recording = status.capture == CaptureState::recording;
    const bool armed = status.capture == CaptureState::armed;
    const bool ready = status.hasCapture && status.hasDrawing && status.processingOn && ! recording;

    struct Step { juce::String title, detail; juce::Colour colour; bool lit; };
    const Step steps[] = {
        { T ("Remettre à zéro"), status.hasDrawing ? T ("efface les courbes du plug-in") : T ("rien à effacer"), style::text, false },
        { recording ? T ("■ Arrêter la capture") : T ("● Capturer la sélection"),
          recording ? T ("capture… ") + style::timeText (status.seconds)
                    : armed ? T ("armé : lancez la lecture")
                            : status.hasCapture ? style::timeText (status.seconds) + T (" capturées") : T ("cliquez, puis lancez la lecture"),
          recording ? style::alert : (armed ? style::global : style::channel), recording || armed || status.hasCapture },
        { T ("Dessiner"), status.hasDrawing ? T ("courbes présentes") : T ("tracez sur la forme d'onde"), style::channel, status.hasDrawing },
        { T ("Appliquer dans le DAW"),
          ready ? T ("prêt : lancez le rendu") : (! status.processingOn ? T ("traitement désactivé")
                                                    : status.hasDrawing ? T ("durée non capturée") : T ("en attente")),
          ready ? style::channel : style::text, ready }
    };

    for (int i = 0; i < 4; ++i)
    {
        auto r = cell (i);
        const auto& s = steps[i];
        g.setColour (s.lit ? s.colour.withAlpha (0.22f) : style::panel.brighter (i < 2 ? 0.12f : 0.03f));
        g.fillRoundedRectangle (r, 5.0f);
        if (i < 2 || s.lit)
        {
            g.setColour ((i == hover ? juce::Colours::white : s.colour).withAlpha (i == hover ? 0.7f : (s.lit ? 0.7f : 0.25f)));
            g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
        }

        auto num = r.removeFromLeft (30.0f);
        g.setColour (s.lit ? s.colour : style::text.withAlpha (0.45f));
        g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
        g.drawText (juce::String (i + 1), num, juce::Justification::centred);

        r.reduce (2.0f, 3.0f);
        g.setColour (style::text);
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        g.drawFittedText (s.title, r.removeFromTop (r.getHeight() * 0.52f).toNearestInt(), juce::Justification::centredLeft, 1);
        g.setColour (style::text.withAlpha (0.65f));
        g.setFont (juce::FontOptions (11.0f));
        g.drawFittedText (s.detail, r.toNearestInt(), juce::Justification::centredLeft, 1);
    }
}

void WorkflowBar::mouseMove (const juce::MouseEvent& e)
{
    const int h = clickableAt (e.position);
    if (h == hover)
        return;
    hover = h;
    setMouseCursor (h >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    setTooltip (h == 0 ? T ("Remet à zéro les courbes du plug-in (annulable). Les automations écrites dans le DAW ne sont pas touchées.")
              : h == 1 ? T ("Un plug-in ne voit pas la sélection du DAW : écoutez-la une fois pour obtenir sa durée et sa forme d'onde.")
                       : juce::String());
    repaint();
}

void WorkflowBar::mouseExit (const juce::MouseEvent&) { hover = -1; repaint(); }

void WorkflowBar::mouseUp (const juce::MouseEvent& e)
{
    const int down = clickableAt (e.mouseDownPosition), up = clickableAt (e.position);
    if (up < 0 || up != down)
        return;
    if (up == 0 && onReset)   onReset();
    if (up == 1 && onCapture) onCapture();
}
}
