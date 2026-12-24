#include "pidgin-poll-window.h"
#include "buildopt.h"

#ifndef NoPidgin

#include "client-utils.h"
#include "config.h"
#include "pidgin-ui.h"
#include "translate.h"
#include <gtk/gtk.h>
#include <purple.h>
#include <set>
#include <vector>

#define FRONT_END_FUNCTION(name) static decltype(&name) p_##name
#define LOOK_UP(name) (p_##name = reinterpret_cast<decltype(&name)>(findFrontEndSymbol(#name)))

FRONT_END_FUNCTION(gtk_dialog_new_with_buttons);
FRONT_END_FUNCTION(gtk_dialog_get_content_area);
FRONT_END_FUNCTION(gtk_dialog_set_default_response);
FRONT_END_FUNCTION(gtk_window_set_default_size);
FRONT_END_FUNCTION(gtk_label_new);
FRONT_END_FUNCTION(gtk_label_new_with_mnemonic);
FRONT_END_FUNCTION(gtk_label_set_mnemonic_widget);
FRONT_END_FUNCTION(gtk_label_set_markup);
FRONT_END_FUNCTION(gtk_label_set_line_wrap);
FRONT_END_FUNCTION(gtk_misc_set_alignment);
FRONT_END_FUNCTION(gtk_entry_new);
FRONT_END_FUNCTION(gtk_entry_get_text);
FRONT_END_FUNCTION(gtk_text_view_new);
FRONT_END_FUNCTION(gtk_text_view_get_buffer);
FRONT_END_FUNCTION(gtk_text_view_set_wrap_mode);
FRONT_END_FUNCTION(gtk_text_buffer_get_bounds);
FRONT_END_FUNCTION(gtk_text_buffer_get_text);
FRONT_END_FUNCTION(gtk_check_button_new);
FRONT_END_FUNCTION(gtk_check_button_new_with_mnemonic);
FRONT_END_FUNCTION(gtk_toggle_button_get_active);
FRONT_END_FUNCTION(gtk_toggle_button_set_active);
FRONT_END_FUNCTION(gtk_radio_button_new_with_mnemonic);
FRONT_END_FUNCTION(gtk_radio_button_new_with_mnemonic_from_widget);
FRONT_END_FUNCTION(gtk_spin_button_new_with_range);
FRONT_END_FUNCTION(gtk_spin_button_get_value_as_int);
FRONT_END_FUNCTION(gtk_button_new_with_mnemonic);
FRONT_END_FUNCTION(gtk_button_new_from_stock);
FRONT_END_FUNCTION(gtk_vbox_new);
FRONT_END_FUNCTION(gtk_hbox_new);
FRONT_END_FUNCTION(gtk_box_pack_start);
FRONT_END_FUNCTION(gtk_scrolled_window_new);
FRONT_END_FUNCTION(gtk_scrolled_window_set_policy);
FRONT_END_FUNCTION(gtk_scrolled_window_set_shadow_type);
FRONT_END_FUNCTION(gtk_scrolled_window_add_with_viewport);
FRONT_END_FUNCTION(gtk_container_add);
FRONT_END_FUNCTION(gtk_container_set_border_width);
FRONT_END_FUNCTION(gtk_widget_set_sensitive);
FRONT_END_FUNCTION(gtk_widget_set_size_request);
FRONT_END_FUNCTION(gtk_widget_set_tooltip_text);
FRONT_END_FUNCTION(gtk_widget_show_all);
FRONT_END_FUNCTION(gtk_widget_show);
FRONT_END_FUNCTION(gtk_widget_hide);
FRONT_END_FUNCTION(gtk_widget_destroy);
FRONT_END_FUNCTION(gtk_widget_grab_focus);
FRONT_END_FUNCTION(g_signal_connect_data);
FRONT_END_FUNCTION(g_object_set_data_full);

static bool g_found = false;
// Not parented to any window, so they outlive any conversation, though not the plugin
static std::set<GtkWidget *> g_openWindows;

