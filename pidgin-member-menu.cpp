#include "pidgin-member-menu.h"
#include "buildopt.h"

#ifndef NoPidgin

#include "client-utils.h"
#include "config.h"
#include "format.h"
#include "member-mute.h"
#include "pidgin-ui.h"
#include "translate.h"
#include <gtkconv.h>
#include <string>

// Pidgin makes a member's menu as the right button is pressed on the member, just after telling of
// it (chat-nick-clicked), and shows it: the member so told is kept until then, and the menu shown
// next, a popup of its own (not a submenu), gets the submenu at its end. Forgotten once Pidgin is
// done with the press, in case no menu came.

#define FRONT_END_FUNCTION(name) static decltype(&name) p_##name
#define LOOK_UP(name) (p_##name = reinterpret_cast<decltype(&name)>(findFrontEndSymbol(#name)))

FRONT_END_FUNCTION(pidgin_conversations_get_handle);
FRONT_END_FUNCTION(pidgin_conversations_get_conv_ui_ops);
FRONT_END_FUNCTION(pidgin_conv_window_get_active_gtkconv);
FRONT_END_FUNCTION(gtk_widget_get_type);
FRONT_END_FUNCTION(gtk_menu_get_type);
FRONT_END_FUNCTION(gtk_menu_get_attach_widget);
FRONT_END_FUNCTION(gtk_menu_new);
FRONT_END_FUNCTION(gtk_menu_item_new_with_label);
FRONT_END_FUNCTION(gtk_check_menu_item_new_with_label);
FRONT_END_FUNCTION(gtk_check_menu_item_set_active);
FRONT_END_FUNCTION(gtk_check_menu_item_get_active);
FRONT_END_FUNCTION(gtk_separator_menu_item_new);
FRONT_END_FUNCTION(gtk_menu_item_set_submenu);
FRONT_END_FUNCTION(gtk_menu_shell_append);
FRONT_END_FUNCTION(gtk_widget_show_all);
FRONT_END_FUNCTION(g_signal_connect_data);
FRONT_END_FUNCTION(g_signal_lookup);
FRONT_END_FUNCTION(g_signal_add_emission_hook);
FRONT_END_FUNCTION(g_signal_remove_emission_hook);
FRONT_END_FUNCTION(g_type_check_instance_is_a);
FRONT_END_FUNCTION(g_value_get_object);
FRONT_END_FUNCTION(g_object_ref_sink);
FRONT_END_FUNCTION(g_object_unref);

static void  *g_menuHandle    = nullptr;
static guint  g_connectSource = 0;
static guint  g_showSignal    = 0;
static gulong g_showHook      = 0;

// The member whose menu is being made
struct PendingMember {
    PurpleAccount *account = nullptr;
    std::string    chat;
    std::string    who;
    std::string    alias;
    guint          forget  = 0;
};
static PendingMember g_pending;

static void forgetPending()
{
    g_pending.account = nullptr;
    g_pending.chat.clear();
    g_pending.who.clear();
    g_pending.alias.clear();
}

static gboolean forgetPendingLater(gpointer)
{
    g_pending.forget = 0;
    forgetPending();
    return G_SOURCE_REMOVE;
}

// A switch: whose, and which
struct MuteSwitch {
    PurpleAccount *account;
    std::string    chat;
    std::string    who;
    MemberMute     mute;
};

static void freeMuteSwitch(gpointer data, GClosure *)
{
    delete static_cast<MuteSwitch *>(data);
}

static void muteToggled(GtkCheckMenuItem *item, gpointer data)
{
    auto *mute = static_cast<MuteSwitch *>(data);
    // The account may be gone since the menu opened
    if (g_list_find(purple_accounts_get_all(), mute->account))
        setMemberMute(mute->account, mute->chat.c_str(), mute->who.c_str(), mute->mute,
                      p_gtk_check_menu_item_get_active(item));
}

