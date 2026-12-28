#include "pidgin-poll.h"
#include "buildopt.h"

static PollActionHandler g_actionHandler = nullptr;

void setPollActionHandler(PollActionHandler handler)
{
    g_actionHandler = handler;
}

#ifndef NoPidgin

#include "client-utils.h"
#include "config.h"
#include "pidgin-ui.h"
#include "translate.h"
#include <gdk/gdkkeysyms.h>
#include <gtk/gtk.h>
#include <algorithm>
#include <map>
#include <utility>

#define FRONT_END_FUNCTION(name) static decltype(&name) p_##name
#define LOOK_UP(name) (p_##name = reinterpret_cast<decltype(&name)>(findFrontEndSymbol(#name)))

FRONT_END_FUNCTION(gtk_vbox_new);
FRONT_END_FUNCTION(gtk_hbox_new);
FRONT_END_FUNCTION(gtk_box_pack_start);
FRONT_END_FUNCTION(gtk_radio_button_new_with_label);
FRONT_END_FUNCTION(gtk_radio_button_new_with_label_from_widget);
FRONT_END_FUNCTION(gtk_check_button_new_with_label);
FRONT_END_FUNCTION(gtk_toggle_button_get_active);
FRONT_END_FUNCTION(gtk_toggle_button_set_active);
FRONT_END_FUNCTION(gtk_progress_bar_new);
FRONT_END_FUNCTION(gtk_progress_bar_set_fraction);
FRONT_END_FUNCTION(gtk_progress_bar_set_text);
FRONT_END_FUNCTION(gtk_label_new);
FRONT_END_FUNCTION(gtk_button_new_with_label);
FRONT_END_FUNCTION(gtk_button_set_relief);
FRONT_END_FUNCTION(gtk_button_set_label);
FRONT_END_FUNCTION(gtk_entry_new);
FRONT_END_FUNCTION(gtk_entry_get_text);
FRONT_END_FUNCTION(gtk_entry_set_text);
FRONT_END_FUNCTION(gtk_widget_set_sensitive);
FRONT_END_FUNCTION(gtk_widget_set_size_request);
FRONT_END_FUNCTION(gtk_widget_set_tooltip_text);
FRONT_END_FUNCTION(gtk_widget_set_no_show_all);
FRONT_END_FUNCTION(g_signal_connect_data);
FRONT_END_FUNCTION(g_object_set_data_full);

static bool g_found = false;

void pidginPollLoad()
{
    if (!pidginUiFound() || g_found)
        return;
    // Whether the tab takes widgets is known only once Pidgin's part is hooked up, later
    g_found = LOOK_UP(gtk_vbox_new) && LOOK_UP(gtk_hbox_new) &&
              LOOK_UP(gtk_box_pack_start) && LOOK_UP(gtk_radio_button_new_with_label) &&
              LOOK_UP(gtk_radio_button_new_with_label_from_widget) && LOOK_UP(gtk_check_button_new_with_label) &&
              LOOK_UP(gtk_toggle_button_get_active) && LOOK_UP(gtk_toggle_button_set_active) &&
              LOOK_UP(gtk_progress_bar_new) && LOOK_UP(gtk_progress_bar_set_fraction) &&
              LOOK_UP(gtk_progress_bar_set_text) && LOOK_UP(gtk_label_new) && LOOK_UP(gtk_button_new_with_label) &&
              LOOK_UP(gtk_button_set_relief) && LOOK_UP(gtk_button_set_label) && LOOK_UP(gtk_entry_new) &&
              LOOK_UP(gtk_entry_get_text) && LOOK_UP(gtk_entry_set_text) && LOOK_UP(gtk_widget_set_sensitive) &&
              LOOK_UP(gtk_widget_set_size_request) && LOOK_UP(gtk_widget_set_tooltip_text) &&
              LOOK_UP(gtk_widget_set_no_show_all) && LOOK_UP(g_signal_connect_data) &&
              LOOK_UP(g_object_set_data_full);
    if (!g_found)
        purple_debug_warning(config::pluginId, "Cannot show polls' answers: some of GTK is not found\n");
}

bool canShowPolls()
{
    return g_found && canShowMessageWidgets();
}