void pidginPollWindowLoad()
{
    if (!pidginUiFound() || g_found)
        return;
    g_found = LOOK_UP(gtk_dialog_new_with_buttons) && LOOK_UP(gtk_dialog_get_content_area) &&
              LOOK_UP(gtk_dialog_set_default_response) && LOOK_UP(gtk_window_set_default_size) &&
              LOOK_UP(gtk_label_new) && LOOK_UP(gtk_label_new_with_mnemonic) &&
              LOOK_UP(gtk_label_set_mnemonic_widget) && LOOK_UP(gtk_label_set_markup) &&
              LOOK_UP(gtk_label_set_line_wrap) && LOOK_UP(gtk_misc_set_alignment) && LOOK_UP(gtk_entry_new) &&
              LOOK_UP(gtk_entry_get_text) && LOOK_UP(gtk_text_view_new) && LOOK_UP(gtk_text_view_get_buffer) &&
              LOOK_UP(gtk_text_view_set_wrap_mode) && LOOK_UP(gtk_text_buffer_get_bounds) &&
              LOOK_UP(gtk_text_buffer_get_text) && LOOK_UP(gtk_check_button_new) &&
              LOOK_UP(gtk_check_button_new_with_mnemonic) && LOOK_UP(gtk_toggle_button_get_active) &&
              LOOK_UP(gtk_toggle_button_set_active) && LOOK_UP(gtk_radio_button_new_with_mnemonic) &&
              LOOK_UP(gtk_radio_button_new_with_mnemonic_from_widget) && LOOK_UP(gtk_spin_button_new_with_range) &&
              LOOK_UP(gtk_spin_button_get_value_as_int) && LOOK_UP(gtk_button_new_with_mnemonic) &&
              LOOK_UP(gtk_button_new_from_stock) && LOOK_UP(gtk_vbox_new) && LOOK_UP(gtk_hbox_new) &&
              LOOK_UP(gtk_box_pack_start) && LOOK_UP(gtk_scrolled_window_new) &&
              LOOK_UP(gtk_scrolled_window_set_policy) && LOOK_UP(gtk_scrolled_window_set_shadow_type) &&
              LOOK_UP(gtk_scrolled_window_add_with_viewport) && LOOK_UP(gtk_container_add) &&
              LOOK_UP(gtk_container_set_border_width) && LOOK_UP(gtk_widget_set_sensitive) &&
              LOOK_UP(gtk_widget_set_size_request) && LOOK_UP(gtk_widget_set_tooltip_text) &&
              LOOK_UP(gtk_widget_show_all) && LOOK_UP(gtk_widget_show) && LOOK_UP(gtk_widget_hide) &&
              LOOK_UP(gtk_widget_destroy) && LOOK_UP(gtk_widget_grab_focus) && LOOK_UP(g_signal_connect_data) &&
              LOOK_UP(g_object_set_data_full);
    if (!g_found)
        purple_debug_warning(config::pluginId, "Cannot make polls: some of GTK is not found\n");
}

bool canShowPollWindow()
{
    return g_found;
}

namespace {

struct AnswerRow {
    GtkWidget *box;
    GtkWidget *correct; // ticked for a quiz's correct answer
    GtkWidget *entry;
    GtkWidget *remove;
};

struct PollWindow {
    std::function<std::string(const PollDraft &)> send;
    PollLimits             limits;
    GtkWidget             *dialog;
    GtkWidget             *question;
    GtkWidget             *description;
    GtkWidget             *answers;
    std::vector<AnswerRow> rows;
    GtkWidget             *addAnswer;
    GtkWidget             *quiz;
    GtkWidget             *anonymous;
    GtkWidget             *multipleAnswers;
    GtkWidget             *revoting;
    GtkWidget             *addingOptions;
    GtkWidget             *shuffle;
    GtkWidget             *hideResults;
    GtkWidget             *quizBox;
    GtkWidget             *explanation;
    GtkWidget             *channelBox;
    GtkWidget             *membersOnly;
    GtkWidget             *countries;
    GtkWidget             *closeAfter;
    GtkWidget             *closeAt;
    GtkWidget             *days;
    GtkWidget             *hours;
    GtkWidget             *minutes;
    GtkWidget             *closeDate;
    GtkWidget             *error;
};

} // namespace

static bool isTicked(GtkWidget *button)
{
    return p_gtk_toggle_button_get_active(reinterpret_cast<GtkToggleButton *>(button));
}