// Whether added: only if the setting can be kept
static bool addSwitch(GtkWidget *submenu, MemberMute mute, const char *format)
{
    if (!isMemberMutePossible(g_pending.account, g_pending.chat.c_str(), g_pending.who.c_str(), mute))
        return false;
    std::string label = formatMessage(format, g_pending.alias);
    GtkWidget  *item  = p_gtk_check_menu_item_new_with_label(label.c_str());
    p_gtk_check_menu_item_set_active(reinterpret_cast<GtkCheckMenuItem *>(item),
                                     getMemberMute(g_pending.account, g_pending.chat.c_str(), g_pending.who.c_str(), mute));
    auto *data = new MuteSwitch{g_pending.account, g_pending.chat, g_pending.who, mute};
    p_g_signal_connect_data(item, "toggled", G_CALLBACK(muteToggled), data, freeMuteSwitch, GConnectFlags(0));
    p_gtk_menu_shell_append(reinterpret_cast<GtkMenuShell *>(submenu), item);
    return true;
}

static gboolean menuShown(GSignalInvocationHint *, guint count, const GValue *params, gpointer)
{
    GObject *widget = (count > 0) ? static_cast<GObject *>(p_g_value_get_object(&params[0])) : nullptr;
    // The member's menu, a popup of its own, not a submenu
    if (g_pending.who.empty() || !widget ||
        !p_g_type_check_instance_is_a(reinterpret_cast<GTypeInstance *>(widget), p_gtk_menu_get_type()) ||
        p_gtk_menu_get_attach_widget(reinterpret_cast<GtkMenu *>(widget)))
        return TRUE;
    GtkWidget *menu    = reinterpret_cast<GtkWidget *>(widget);
    GtkWidget *submenu = p_gtk_menu_new();
    // TRANSLATOR: Item of a group member's menu, under "Mute": that member's messages make no sound, in any group. Argument is the member's name.
    bool any = addSwitch(submenu, MemberMute::Muted, _("Mute {}"));
    // TRANSLATOR: Item of a group member's menu, under "Mute": that member's messages make no sound in this group. Argument is the member's name.
    any = addSwitch(submenu, MemberMute::MutedHere, _("Mute {} in this group")) || any;
    // TRANSLATOR: Item of a group member's menu, under "Mute": that member's mentions of the user sound no more than other messages, in any group. Argument is the member's name.
    any = addSwitch(submenu, MemberMute::MentionsMuted, _("Mute mentions by {}")) || any;
    // TRANSLATOR: Item of a group member's menu, under "Mute": that member's mentions of the user sound no more than other messages, in this group. Argument is the member's name.
    any = addSwitch(submenu, MemberMute::MentionsMutedHere, _("Mute mentions by {} in this group")) || any;
    forgetPending();
    if (!any) {
        p_g_object_ref_sink(submenu);
        p_g_object_unref(submenu);
        return TRUE;
    }
    GtkWidget *separator = p_gtk_separator_menu_item_new();
    // TRANSLATOR: Item of a group member's menu, opening the items muting the member or their mentions
    GtkWidget *item = p_gtk_menu_item_new_with_label(_("Mute"));
    p_gtk_menu_item_set_submenu(reinterpret_cast<GtkMenuItem *>(item), submenu);
    p_gtk_menu_shell_append(reinterpret_cast<GtkMenuShell *>(menu), separator);
    p_gtk_menu_shell_append(reinterpret_cast<GtkMenuShell *>(menu), item);
    p_gtk_widget_show_all(separator);
    p_gtk_widget_show_all(item);
    return TRUE;
}

static gboolean nickClicked(PurpleConversation *conv, const char *who, guint button, gpointer)
{
    PurpleAccount *account = conv ? purple_conversation_get_account(conv) : nullptr;
    if ((button != 3) || !who || !account || g_strcmp0(purple_account_get_protocol_id(account), config::pluginId) ||
        (purple_conversation_get_type(conv) != PURPLE_CONV_TYPE_CHAT))
        return FALSE;
    PurpleConvChat *chat = PURPLE_CONV_CHAT(conv);
    if (!g_strcmp0(purple_conv_chat_get_nick(chat), who))
        return FALSE;
    forgetPending();
    g_pending.account          = account;
    g_pending.chat             = purple_conversation_get_name(conv);
    g_pending.who              = who;
    PurpleBuddy         *buddy  = purple_find_buddy(account, who);
    PurpleConvChatBuddy *member = purple_conv_chat_cb_find(chat, who);
    const char          *alias  = buddy ? purple_buddy_get_contact_alias(buddy) : member ? member->alias : nullptr;
    g_pending.alias             = (alias && *alias) ? alias : who;
    if (!g_pending.forget)
        g_pending.forget = g_idle_add(forgetPendingLater, nullptr);
    return FALSE;
}