namespace {

// Kept with the poll's widgets, and let go of with them
struct PollWidgets {
    PurpleConversation      *conv;
    MessageId                messageId;
    std::vector<GtkWidget *> checks;  // a check box's for each answer, for a vote for several
    std::vector<int>         indices; // of their answers
    std::vector<std::string> ids;     // and the answers' own, which stay as answers come and go
    std::vector<bool>        chosen;  // whether each is in the vote given
    bool                     voted = false; // for any of them
    GtkWidget               *vote  = nullptr;
    GtkWidget               *entry = nullptr;
    GtkWidget               *box   = nullptr; // that all of them are in
    std::vector<std::string> texts;     // of the answers, as shown
    // An answer added, and the answers there were then, until the poll comes back with it
    std::string              submitted;
    std::vector<std::string> textsThen;
    // The radio button of the vote given, or the hidden one if none is
    GtkWidget               *choice   = nullptr;
    bool                     restored = false; // to it, just now
    bool                     deleted  = false; // its message
};

// Which answer a widget is for
struct OptionWidget {
    PollWidgets *poll;
    int          index;
    std::string  id;
};

} // namespace

static bool act(PollWidgets *poll, PollAction action, const std::vector<int> &indices = {},
                const std::string &text = std::string())
{
    return g_actionHandler &&
           g_actionHandler(poll->conv, poll->messageId, action, indices, text);
}

static void radioToggled(GtkToggleButton *button, gpointer data)
{
    OptionWidget *option = static_cast<OptionWidget *>(data);
    PollWidgets  *poll   = option->poll;
    if (!p_gtk_toggle_button_get_active(button) || poll->restored || act(poll, PollAction::Vote, {option->index}))
        return;
    // Not voted: left chosen, it would look so, and could not be clicked again
    poll->restored = true;
    p_gtk_toggle_button_set_active(reinterpret_cast<GtkToggleButton *>(poll->choice), TRUE);
    poll->restored = false;
}

static bool isTicked(PollWidgets *poll, size_t i)
{
    return p_gtk_toggle_button_get_active(reinterpret_cast<GtkToggleButton *>(poll->checks[i]));
}

// Telegram takes a vote as a whole: the one button makes it what the boxes show, the label
// saying what that is
static void voteClicked(GtkWidget *, gpointer data)
{
    PollWidgets     *poll = static_cast<PollWidgets *>(data);
    std::vector<int> indices;
    for (size_t i = 0; i < poll->checks.size(); i++)
        if (isTicked(poll, i))
            indices.push_back(poll->indices[i]);
    if (!indices.empty())
        act(poll, PollAction::Vote, indices);
    else if (poll->voted)
        act(poll, PollAction::Retract);
}

static void updateVoteButton(PollWidgets *poll)
{
    if (!poll->vote)
        return;
    bool anyTicked = false;
    bool changed   = false;
    for (size_t i = 0; i < poll->checks.size(); i++) {
        bool ticked = isTicked(poll, i);
        anyTicked   = anyTicked || ticked;
        changed     = changed || (ticked != poll->chosen[i]);
    }
    const char *label;
    if (!poll->voted)
        // TRANSLATOR: Poll in a conversation, button voting for the answers ticked
        label = _("Vote");
    else if (anyTicked || !changed)
        // TRANSLATOR: Poll in a conversation, button making one's vote the answers ticked now
        label = _("Change vote");
    else
        label = _("Retract vote");
    p_gtk_button_set_label(reinterpret_cast<GtkButton *>(poll->vote), label);
    p_gtk_widget_set_sensitive(poll->vote, changed && (anyTicked || poll->voted));
}

static void checkToggled(GtkToggleButton *, gpointer data)
{
    updateVoteButton(static_cast<PollWidgets *>(data));
}

static void retractClicked(GtkWidget *, gpointer data)
{
    act(static_cast<PollWidgets *>(data), PollAction::Retract);
}

static void stopClicked(GtkWidget *, gpointer data)
{
    act(static_cast<PollWidgets *>(data), PollAction::Stop);
}