static std::string getEntryText(GtkWidget *entry)
{
    return p_gtk_entry_get_text(reinterpret_cast<GtkEntry *>(entry));
}

static void showIf(GtkWidget *widget, bool shown)
{
    if (shown)
        p_gtk_widget_show(widget);
    else
        p_gtk_widget_hide(widget);
}

static void connect(GtkWidget *widget, const char *signal, GCallback callback, PollWindow *window)
{
    p_g_signal_connect_data(widget, signal, callback, window, nullptr, GConnectFlags(0));
}

// What may be chosen follows what is chosen: a quiz has correct answers to mark, and an anonymous
// poll, a quiz or a channel's takes no answers from voters
static void updatePollWindow(PollWindow *window)
{
    bool quiz = isTicked(window->quiz);
    for (const AnswerRow &row: window->rows) {
        showIf(row.correct, quiz);
        p_gtk_widget_set_sensitive(row.remove, window->rows.size() > 1);
    }
    showIf(window->quizBox, quiz);
    showIf(window->channelBox, window->limits.channel);
    bool adding = !quiz && !isTicked(window->anonymous) && !window->limits.channel;
    if (!adding)
        p_gtk_toggle_button_set_active(reinterpret_cast<GtkToggleButton *>(window->addingOptions), FALSE);
    p_gtk_widget_set_sensitive(window->addingOptions, adding);
    p_gtk_widget_set_sensitive(window->addAnswer,
                               !window->limits.maxOptions || (window->rows.size() < window->limits.maxOptions));
    bool after = isTicked(window->closeAfter);
    for (GtkWidget *spin: {window->days, window->hours, window->minutes})
        p_gtk_widget_set_sensitive(spin, after);
    p_gtk_widget_set_sensitive(window->closeDate, isTicked(window->closeAt));
}

static void pollWindowChanged(GtkWidget *, gpointer data)
{
    updatePollWindow(static_cast<PollWindow *>(data));
}

static void addAnswerRow(PollWindow *window);

// Enter in an answer goes on to the next, a new one after the last
static void answerActivated(GtkWidget *entry, gpointer data)
{
    PollWindow *window = static_cast<PollWindow *>(data);
    for (size_t i = 0; i < window->rows.size(); i++)
        if (window->rows[i].entry == entry) {
            if (i + 1 < window->rows.size())
                p_gtk_widget_grab_focus(window->rows[i + 1].entry);
            else if (!window->limits.maxOptions || (window->rows.size() < window->limits.maxOptions))
                addAnswerRow(window);
            return;
        }
}

static void removeAnswerClicked(GtkWidget *button, gpointer data)
{
    PollWindow *window = static_cast<PollWindow *>(data);
    for (auto row = window->rows.begin(); row != window->rows.end(); ++row)
        if (row->remove == button) {
            GtkWidget *box = row->box;
            window->rows.erase(row);
            p_gtk_widget_destroy(box);
            break;
        }
    updatePollWindow(window);
}

static void addAnswerRow(PollWindow *window)
{
    AnswerRow row;
    row.box     = p_gtk_hbox_new(FALSE, 4);
    row.correct = p_gtk_check_button_new();
    // TRANSLATOR: Poll window, tooltip of the check box before each answer of a quiz
    p_gtk_widget_set_tooltip_text(row.correct, _("The correct answer"));
    row.entry  = p_gtk_entry_new();
    row.remove = p_gtk_button_new_from_stock(GTK_STOCK_REMOVE);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(row.box), row.correct, FALSE, FALSE, 0);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(row.box), row.entry, TRUE, TRUE, 0);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(row.box), row.remove, FALSE, FALSE, 0);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(window->answers), row.box, FALSE, FALSE, 0);
    connect(row.entry, "activate", G_CALLBACK(answerActivated), window);
    connect(row.remove, "clicked", G_CALLBACK(removeAnswerClicked), window);
    window->rows.push_back(row);
    p_gtk_widget_show_all(row.box);
    updatePollWindow(window);
    p_gtk_widget_grab_focus(row.entry);
}

static void addAnswerClicked(GtkWidget *, gpointer data)
{
    addAnswerRow(static_cast<PollWindow *>(data));
}

static void questionActivated(GtkWidget *, gpointer data)
{
    PollWindow *window = static_cast<PollWindow *>(data);
    if (!window->rows.empty())
        p_gtk_widget_grab_focus(window->rows.front().entry);
}

