#pragma once

#include "SelectionTimeline.h"
#include "Style.h"

namespace mcd
{
    // Les quatre etapes du travail dynamique, identiques dans tous les plug-ins :
    // 1 remettre a zero, 2 capturer, 3 dessiner, 4 appliquer dans le DAW.
    class WorkflowBar : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        std::function<void()> onReset, onCapture;

        struct Status
        {
            CaptureState capture = CaptureState::idle;
            bool autoArmed = false, hasCapture = false, hasDrawing = false, processingOn = true;
            double seconds = 0.0;
            bool operator== (const Status& o) const noexcept
            {
                return capture == o.capture && autoArmed == o.autoArmed && hasCapture == o.hasCapture
                    && hasDrawing == o.hasDrawing && processingOn == o.processingOn && seconds == o.seconds;
            }
        };

        void setStatus (const Status&);
        const Status& getStatus() const noexcept { return status; }
        static Status statusOf (const SelectionTimeline&, bool hasDrawing, bool processingOn);

        void paint (juce::Graphics&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

    private:
        juce::Rectangle<float> cell (int) const;
        int clickableAt (juce::Point<float>) const;
        Status status;
        int hover = -1;
    };
}