static void addClicked(GtkWidget *, gpointer data)
{
    PollWidgets *poll = static_cast<PollWidgets *>(data);
    std::string  text = p_gtk_entry_get_text(reinterpret_cast<GtkEntry *>(poll->entry));
    if (text.find_first_not_of(" \t") == std::string::npos)
        return;
    // Left in its field until the poll comes back with it, so that one refused need not be typed again
    poll->submitted = text;
    poll->textsThen = poll->texts;
    act(poll, PollAction::AddOption, {}, text);
}

static void deleteClicked(GtkWidget *, gpointer data)
{
    OptionWidget *option = static_cast<OptionWidget *>(data);
    act(option->poll, PollAction::DeleteOption, {option->index}, option->id);
}

static void deleteOptionWidget(gpointer data, GClosure *)
{
    delete static_cast<OptionWidget *>(data);
}

// Each tab's polls as shown, for what is being chosen or typed in one to outlive its being shown anew
static std::map<std::pair<PurpleConversation *, int64_t>, PollWidgets *> g_shownPolls;

static void deletePollWidgets(gpointer data)
{
    PollWidgets *poll = static_cast<PollWidgets *>(data);
    auto         it   = g_shownPolls.find({poll->conv, poll->messageId.value()});
    if ((it != g_shownPolls.end()) && (it->second == poll))
        g_shownPolls.erase(it);
    delete poll;
}

void renamePollWidgets(PurpleConversation *conv, MessageId oldId, MessageId newId)
{
    // Only the tab's own: a message being sent in another chat may have the same id
    auto it = g_shownPolls.find({conv, oldId.value()});
    if (it == g_shownPolls.end())
        return;
    PollWidgets *poll = it->second;
    g_shownPolls.erase(it);
    poll->messageId = newId;
    g_shownPolls[{conv, newId.value()}] = poll;
}

// An answer by its own id, or by where it is if it has none, as one not yet given its id
static std::string getInputKey(const PollWidgets *poll, size_t i)
{
    return poll->ids[i].empty() ? ("#" + std::to_string(i)) : poll->ids[i];
}

// What was ticked and not yet voted, and the answer being typed, kept in the poll shown anew
struct PendingInput {
    std::map<std::string, bool> ticked;
    std::string                 entry;
    std::string                 submitted;
    std::vector<std::string>    textsThen;
};

static PendingInput getPendingInput(PurpleConversation *conv, MessageId messageId)
{
    PendingInput pending;
    auto         it = g_shownPolls.find({conv, messageId.value()});
    if (it == g_shownPolls.end())
        return pending;
    PollWidgets *old = it->second;
    for (size_t i = 0; i < old->checks.size(); i++)
        if (isTicked(old, i) != old->chosen[i])
            pending.ticked[getInputKey(old, i)] = isTicked(old, i);
    if (old->entry)
        pending.entry = p_gtk_entry_get_text(reinterpret_cast<GtkEntry *>(old->entry));
    pending.submitted = old->submitted;
    pending.textsThen = old->textsThen;
    return pending;
}

static void restorePendingInput(PollWidgets *poll, const PendingInput &pending, const ShownPoll &shown)
{
    // Ticked as the user left it, whatever the vote is now
    for (size_t i = 0; i < poll->checks.size(); i++) {
        auto it = pending.ticked.find(getInputKey(poll, i));
        if (it != pending.ticked.end())
            p_gtk_toggle_button_set_active(reinterpret_cast<GtkToggleButton *>(poll->checks[i]), it->second);
    }
    // The answer added, still in its field, is in the poll now, as it was not before: gone from the field.
    // Text that happens to be an answer's already is left be.
    bool added = !pending.submitted.empty() && (pending.entry == pending.submitted) &&
                 std::any_of(shown.options.begin(), shown.options.end(),
                             [&pending](const ShownPollOption &option) { return option.text == pending.submitted; }) &&
                 (std::find(pending.textsThen.begin(), pending.textsThen.end(), pending.submitted) ==
                  pending.textsThen.end());
    if (poll->entry && !pending.entry.empty() && !added)
        p_gtk_entry_set_text(reinterpret_cast<GtkEntry *>(poll->entry), pending.entry.c_str());
    // Still waited for, as the poll is drawn again before Telegram answers
    if (!added) {
        poll->submitted = pending.submitted;
        poll->textsThen = pending.textsThen;
    }
    updateVoteButton(poll);
}