static GtkWidget *addLabelled(GtkWidget *box, const char *mnemonic, GtkWidget *widget)
{
    GtkWidget *label = p_gtk_label_new_with_mnemonic(mnemonic);
    p_gtk_misc_set_alignment(reinterpret_cast<GtkMisc *>(label), 0, 0.5);
    p_gtk_label_set_mnemonic_widget(reinterpret_cast<GtkLabel *>(label), widget);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), label, FALSE, FALSE, 0);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), widget, FALSE, FALSE, 0);
    return widget;
}

static GtkWidget *addCheckBox(GtkWidget *box, const char *mnemonic, bool ticked, PollWindow *window)
{
    GtkWidget *check = p_gtk_check_button_new_with_mnemonic(mnemonic);
    p_gtk_toggle_button_set_active(reinterpret_cast<GtkToggleButton *>(check), ticked);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), check, FALSE, FALSE, 0);
    connect(check, "toggled", G_CALLBACK(pollWindowChanged), window);
    return check;
}

static GtkWidget *addSpin(GtkWidget *box, int max, const char *unit)
{
    GtkWidget *spin = p_gtk_spin_button_new_with_range(0, max, 1);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), spin, FALSE, FALSE, 0);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), p_gtk_label_new(unit), FALSE, FALSE, 0);
    return spin;
}

static int getSpin(GtkWidget *spin)
{
    return p_gtk_spin_button_get_value_as_int(reinterpret_cast<GtkSpinButton *>(spin));
}

static std::string getTextViewText(GtkWidget *view)
{
    GtkTextBuffer *buffer = p_gtk_text_view_get_buffer(reinterpret_cast<GtkTextView *>(view));
    GtkTextIter    start, end;
    p_gtk_text_buffer_get_bounds(buffer, &start, &end);
    gchar      *text   = p_gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
    std::string result = text ? text : "";
    g_free(text);
    return result;
}

// The draft as filled in, or what keeps it from being one
static std::string readPollWindow(const PollWindow &window, PollDraft &draft)
{
    draft.question    = getEntryText(window.question);
    draft.description = getTextViewText(window.description);
    draft.quiz        = isTicked(window.quiz);
    // Answers left empty are no answers, and do not count
    for (const AnswerRow &row: window.rows) {
        std::string text = getEntryText(row.entry);
        if (text.find_first_not_of(" \t") == std::string::npos)
            continue;
        if (draft.quiz && isTicked(row.correct))
            draft.correct.push_back(draft.options.size());
        draft.options.push_back(text);
    }
    draft.anonymous       = isTicked(window.anonymous);
    draft.multipleAnswers = isTicked(window.multipleAnswers);
    draft.revoting        = isTicked(window.revoting);
    draft.addingOptions   = isTicked(window.addingOptions);
    draft.shuffle         = isTicked(window.shuffle);
    draft.hideResults     = isTicked(window.hideResults);
    if (draft.quiz)
        draft.explanation = getEntryText(window.explanation);
    if (window.limits.channel) {
        draft.membersOnly = isTicked(window.membersOnly);
        if (!parseCountryCodes(getEntryText(window.countries), draft.countries))
            // TRANSLATOR: Poll window, error: the countries whose people may vote are not given as codes such as "UA, PL"
            return _("Give the countries by their two-letter codes, as UA, PL.");
    }
    if (isTicked(window.closeAfter)) {
        draft.openPeriod = getSpin(window.days) * 86400 + getSpin(window.hours) * 3600 + getSpin(window.minutes) * 60;
        if (!draft.openPeriod)
            // TRANSLATOR: Poll window, error: "Close after" is chosen, and no time given
            return _("Give how long the poll stays open.");
    }
    if (isTicked(window.closeAt) && !parseCloseDate(getEntryText(window.closeDate), draft.closeDate))
        // TRANSLATOR: Poll window, error: the time to close the poll is not given in the right form. Keep the example's form: year-month-day hours:minutes.
        return _("Give the time to close the poll as 2026-12-31 18:00.");
    return checkPollDraft(draft, window.limits, time(nullptr));
}