// The buddy muted everywhere: its conversation's sounds, if open, as Pidgin's switch there has them
static void muteChanged(PurpleAccount *account, const char *chat, const char *who, MemberMute mute)
{
    if (mute != MemberMute::Muted)
        return;
    PurpleConversation *conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM, who, account);
    if (!conv || (purple_conversation_get_ui_ops(conv) != p_pidgin_conversations_get_conv_ui_ops()))
        return;
    PidginConversation *gtkconv = PIDGIN_CONVERSATION(conv);
    bool                on      = !getMemberMute(account, chat, who, MemberMute::Muted);
    if (bool(gtkconv->make_sound) != on) {
        gtkconv->make_sound = on;
        PidginWindow *win   = gtkconv->win;
        if (win && win->menu.sounds && (p_pidgin_conv_window_get_active_gtkconv(win) == gtkconv))
            p_gtk_check_menu_item_set_active(reinterpret_cast<GtkCheckMenuItem *>(win->menu.sounds), on);
    }
}

// A protocol plugin is loaded before Pidgin's conversations register their signals, and before GTK's
// widgets have theirs, whose "show" is then not found: connected to once the main loop is idle
static gboolean connectSignals(gpointer plugin)
{
    g_connectSource = 0;
    g_showSignal    = p_g_signal_lookup("show", p_gtk_widget_get_type());
    g_showHook      = g_showSignal ? p_g_signal_add_emission_hook(g_showSignal, 0, menuShown, nullptr, nullptr) : 0;
    if (!g_showHook || !purple_signal_connect(p_pidgin_conversations_get_handle(), "chat-nick-clicked", plugin,
                                              PURPLE_CALLBACK(nickClicked), nullptr))
        purple_debug_warning(config::pluginId, "Cannot add to the menus of groups' members\n");
    return G_SOURCE_REMOVE;
}

void pidginMemberMenuLoad(PurplePlugin *plugin)
{
    if (!pidginUiFound() || g_menuHandle)
        return;
    bool found = LOOK_UP(pidgin_conversations_get_handle) && LOOK_UP(pidgin_conversations_get_conv_ui_ops) &&
                 LOOK_UP(pidgin_conv_window_get_active_gtkconv) && LOOK_UP(gtk_widget_get_type) &&
                 LOOK_UP(gtk_menu_get_type) && LOOK_UP(gtk_menu_get_attach_widget) && LOOK_UP(gtk_menu_new) &&
                 LOOK_UP(gtk_menu_item_new_with_label) && LOOK_UP(gtk_check_menu_item_new_with_label) &&
                 LOOK_UP(gtk_check_menu_item_set_active) && LOOK_UP(gtk_check_menu_item_get_active) &&
                 LOOK_UP(gtk_separator_menu_item_new) && LOOK_UP(gtk_menu_item_set_submenu) &&
                 LOOK_UP(gtk_menu_shell_append) && LOOK_UP(gtk_widget_show_all) && LOOK_UP(g_signal_connect_data) &&
                 LOOK_UP(g_signal_lookup) && LOOK_UP(g_signal_add_emission_hook) &&
                 LOOK_UP(g_signal_remove_emission_hook) && LOOK_UP(g_type_check_instance_is_a) &&
                 LOOK_UP(g_value_get_object) && LOOK_UP(g_object_ref_sink) && LOOK_UP(g_object_unref);
    if (!found) {
        purple_debug_warning(config::pluginId,
                             "Cannot add to the menus of groups' members: some of Pidgin or GTK is not found\n");
        return;
    }
    g_menuHandle    = plugin;
    g_connectSource = g_idle_add(connectSignals, plugin);
    setMemberMuteChangedHandler(muteChanged);
}

// Its signals are disconnected as the plugin unloads, all at once
void pidginMemberMenuUnload()
{
    if (g_connectSource) {
        g_source_remove(g_connectSource);
        g_connectSource = 0;
    }
    if (g_showHook) {
        p_g_signal_remove_emission_hook(g_showSignal, g_showHook);
        g_showHook = 0;
    }
    if (g_pending.forget) {
        g_source_remove(g_pending.forget);
        g_pending.forget = 0;
    }
    forgetPending();
    setMemberMuteChangedHandler(nullptr);
    g_menuHandle = nullptr;
}

#else

void pidginMemberMenuLoad(PurplePlugin *)
{
}

void pidginMemberMenuUnload()
{
}

#endif