static void connect(GtkWidget *widget, const char *signal, GCallback callback, gpointer data,
                    GClosureNotify destroy = nullptr)
{
    p_g_signal_connect_data(widget, signal, callback, data, destroy, GConnectFlags(0));
}

// A key typed into a field in the tab is the field's alone. Pidgin's tab, the field's parent, takes
// a key it gets for a word to be typed into the input field below, and moves the focus there: the
// release of a key the field typed went on to it, so that only the first letter reached the field.
static gboolean keepKeyInField(GtkWidget *, GdkEventKey *event, gpointer)
{
    // Tab and Shift+Tab, which the field does not take, still move the focus on
    return !((event->type == GDK_KEY_PRESS) && ((event->keyval == GDK_KEY_Tab) || (event->keyval == GDK_KEY_ISO_Left_Tab) ||
                                                (event->keyval == GDK_KEY_KP_Tab)));
}

static void pack(GtkWidget *box, GtkWidget *widget, bool expand = false)
{
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), widget, expand, expand, 0);
}

static GtkWidget *makeButton(const char *label, GCallback clicked, PollWidgets *poll)
{
    GtkWidget *button = p_gtk_button_new_with_label(label);
    connect(button, "clicked", clicked, poll);
    return button;
}

// An answer's line: what it is chosen by, its votes, whether it is correct, its removal
static GtkWidget *makeOptionRow(const ShownPollOption &option, const ShownPoll &shown, PollWidgets *poll,
                                GtkWidget *&group)
{
    GtkWidget *row = p_gtk_hbox_new(FALSE, 6);
    GtkWidget *choice;
    if (shown.multipleAnswers) {
        choice = p_gtk_check_button_new_with_label(option.text.c_str());
        p_gtk_toggle_button_set_active(reinterpret_cast<GtkToggleButton *>(choice), option.chosen);
        if (shown.canVote) {
            poll->checks.push_back(choice);
            poll->indices.push_back(option.index);
            poll->ids.push_back(option.id);
            poll->chosen.push_back(option.chosen);
            poll->voted = poll->voted || option.chosen;
            connect(choice, "toggled", G_CALLBACK(checkToggled), poll);
        }
    } else {
        // The first of the group, hidden, holds the choice while none is made
        if (!group) {
            group = p_gtk_radio_button_new_with_label(nullptr, "");
            p_gtk_widget_set_no_show_all(group, TRUE);
            p_gtk_toggle_button_set_active(reinterpret_cast<GtkToggleButton *>(group), TRUE);
            pack(row, group);
            poll->choice = group;
        }
        choice = p_gtk_radio_button_new_with_label_from_widget(reinterpret_cast<GtkRadioButton *>(group),
                                                               option.text.c_str());
        p_gtk_toggle_button_set_active(reinterpret_cast<GtkToggleButton *>(choice), option.chosen);
        if (option.chosen)
            poll->choice = choice;
        // Voted by choosing, as it is chosen, not as it was set chosen just now
        if (shown.canVote)
            connect(choice, "toggled", G_CALLBACK(radioToggled), new OptionWidget{poll, option.index, option.id},
                    deleteOptionWidget);
    }
    p_gtk_widget_set_sensitive(choice, shown.canVote);
    pack(row, choice);
    if (option.votes >= 0) {
        GtkWidget *bar = p_gtk_progress_bar_new();
        p_gtk_progress_bar_set_fraction(reinterpret_cast<GtkProgressBar *>(bar), option.percent / 100.0);
        std::string text = std::to_string(option.votes) + " · " + std::to_string(option.percent) + "%";
        p_gtk_progress_bar_set_text(reinterpret_cast<GtkProgressBar *>(bar), text.c_str());
        p_gtk_widget_set_size_request(bar, 160, -1);
        pack(row, bar);
    }
    if (option.correct) {
        GtkWidget *mark = p_gtk_label_new("\xe2\x9c\x93");
        // TRANSLATOR: Poll in a conversation, tooltip of the mark after a quiz's correct answer
        p_gtk_widget_set_tooltip_text(mark, _("The correct answer"));
        pack(row, mark);
    }
    if (option.canDelete) {
        GtkWidget *remove = p_gtk_button_new_with_label("\xe2\x9c\x95");
        p_gtk_button_set_relief(reinterpret_cast<GtkButton *>(remove), GTK_RELIEF_NONE);
        // TRANSLATOR: Poll in a conversation, tooltip of the button removing an answer from it
        p_gtk_widget_set_tooltip_text(remove, _("Remove this answer"));
        connect(remove, "clicked", G_CALLBACK(deleteClicked), new OptionWidget{poll, option.index, option.id},
                deleteOptionWidget);
        pack(row, remove);
    }
    return row;
}