static void showPollWindowError(const PollWindow &window, const std::string &error)
{
    gchar *markup = g_markup_printf_escaped("<span foreground=\"red\">%s</span>", error.c_str());
    p_gtk_label_set_markup(reinterpret_cast<GtkLabel *>(window.error), markup);
    g_free(markup);
    p_gtk_widget_show(window.error);
}

static void pollWindowResponse(GtkDialog *dialog, gint response, gpointer data)
{
    PollWindow *window = static_cast<PollWindow *>(data);
    if (response == GTK_RESPONSE_OK) {
        PollDraft   draft;
        std::string error = readPollWindow(*window, draft);
        // Not taken, as by an account gone offline meanwhile: the draft stays, to be sent again
        if (error.empty())
            error = window->send(draft);
        if (!error.empty()) {
            showPollWindowError(*window, error);
            return;
        }
    }
    p_gtk_widget_destroy(reinterpret_cast<GtkWidget *>(dialog));
}

static void deletePollWindow(gpointer data)
{
    PollWindow *window = static_cast<PollWindow *>(data);
    g_openWindows.erase(window->dialog);
    delete window;
}

void pidginPollWindowUnload()
{
    // Each erases itself, as it is destroyed
    while (!g_openWindows.empty())
        p_gtk_widget_destroy(*g_openWindows.begin());
}

