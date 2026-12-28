// SPDX-License-Identifier: AGPL-3.0-only
#include "NotebookView.h"

#include "Theme.h"

namespace aurora::desktop
{
namespace
{
    juce::String zh (const char* text) { return juce::String::fromUTF8 (text); }
}

struct NotebookView::Row final : juce::Component
{
    explicit Row (NotebookView& o) : owner (o)
    {
        words.setMultiLine (true);
        words.setReadOnly (true);
        words.setCaretVisible (false);
        words.setFont (juce::FontOptions (14.0f));
        words.setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
        words.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
        words.setColour (juce::TextEditor::textColourId, theme::text);
        source.setButtonText (zh ("打开出处"));
        source.onClick = [this] { juce::URL (address).launchInDefaultBrowser(); };
        remove.setButtonText (zh ("删除"));
        // Deleting the row while its own button is busy would pull the button away.
        remove.onClick = [this] { juce::MessageManager::callAsync ([view = juce::Component::SafePointer<NotebookView> (&owner), note = id]
        {
            if (view == nullptr) return;
            if (view->actions.remove) view->actions.remove (note);
            view->refresh();
        }); };
        for (auto* c : { static_cast<juce::Component*> (&words), static_cast<juce::Component*> (&source), static_cast<juce::Component*> (&remove) })
            addAndMakeVisible (c);
    }
    void show (const notebook::Note& n)
    {
        if (id == n.id) return;
        id = n.id;
        address = juce::String::fromUTF8 (n.sources.front().url.c_str());
        const auto site = juce::URL (address).getDomain();
        words.setText (juce::String::fromUTF8 (n.asked.c_str()) + "\n" + juce::String::fromUTF8 (n.text.c_str()) + "\n"
                       + juce::String::fromUTF8 (n.date.c_str()) + zh (" · ") + juce::String::fromUTF8 (n.by.c_str()) + zh (" · ") + site, false);
        words.moveCaretToTop (false);
    }
    void paint (juce::Graphics& g) override
    {
        g.setColour (theme::button.withAlpha (0.5f));
        g.fillRoundedRectangle (getLocalBounds().reduced (2, 3).toFloat(), 6.0f);
    }
    void resized() override
    {
        auto area = getLocalBounds().reduced (10, 8);
        auto buttons = area.removeFromRight (92);
        source.setBounds (buttons.removeFromTop (32));
        buttons.removeFromTop (6);
        remove.setBounds (buttons.removeFromTop (32));
        area.removeFromRight (8);
        words.setBounds (area);
    }
    NotebookView& owner;
    juce::TextEditor words;
    juce::TextButton source, remove;
    juce::String address;
    int id = 0;
};

NotebookView::NotebookView (const notebook::Notebook& b, bool isOn, Actions a) : book (b), actions (std::move (a))
{
    on.setButtonText (zh ("查到有用的就记下来，回答前先翻一翻"));
    on.setToggleState (isOn, juce::dontSendNotification);
    on.onClick = [this] { if (actions.setOn) actions.setOn (on.getToggleState()); };
    clearAll.onClick = [this]
    {
        if (std::exchange (sure, ! sure) && actions.clear)
            actions.clear();
        refresh();
    };
    empty.setText (zh ("还没有笔记。\n上网查到以后还用得到的东西，会记在这里，附上日期和出处。\n只存在这台电脑，不会改动大脑。"), juce::dontSendNotification);
    empty.setJustificationType (juce::Justification::centred);
    empty.setColour (juce::Label::textColourId, theme::dimText);
    list.setModel (this);
    list.setRowHeight (112);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    for (auto* c : { static_cast<juce::Component*> (&on), static_cast<juce::Component*> (&clearAll), static_cast<juce::Component*> (&list), static_cast<juce::Component*> (&empty) })
        addAndMakeVisible (c);
    setSize (640, 520);
    refresh();
}

void NotebookView::show (const notebook::Notebook& book, bool isOn, Actions actions, juce::Component* centreAround)
{
    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = zh ("学习笔记本");
    options.dialogBackgroundColour = theme::panel;
    options.content.setOwned (new NotebookView (book, isOn, std::move (actions)));
    options.componentToCentreAround = centreAround;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.launchAsync();
}

void NotebookView::refresh()
{
    const auto n = book.all().size();
    clearAll.setVisible (n > 0);
    clearAll.setButtonText (zh (sure ? "真的全部删掉？" : "全部删除"));
    empty.setVisible (n == 0);
    list.updateContent();
    list.repaint();
}

int NotebookView::getNumRows() { return (int) book.all().size(); }

juce::Component* NotebookView::refreshComponentForRow (int row, bool, juce::Component* existing)
{
    const auto& all = book.all();
    if (row < 0 || row >= (int) all.size())
    {
        delete existing;
        return nullptr;
    }
    auto* r = existing != nullptr ? static_cast<Row*> (existing) : new Row (*this);
    r->show (all[all.size() - 1 - (std::size_t) row]);   // the newest on top
    return r;
}

void NotebookView::resized()
{
    auto area = getLocalBounds().reduced (14);
    auto top = area.removeFromTop (34);
    clearAll.setBounds (top.removeFromRight (140));
    on.setBounds (top);
    area.removeFromTop (8);
    list.setBounds (area);
    empty.setBounds (area);
}
} // namespace aurora::desktop