bool showPoll(PurpleConversation *conv, MessageId messageId, const ShownPoll &shown)
{
    if (!canShowPolls())
        return false;
    PendingInput pending = getPendingInput(conv, messageId);
    // All in one box, at one place in the tab, which keeps what the poll's widgets share
    GtkWidget   *box  = p_gtk_vbox_new(FALSE, 2);
    PollWidgets *poll = new PollWidgets{conv, messageId, {}, {}, {}, {}, false, nullptr, nullptr, box};
    for (const ShownPollOption &option: shown.options)
        poll->texts.push_back(option.text);
    p_g_object_set_data_full(reinterpret_cast<GObject *>(box), "tdlib-purple-poll", poll, deletePollWidgets);
    GtkWidget *group = nullptr;
    for (const ShownPollOption &option: shown.options)
        pack(box, makeOptionRow(option, shown, poll, group));

    GtkWidget *row = p_gtk_hbox_new(FALSE, 6);
    if (shown.canVote && shown.multipleAnswers) {
        poll->vote = p_gtk_button_new_with_label("");
        connect(poll->vote, "clicked", G_CALLBACK(voteClicked), poll);
        updateVoteButton(poll);
        pack(row, poll->vote);
    } else if (shown.canRetract)
        // TRANSLATOR: Poll in a conversation, button taking one's vote back
        pack(row, makeButton(_("Retract vote"), G_CALLBACK(retractClicked), poll));
    if (shown.canStop)
        // TRANSLATOR: Poll in a conversation, button closing the poll, for its author
        pack(row, makeButton(_("Stop poll"), G_CALLBACK(stopClicked), poll));
    if (!shown.status.empty())
        pack(row, p_gtk_label_new(shown.status.c_str()));
    pack(box, row);

    if (shown.canAddOption) {
        row         = p_gtk_hbox_new(FALSE, 6);
        poll->entry = p_gtk_entry_new();
        p_gtk_widget_set_size_request(poll->entry, 250, -1);
        pack(row, poll->entry);
        // TRANSLATOR: Poll in a conversation, button adding the answer typed before it
        GtkWidget *add = makeButton(_("Add an answer"), G_CALLBACK(addClicked), poll);
        connect(poll->entry, "activate", G_CALLBACK(addClicked), poll);
        // After the field's own handling, so that it still types, moves and deletes
        for (const char *signal: {"key-press-event", "key-release-event"})
            p_g_signal_connect_data(poll->entry, signal, G_CALLBACK(keepKeyInField), nullptr, nullptr,
                                    G_CONNECT_AFTER);
        pack(row, add);
        pack(box, row);
    }
    restorePendingInput(poll, pending, shown);
    g_shownPolls[{conv, messageId.value()}] = poll;
    return showMessageWidgets(conv, messageId, {box});
}

void disablePoll(PurpleConversation *conv, MessageId messageId)
{
    auto it = g_shownPolls.find({conv, messageId.value()});
    if (it == g_shownPolls.end())
        return;
    p_gtk_widget_set_sensitive(it->second->box, FALSE);
    it->second->deleted = true;
}

std::vector<MessageId> getPollsInTab(PurpleConversation *conv)
{
    std::vector<MessageId> result;
    for (const auto &shown: g_shownPolls)
        if ((shown.first.first == conv) && !shown.second->deleted)
            result.push_back(shown.second->messageId);
    return result;
}

#else

void pidginPollLoad()
{
}

void renamePollWidgets(PurpleConversation *, MessageId, MessageId)
{
}

bool canShowPolls()
{
    return false;
}

bool showPoll(PurpleConversation *, MessageId, const ShownPoll &)
{
    return false;
}

void disablePoll(PurpleConversation *, MessageId)
{
}

std::vector<MessageId> getPollsInTab(PurpleConversation *)
{
    return {};
}

#endif
