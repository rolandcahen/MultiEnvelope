#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <mcd/TimelineDrawing.h>
#include "Group.h"
#include "PluginProcessor.h"

//==============================================================================
// Vue principale : forme d'onde capturée + enveloppes BPF éditables
class EnvelopeView : public juce::Component, private juce::ScrollBar::Listener
{
public:
    explicit EnvelopeView (MultiEnvelopeProcessor&);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void modifierKeysChanged (const juce::ModifierKeys&) override;

    void setPerChannel (bool);
    bool isPerChannel() const noexcept { return perChannel; }

    // Canaux choisis : clic sur un en-tête (Cmd : ajouter ou retirer, Maj : une suite)
    void chooseByClick (int ch, const juce::ModifierKeys&);
    bool chosenOnly() const;                    // n'affiche que les canaux choisis
    int  numChannels() const;
    juce::Rectangle<float> laneArea (int env) const;     // vide si la piste n'est pas affichée
    std::function<void()> onChoice;

    // Redessine seulement si le contenu a changé : à 64 canaux, le tracé complet est coûteux
    bool refreshIfNeeded();
    juce::Rectangle<int> timeArea() const;      // zone que parcourt le curseur de lecture

    // Crête de sortie prévue par canal (d'après la capture), en gain linéaire ; -1 si pas de capture
    std::array<float, me::maxChannels> predictedPeak {};
    void updatePrediction();

    bool isDraggingCursor() const noexcept { return ruler.isActive(); }

    void applyToEnvelope (int env, int operation);      // opération du menu, sur tout le groupe

    std::function<void()> onEdit;    // appelé après chaque modification d'enveloppe

private:
    struct Lane
    {
        int env;                          // 0 = globale, 1.. = canal
        juce::Rectangle<float> header, area;
    };

    // Tout ce dont dépend l'image affichée
    struct Content
    {
        std::vector<float> params;
        double duration = 0.0;
        int envVersion = 0, changes = 0, bins = 0, capture = 0, channels = 0;
        bool only = false;
        juce::uint64 chosen = 0;
        bool operator== (const Content& o) const noexcept
        {
            return params == o.params && duration == o.duration && envVersion == o.envVersion && changes == o.changes
                && bins == o.bins && capture == o.capture && channels == o.channels && only == o.only && chosen == o.chosen;
        }
    };
    Content currentContent() const;

    std::vector<Lane> lanes() const;
    int laneAt (juce::Point<float>) const;
    std::vector<int> shownChannels() const;
    juce::Rectangle<float> lanesArea() const;
    float channelLaneHeight() const;            // au moins minLane : au-delà, la liste défile
    void updateScroll();

    float dbToY (float db, const juce::Rectangle<float>& r) const noexcept;
    float yToDb (float y, const juce::Rectangle<float>& r) const noexcept;
    float xToT (float x, const juce::Rectangle<float>& r) const noexcept;
    float tToX (float t, const juce::Rectangle<float>& r) const noexcept;
    int   hitPoint (const Lane&, juce::Point<float>) const;
    float envGain (int env, float t, int& cursor) const noexcept;
    float processedGain (int ch, float t) const noexcept;     // volumes × globale × canal

    void drawLane (juce::Graphics&, const Lane&, bool isFocusLane);
    void drawWave (juce::Graphics&, juce::Rectangle<float>, int ch, bool maxOfAll);
    void drawEnvelope (juce::Graphics&, const juce::Rectangle<float>&, int env, juce::Colour, float thickness, bool dashed, bool showPoints);

    void scrollBarMoved (juce::ScrollBar*, double) override { repaint(); }
    void showPointMenu (int env, int point);
    void showEnvelopeMenu (int env);
    void commit();
    float rulerPhase (float x) const { return xToT (x, timeArea().toFloat()); }

    juce::String envName (int env) const;
    juce::String groupName (int env) const;

    // Édition de groupe : enveloppes des canaux choisis avec env, lui non compris
    std::vector<int> companions (int env) const;
    int  linkedPoint (int env) const;           // point qui suit celui qu'on survole ou qu'on tient, -1 sinon
    void moveCompanions();                      // d'après base, pour le point tenu
    void setPoint (int env, int point, float db);       // dans tout le groupe
    void removePoint (int env, int point);              // idem
    float levelOf (const me::Bpf& b, float t) const noexcept
    {
        return me::levelAt (b, t, proc.rangeMin(), proc.rangeMax(), proc.floorIsSilence(), proc.curve());
    }
    float follow (float before, float now, float other) const noexcept
    {
        return me::followDb (before, now, other, proc.rangeMin(), proc.rangeMax(), proc.floorIsSilence());
    }

    MultiEnvelopeProcessor& proc;
    bool perChannel = false;

    me::EnvSet working, base;                   // base : les enveloppes au début du geste
    bool alone = false;                         // Option : le canal seul, sans son groupe
    int grabbed = -1;                           // point de base qu'on tient, -1 pour un point ajouté
    int dragLane = -1, dragEnv = -1, dragPoint = -1;
    mcd::RulerDrag ruler { proc.getReplay() };
    bool freehand = false;
    float lastFreeT = 0.0f;
    float dragStartDb = 0.0f, dragStartY = 0.0f;

    int hoverEnv = -1, hoverPoint = -1;
    juce::Point<float> hoverPos { -1.0f, -1.0f };

    Content shown;
    juce::ScrollBar scroll { true };
    static constexpr float headerW = 78.0f, rulerH = 20.0f, infoH = 18.0f, minLane = 46.0f, scrollW = 10.0f;
};
