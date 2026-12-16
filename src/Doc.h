#pragma once
#include "Engine.h"

// graphite surfaces, blue for selection and active state (as in Logic), amber kept for warnings and tempo.
// spacing follows a 4 / 8 px grid; corners 3-6 px; 1 px dark seams with a faint light edge above
namespace theme
{
    inline const juce::Colour bg { 0xff1b1e22 }, panel { 0xff262a30 }, slot { 0xff363b43 },
        text { 0xffe3e7ec }, dim { 0xff8b939d }, accent { 0xff3d8ef0 }, signal { 0xff2b6cc4 },
        mute { 0xff4fb8d8 }, solo { 0xffe8c22a }, rec { 0xffe0485a }, amber { 0xfff0a030 },
        seam { 0xff0b0d10 }, well { 0xff111418 };
}

// undo history and the unsaved-changes flag; message thread only.
// steps point at channels, so clear() before a channel is deleted or replaced
struct Doc
{
    using Fn = std::function<void()>;
    using Lists = std::vector<std::pair<Channel*, std::vector<Clip>>>;
    struct Step { Fn undo, redo; };

    std::vector<Step> done, undone;
    bool dirty = false;

    void push (Fn undo, Fn redo)
    {
        if (group != nullptr) // inside a group: collected, pushed as one step when the group ends
        {
            group->push_back (Step { std::move (undo), std::move (redo) });
            return;
        }
        done.push_back (Step { std::move (undo), std::move (redo) });
        if (done.size() > 200) done.erase (done.begin());
        undone.clear();
        dirty = true;
    }

    void touch() { dirty = true; } // a change that has no undo

    // everything pushed while a Group lives becomes one undo step (undone in reverse order)
    struct Group
    {
        explicit Group (Doc& d) : doc (d)
        {
            if (doc.group == nullptr) { doc.group = std::make_shared<std::vector<Step>>(); owner = true; }
        }
        ~Group()
        {
            if (! owner) return;
            auto steps = std::move (doc.group);
            doc.group = nullptr;
            if (steps->empty()) return;
            doc.push ([steps] { for (auto it = steps->rbegin(); it != steps->rend(); ++it) it->undo(); },
                      [steps] { for (auto& s : *steps) s.redo(); });
        }
        Doc& doc;
        bool owner = false;
    };
    void clear() { done.clear(); undone.clear(); }
    bool undo() { return step (done, undone, true); }
    bool redo() { return step (undone, done, false); }

    // sets a switch and records it for undo
    void flag (std::atomic<bool>& f, bool after)
    {
        const bool before = f.exchange (after);
        if (before != after)
            push ([p = &f, before] { *p = before; }, [p = &f, after] { *p = after; });
    }

    // sets a send target or an output and records it for undo
    void route (Engine& e, Channel*& slot, Channel* target)
    {
        auto* before = slot;
        if (before == target) return;
        e.route (slot, target);
        push ([p = &e, s = &slot, before] { p->route (*s, before); },
              [p = &e, s = &slot, target] { p->route (*s, target); });
    }

    // replaces the region lists of one or more channels as a single undo step
    void setClipLists (Engine& e, Lists next)
    {
        Lists prev;
        for (auto& n : next) prev.emplace_back (n.first, e.getClips (*n.first));
        for (auto& n : next) e.setClips (*n.first, n.second);

        auto restore = [p = &e] (Lists lists) { return [p, lists] { for (auto& x : lists) p->setClips (*x.first, x.second); }; };
        push (restore (std::move (prev)), restore (std::move (next)));
    }

    // replaces the points of one automation lane (creating it) as a single undo step
    void setLane (Engine& e, Channel& c, const LaneKey& k, std::vector<AutoPoint> next, const juce::String& name = {})
    {
        auto prev = e.getPoints (c, k);
        e.setPoints (c, k, next, name);
        push ([p = &e, ch = &c, k, prev] { p->setPoints (*ch, k, prev); },
              [p = &e, ch = &c, k, next] { p->setPoints (*ch, k, next); });
    }

    // the old insert stays alive in the history, so undo can bring it back. a playing insert fades out first
    // (the engine finishes the swap a moment later), so changing plug-ins never clicks
    void replaceInsert (Engine& e, Channel& c, int i, std::unique_ptr<Insert> next)
    {
        auto held = std::make_shared<std::unique_ptr<Insert>> (std::move (next));
        auto flip = [p = &e, ch = &c, i, held] { p->swapSmooth (*ch, i, held); };
        flip();
        push (flip, flip);
    }

private:
    std::shared_ptr<std::vector<Step>> group;

    bool step (std::vector<Step>& from, std::vector<Step>& to, bool back)
    {
        if (from.empty()) return false;
        auto s = std::move (from.back());
        from.pop_back();
        (back ? s.undo : s.redo)();
        to.push_back (std::move (s));
        dirty = true;
        return true;
    }
};

// puts an audio file on a channel as a new region at `at` seconds (one undo step);
// returns its length in seconds, or -1 after telling the person it could not be read
inline double importClip (Engine& e, Doc& d, Channel& c, const juce::File& file, double at)
{
    auto src = e.readSource (file);
    if (src == nullptr)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Açılamadı"), file.getFileName());
        return -1.0;
    }

    auto clip = e.makeClip (src, at);
    auto list = e.getClips (c);
    list.push_back (clip);

    Doc::Lists lists;
    lists.emplace_back (&c, std::move (list));
    d.setClipLists (e, std::move (lists));
    return clip.length;
}
