#pragma once

#include <vector>

namespace mcd
{
    // Historique annuler / retablir par copies d'etat (thread message uniquement)
    template <typename State>
    class UndoHistory
    {
    public:
        explicit UndoHistory (size_t maxLevels = 40) : limit (maxLevels) {}

        void push (const State& current)
        {
            undoStack.push_back (current);
            if (undoStack.size() > limit)
                undoStack.erase (undoStack.begin());
            redoStack.clear();
        }

        // Echangent `current` avec l'etat voisin ; false s'il n'y en a pas
        bool undo (State& current) { return step (undoStack, redoStack, current); }
        bool redo (State& current) { return step (redoStack, undoStack, current); }

        bool canUndo() const noexcept { return ! undoStack.empty(); }
        bool canRedo() const noexcept { return ! redoStack.empty(); }
        void clear() { undoStack.clear(); redoStack.clear(); }

    private:
        static bool step (std::vector<State>& from, std::vector<State>& to, State& current)
        {
            if (from.empty())
                return false;
            to.push_back (current);
            current = from.back();
            from.pop_back();
            return true;
        }

        size_t limit;
        std::vector<State> undoStack, redoStack;
    };
}