bool openPollWindow(const std::string &title, const PollLimits &limits,
                    std::function<std::string(const PollDraft &draft)> send)
{
    if (!g_found)
        return false;
    PollWindow *window = new PollWindow{};
    window->send   = std::move(send);
    window->limits = limits;
    // TRANSLATOR: Poll window, button that sends the poll. The underscore marks the accelerator key.
    window->dialog = p_gtk_dialog_new_with_buttons(title.c_str(), nullptr, GtkDialogFlags(0), GTK_STOCK_CANCEL,
                                                   GTK_RESPONSE_CANCEL, _("_Send"), GTK_RESPONSE_OK, nullptr);
    p_gtk_dialog_set_default_response(reinterpret_cast<GtkDialog *>(window->dialog), GTK_RESPONSE_OK);
    p_gtk_window_set_default_size(reinterpret_cast<GtkWindow *>(window->dialog), 450, 900);
    // Let go with the window
    p_g_object_set_data_full(reinterpret_cast<GObject *>(window->dialog), "tdlib-purple-poll", window,
                             deletePollWindow);
    g_openWindows.insert(window->dialog);

    GtkWidget *content = p_gtk_dialog_get_content_area(reinterpret_cast<GtkDialog *>(window->dialog));
    GtkWidget *box     = p_gtk_vbox_new(FALSE, 6);
    p_gtk_container_set_border_width(reinterpret_cast<GtkContainer *>(box), 8);
    GtkWidget *scrolled = p_gtk_scrolled_window_new(nullptr, nullptr);
    p_gtk_scrolled_window_set_policy(reinterpret_cast<GtkScrolledWindow *>(scrolled), GTK_POLICY_NEVER,
                                     GTK_POLICY_AUTOMATIC);
    p_gtk_scrolled_window_add_with_viewport(reinterpret_cast<GtkScrolledWindow *>(scrolled), box);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(content), scrolled, TRUE, TRUE, 0);

    // TRANSLATOR: Poll window, label of the question's field. The underscore marks the accelerator key.
    window->question = addLabelled(box, _("_Question:"), p_gtk_entry_new());
    connect(window->question, "activate", G_CALLBACK(questionActivated), window);

    window->description = p_gtk_text_view_new();
    p_gtk_text_view_set_wrap_mode(reinterpret_cast<GtkTextView *>(window->description), GTK_WRAP_WORD_CHAR);
    GtkWidget *frame = p_gtk_scrolled_window_new(nullptr, nullptr);
    p_gtk_scrolled_window_set_policy(reinterpret_cast<GtkScrolledWindow *>(frame), GTK_POLICY_NEVER,
                                     GTK_POLICY_AUTOMATIC);
    p_gtk_scrolled_window_set_shadow_type(reinterpret_cast<GtkScrolledWindow *>(frame), GTK_SHADOW_IN);
    p_gtk_container_add(reinterpret_cast<GtkContainer *>(frame), window->description);
    p_gtk_widget_set_size_request(frame, -1, 60);
    // TRANSLATOR: Poll window, label of the description's field. The underscore marks the accelerator key.
    GtkWidget *label = p_gtk_label_new_with_mnemonic(_("_Description, if any:"));
    p_gtk_misc_set_alignment(reinterpret_cast<GtkMisc *>(label), 0, 0.5);
    p_gtk_label_set_mnemonic_widget(reinterpret_cast<GtkLabel *>(label), window->description);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), label, FALSE, FALSE, 0);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), frame, FALSE, FALSE, 0);

    // TRANSLATOR: Poll window, label above the answers to choose from
    label = p_gtk_label_new(_("Answers:"));
    p_gtk_misc_set_alignment(reinterpret_cast<GtkMisc *>(label), 0, 0.5);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), label, FALSE, FALSE, 0);
    window->answers = p_gtk_vbox_new(FALSE, 2);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), window->answers, FALSE, FALSE, 0);
    // TRANSLATOR: Poll window, button. The underscore marks the accelerator key.
    window->addAnswer = p_gtk_button_new_with_mnemonic(_("_Add an answer"));
    GtkWidget *row = p_gtk_hbox_new(FALSE, 4);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(row), window->addAnswer, FALSE, FALSE, 0);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), row, FALSE, FALSE, 0);
    connect(window->addAnswer, "clicked", G_CALLBACK(addAnswerClicked), window);

    row = p_gtk_hbox_new(FALSE, 8);
    // TRANSLATOR: Poll window, radio button: a regular poll, not a quiz. The underscore marks the accelerator key.
    GtkWidget *regular = p_gtk_radio_button_new_with_mnemonic(nullptr, _("_Poll"));
    // TRANSLATOR: Poll window, radio button: a poll with correct answers. The underscore marks the accelerator key.
    window->quiz = p_gtk_radio_button_new_with_mnemonic_from_widget(reinterpret_cast<GtkRadioButton *>(regular),
                                                                    _("Qu_iz"));
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(row), regular, FALSE, FALSE, 0);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(row), window->quiz, FALSE, FALSE, 0);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), row, FALSE, FALSE, 0);
    connect(window->quiz, "toggled", G_CALLBACK(pollWindowChanged), window);

    window->quizBox = p_gtk_vbox_new(FALSE, 2);
    // TRANSLATOR: Poll window, the quiz's explanation, shown to those who answer wrong. The underscore marks the accelerator key.
    window->explanation = addLabelled(window->quizBox, _("_Explanation for a wrong answer, if any:"),
                                      p_gtk_entry_new());
    // TRANSLATOR: Poll window, hint under the quiz's explanation
    label = p_gtk_label_new(_("Tick the correct answers, before them."));
    p_gtk_misc_set_alignment(reinterpret_cast<GtkMisc *>(label), 0, 0.5);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(window->quizBox), label, FALSE, FALSE, 0);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), window->quizBox, FALSE, FALSE, 0);

    // TRANSLATOR: Poll window, check box. The underscore marks the accelerator key.
    window->anonymous = addCheckBox(box, _("A_nonymous voting"), true, window);
    p_gtk_widget_set_sensitive(window->anonymous, !limits.channel);
    // TRANSLATOR: Poll window, check box. The underscore marks the accelerator key.
    window->multipleAnswers = addCheckBox(box, _("Se_veral answers may be chosen"), false, window);
    // TRANSLATOR: Poll window, check box. The underscore marks the accelerator key.
    window->revoting = addCheckBox(box, _("Votes may _be changed"), true, window);
    // TRANSLATOR: Poll window, check box. The underscore marks the accelerator key.
    window->addingOptions = addCheckBox(box, _("Voters may add ans_wers"), false, window);
    // TRANSLATOR: Poll window, check box. The underscore marks the accelerator key.
    window->shuffle = addCheckBox(box, _("Answers in _random order"), false, window);
    // TRANSLATOR: Poll window, check box. The underscore marks the accelerator key.
    window->hideResults = addCheckBox(box, _("Results _hidden until the poll closes"), false, window);

    window->channelBox = p_gtk_vbox_new(FALSE, 2);
    // TRANSLATOR: Poll window, check box, for a channel's poll. The underscore marks the accelerator key.
    window->membersOnly = addCheckBox(window->channelBox, _("Only _members of a day or more may vote"), false,
                                      window);
    // TRANSLATOR: Poll window, field for a channel's poll: ISO country codes, such as "UA, PL". The underscore marks the accelerator key.
    window->countries = addLabelled(window->channelBox, _("Only people from these c_ountries may vote, if any:"),
                                    p_gtk_entry_new());
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), window->channelBox, FALSE, FALSE, 0);

    // TRANSLATOR: Poll window, label before the choices of when the poll closes
    label = p_gtk_label_new(_("The poll closes:"));
    p_gtk_misc_set_alignment(reinterpret_cast<GtkMisc *>(label), 0, 0.5);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), label, FALSE, FALSE, 0);
    // TRANSLATOR: Poll window, radio button, after "The poll closes:". The underscore marks the accelerator key.
    GtkWidget *closeNever = p_gtk_radio_button_new_with_mnemonic(nullptr, _("When stopped b_y its author"));
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), closeNever, FALSE, FALSE, 0);
    row = p_gtk_hbox_new(FALSE, 4);
    // TRANSLATOR: Poll window, radio button, followed by days, hours and minutes. The underscore marks the accelerator key.
    window->closeAfter = p_gtk_radio_button_new_with_mnemonic_from_widget(
        reinterpret_cast<GtkRadioButton *>(closeNever), _("A_fter"));
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(row), window->closeAfter, FALSE, FALSE, 0);
    int maxDays = limits.maxOpenPeriod ? (limits.maxOpenPeriod + 86399) / 86400 : 366;
    // TRANSLATOR: Poll window, unit after a number, in "After [1] days [2] hours [30] minutes"
    window->days = addSpin(row, maxDays, _("days"));
    // TRANSLATOR: Poll window, unit after a number, in "After [1] days [2] hours [30] minutes"
    window->hours = addSpin(row, 23, _("hours"));
    // TRANSLATOR: Poll window, unit after a number, in "After [1] days [2] hours [30] minutes"
    window->minutes = addSpin(row, 59, _("minutes"));
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), row, FALSE, FALSE, 0);
    row = p_gtk_hbox_new(FALSE, 4);
    // TRANSLATOR: Poll window, radio button, followed by a date and time. The underscore marks the accelerator key.
    window->closeAt = p_gtk_radio_button_new_with_mnemonic_from_widget(
        reinterpret_cast<GtkRadioButton *>(closeNever), _("A_t"));
    window->closeDate = p_gtk_entry_new();
    // TRANSLATOR: Poll window, tooltip of the field of the time the poll closes. Keep the example's form: year-month-day hours:minutes.
    p_gtk_widget_set_tooltip_text(window->closeDate, _("As 2026-12-31 18:00, in this computer's time zone"));
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(row), window->closeAt, FALSE, FALSE, 0);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(row), window->closeDate, TRUE, TRUE, 0);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(box), row, FALSE, FALSE, 0);
    for (GtkWidget *radio: {window->closeAfter, window->closeAt})
        connect(radio, "toggled", G_CALLBACK(pollWindowChanged), window);

    window->error = p_gtk_label_new("");
    p_gtk_label_set_line_wrap(reinterpret_cast<GtkLabel *>(window->error), TRUE);
    p_gtk_misc_set_alignment(reinterpret_cast<GtkMisc *>(window->error), 0, 0.5);
    p_gtk_box_pack_start(reinterpret_cast<GtkBox *>(content), window->error, FALSE, FALSE, 4);

    p_g_signal_connect_data(window->dialog, "response", G_CALLBACK(pollWindowResponse), window, nullptr,
                            GConnectFlags(0));
    p_gtk_widget_show_all(window->dialog);
    p_gtk_widget_hide(window->error);
    // Two answers to begin with, as Telegram's apps have
    addAnswerRow(window);
    addAnswerRow(window);
    p_gtk_widget_grab_focus(window->question);
    return true;
}

#else

void pidginPollWindowLoad()
{
}

void pidginPollWindowUnload()
{
}

bool canShowPollWindow()
{
    return false;
}

bool openPollWindow(const std::string &, const PollLimits &, std::function<std::string(const PollDraft &)>)
{
    return false;
}

#endif
