#include "pidgin-tray.h"
#include "buildopt.h"

#ifndef NoPidgin

#include "client-utils.h"
#include "member-mute.h"
#include "pidgin-ui.h"
#include "config.h"
#include "purple-info.h"
#include "translate.h"
#include <gtkconv.h>

// Pidgin's tray icon (the docklet) blinks for, and a click on it opens, the conversations whose
// unseen state is "text" for a buddy, but only "nick" (the user named) for a chat. A group's tab
// newly marked "text" is raised to "nick" so, if its sounds are on: its tab is then coloured as
// one naming the user is. One mentioning the user is "nick" already, its sounds on or off. Told
// again as updated, so the docklet, listening, looks anew. Seeing the tab clears it.
//
// A group's sounds are Pidgin's own switch (Conversation > Options > Enable Sounds), kept in its
// tab and on the chat in the buddy list ("gtk-mute-sound"). Set here as the group is muted in
// Telegram's apps, as its tab opens and as each of its messages comes, before Pidgin's sound for
// it: unless the user turned it in Pidgin, found as differing from what was set here last. Then it
// stays so until "Sounds as on the phone" in the chat's menu, which also has "Sounds off" or
// "Sounds on".

#define FRONT_END_FUNCTION(name) static decltype(&name) p_##name
#define LOOK_UP(name) (p_##name = reinterpret_cast<decltype(&name)>(findFrontEndSymbol(#name)))

FRONT_END_FUNCTION(pidgin_conversations_get_conv_ui_ops);
FRONT_END_FUNCTION(pidgin_conv_window_get_active_gtkconv);
FRONT_END_FUNCTION(gtk_check_menu_item_set_active);
FRONT_END_FUNCTION(gtk_check_menu_item_get_active);

static void             *g_trayHandle = nullptr;
static ChatMutedFunction g_chatMuted  = nullptr;
static guint             g_connectIdle = 0;
static guint             g_soundsBackIdle = 0;

// What was set here last: 0 nothing, else MUTE_OFF or MUTE_ON; and whether the user set it since
static const char *const MUTE_SET_KEY   = "tdlib-purple-mute-set";
static const char *const MUTE_LOCAL_KEY = "tdlib-purple-mute-local";
enum { MUTE_OFF = 1, MUTE_ON = 2 };

static bool isOurs(PurpleAccount *account)
{
    return account && !g_strcmp0(purple_account_get_protocol_id(account), config::pluginId);
}

static PidginConversation *pidginChat(PurpleConversation *conv)
{
    if (!conv || (purple_conversation_get_type(conv) != PURPLE_CONV_TYPE_CHAT) ||
        (purple_conversation_get_ui_ops(conv) != p_pidgin_conversations_get_conv_ui_ops()))
        return nullptr;
    return PIDGIN_CONVERSATION(conv);
}

// Kept on the chat in the buddy list, if it is there, else in its conversation only
static int getMark(PurpleBlistNode *node, PurpleConversation *conv, const char *key)
{
    if (node)
        return purple_blist_node_get_int(node, key);
    return conv ? GPOINTER_TO_INT(purple_conversation_get_data(conv, key)) : 0;
}

static void setMark(PurpleBlistNode *node, PurpleConversation *conv, const char *key, int value)
{
    if (node)
        purple_blist_node_set_int(node, key, value);
    else if (conv)
        purple_conversation_set_data(conv, key, GINT_TO_POINTER(value));
}

// Whether the user set the group's sounds in Pidgin: by its menu, or by turning Pidgin's switch away
// from what was set here last
static bool isSetInPidgin(PurpleBlistNode *node, PurpleConversation *conv, bool muted)
{
    int set = getMark(node, conv, MUTE_SET_KEY);
    return getMark(node, conv, MUTE_LOCAL_KEY) || ((set != 0) && (muted != (set == MUTE_ON)));
}

// What to do with a group's sounds
enum SoundsChoice {
    SOUNDS_KEEP,     // as on the phone, unless set in Pidgin
    SOUNDS_PHONE,    // as on the phone, even if set in Pidgin
    SOUNDS_OFF,      // off, set in Pidgin
    SOUNDS_ON,       // on, set in Pidgin
};

// The group's sounds put off for one message of a muted member, to be put back as it is shown
static const char *const SOUNDS_HELD_KEY = "tdlib-purple-sounds-held";

// Sets a group's sounds as chosen
static void setSounds(PurpleAccount *account, const char *name, SoundsChoice choice)
{
    PurpleConversation *conv    = purple_find_conversation_with_account(PURPLE_CONV_TYPE_CHAT, name, account);
    PidginConversation *gtkconv = pidginChat(conv);
    PurpleChat         *chat    = purple_blist_find_chat(account, name);
    PurpleBlistNode    *node    = chat ? &chat->node : nullptr;
    if (!node && !gtkconv)
        return;
    // Sounds held for a muted member's message are not the group's: a choice made meanwhile replaces them
    bool held = conv && purple_conversation_get_data(conv, SOUNDS_HELD_KEY);
    if (held)
        purple_conversation_set_data(conv, SOUNDS_HELD_KEY, nullptr);
    bool muted = node ? purple_blist_node_get_bool(node, "gtk-mute-sound") :
                 held ? (getMark(nullptr, conv, MUTE_SET_KEY) == MUTE_ON) : !gtkconv->make_sound;
    bool local = (choice != SOUNDS_PHONE) && isSetInPidgin(node, conv, muted);
    if ((choice == SOUNDS_OFF) || (choice == SOUNDS_ON)) {
        local = true;
        muted = (choice == SOUNDS_OFF);
    } else if (!local)
        muted = g_chatMuted && g_chatMuted(account, name);
    setMark(node, conv, MUTE_SET_KEY, muted ? MUTE_ON : MUTE_OFF);
    setMark(node, conv, MUTE_LOCAL_KEY, local);
    if (node && (bool(purple_blist_node_get_bool(node, "gtk-mute-sound")) != muted))
        purple_blist_node_set_bool(node, "gtk-mute-sound", muted);
    if (gtkconv) {
        gtkconv->make_sound = !muted;
        // The window's menu shows the switch of its tab in front, which a hold may have left unlike it
        PidginWindow *win = gtkconv->win;
        if (win && win->menu.sounds && (p_pidgin_conv_window_get_active_gtkconv(win) == gtkconv) &&
            (bool(p_gtk_check_menu_item_get_active(reinterpret_cast<GtkCheckMenuItem *>(win->menu.sounds))) == muted))
            p_gtk_check_menu_item_set_active(reinterpret_cast<GtkCheckMenuItem *>(win->menu.sounds), !muted);
    }
}

static void conversationCreated(PurpleConversation *conv, gpointer)
{
    if (pidginChat(conv) && isOurs(purple_conversation_get_account(conv)))
        setSounds(purple_conversation_get_account(conv), purple_conversation_get_name(conv), SOUNDS_KEEP);
}

// As the group's sounds are set now, which the user may have changed meanwhile: as Pidgin's switch
// shows them, for the tab in front, which holding them left alone; else as the buddy list's chat has
// them, or as set here last for a chat not there
static void putSoundsBack(PurpleConversation *conv)
{
    PidginConversation *gtkconv = pidginChat(conv);
    if (!gtkconv || !purple_conversation_get_data(conv, SOUNDS_HELD_KEY))
        return;
    purple_conversation_set_data(conv, SOUNDS_HELD_KEY, nullptr);
    PidginWindow *win = gtkconv->win;
    if (win && win->menu.sounds && (p_pidgin_conv_window_get_active_gtkconv(win) == gtkconv)) {
        gtkconv->make_sound =
            p_gtk_check_menu_item_get_active(reinterpret_cast<GtkCheckMenuItem *>(win->menu.sounds));
        return;
    }
    PurpleChat *chat  = purple_blist_find_chat(purple_conversation_get_account(conv),
                                               purple_conversation_get_name(conv));
    bool        muted = chat ? purple_blist_node_get_bool(&chat->node, "gtk-mute-sound") :
                               (getMark(nullptr, conv, MUTE_SET_KEY) == MUTE_ON);
    gtkconv->make_sound = !muted;
}

static void putAllSoundsBack()
{
    for (GList *item = purple_get_chats(); item; item = item->next)
        putSoundsBack(static_cast<PurpleConversation *>(item->data));
}

// Once the message is written and its tab marked unseen, which libpurple does after Pidgin's sound
// for it, or once another plugin has dropped it
static gboolean soundsBackIdle(gpointer)
{
    g_soundsBackIdle = 0;
    putAllSoundsBack();
    return G_SOURCE_REMOVE;
}

// A message mentioning the user, or answering one of the user's, sounds even in a group whose sounds
// are off, as the phone alerts of one in a muted group: Pidgin's own sound for it keeps to the
// group's switch, so it is played here, as Pidgin would, but for the tab being looked at
static gboolean receivingChatMessage(PurpleAccount *account, char **sender, char **, PurpleConversation *conv,
                                     PurpleMessageFlags *flags, gpointer)
{
    PidginConversation *gtkconv = pidginChat(conv);
    if (!gtkconv || !isOurs(account))
        return FALSE;
    putSoundsBack(conv);
    const char *name = purple_conversation_get_name(conv);
    setSounds(account, name, SOUNDS_KEEP);
    // A muted member's message neither sounds nor alerts the tray, as a muted group's: but for one
    // mentioning the user, as there, unless the member's mentions are muted too
    if (*sender && areMemberMentionsMuted(account, name, *sender))
        *flags = static_cast<PurpleMessageFlags>(*flags & ~PURPLE_MESSAGE_NICK);
    if (*sender && gtkconv->make_sound && isMemberMuted(account, name, *sender)) {
        gtkconv->make_sound = FALSE;
        purple_conversation_set_data(conv, SOUNDS_HELD_KEY, GINT_TO_POINTER(1));
        if (!g_soundsBackIdle)
            g_soundsBackIdle = g_idle_add(soundsBackIdle, nullptr);
    }
    // Not for one of the history caught up with, as Pidgin plays none for it
    if ((*flags & PURPLE_MESSAGE_NICK) && !(*flags & PURPLE_MESSAGE_DELAYED) && !gtkconv->make_sound &&
        !(purple_conversation_has_focus(conv) && !purple_prefs_get_bool("/pidgin/sound/conv_focus")))
        purple_sound_play_event(PURPLE_SOUND_CHAT_NICK, account);
    return FALSE;
}

static void conversationUpdated(PurpleConversation *conv, PurpleConvUpdateType type, gpointer)
{
    if (type != PURPLE_CONV_UPDATE_UNSEEN)
        return;
    PidginConversation *gtkconv = pidginChat(conv);
    if (!gtkconv || !isOurs(purple_conversation_get_account(conv)) ||
        (gtkconv->unseen_state != PIDGIN_UNSEEN_TEXT) || !gtkconv->make_sound)
        return;
    gtkconv->unseen_state = PIDGIN_UNSEEN_NICK;
    purple_conversation_update(conv, PURPLE_CONV_UPDATE_UNSEEN);
}

static void soundsPicked(PurpleBlistNode *node, gpointer data)
{
    if (PURPLE_BLIST_NODE_IS_CHAT(node)) {
        PurpleChat *chat = PURPLE_CHAT(node);
        const char *name = getChatName(purple_chat_get_components(chat));
        if (name)
            setSounds(purple_chat_get_account(chat), name, static_cast<SoundsChoice>(GPOINTER_TO_INT(data)));
    }
}

// In a group's menu: its sounds turned off or on, as Pidgin's own switch does, and once so, handed
// back to Telegram's setting
static void extendedMenu(PurpleBlistNode *node, GList **menu, gpointer)
{
    if (!PURPLE_BLIST_NODE_IS_CHAT(node) || !isOurs(purple_chat_get_account(PURPLE_CHAT(node))))
        return;
    bool muted = purple_blist_node_get_bool(node, "gtk-mute-sound");
    if (muted)
        // TRANSLATOR: Group menu item, turning on Pidgin's sounds for its messages, which are off
        *menu = g_list_append(*menu, purple_menu_action_new(_("Sounds on"), PURPLE_CALLBACK(soundsPicked),
                                                            GINT_TO_POINTER(SOUNDS_ON), nullptr));
    else
        // TRANSLATOR: Group menu item, turning off Pidgin's sounds for its messages
        *menu = g_list_append(*menu, purple_menu_action_new(_("Sounds off"), PURPLE_CALLBACK(soundsPicked),
                                                            GINT_TO_POINTER(SOUNDS_OFF), nullptr));
    // Also when the switch was just turned, with no message since
    if (isSetInPidgin(node, nullptr, muted))
        // TRANSLATOR: Group menu item: Pidgin's sounds for its messages off or on again as the group is muted or not in Telegram's apps
        *menu = g_list_append(*menu, purple_menu_action_new(_("Sounds as on the phone"), PURPLE_CALLBACK(soundsPicked),
                                                            GINT_TO_POINTER(SOUNDS_PHONE), nullptr));
}

// A protocol plugin is loaded before libpurple's conversations and buddy list register their signals,
// which connecting to then fails without a word: connected to once the main loop is idle
static gboolean connectSignals(gpointer plugin)
{
    g_connectIdle       = 0;
    void *conversations = purple_conversations_get_handle();
    bool  connected     =
        purple_signal_connect(conversations, "conversation-created", plugin, PURPLE_CALLBACK(conversationCreated),
                              nullptr) &&
        purple_signal_connect(conversations, "receiving-chat-msg", plugin, PURPLE_CALLBACK(receivingChatMessage),
                              nullptr) &&
        purple_signal_connect(conversations, "conversation-updated", plugin, PURPLE_CALLBACK(conversationUpdated),
                              nullptr) &&
        purple_signal_connect(purple_blist_get_handle(), "blist-node-extended-menu", plugin,
                              PURPLE_CALLBACK(extendedMenu), nullptr);
    if (!connected)
        purple_debug_warning(config::pluginId, "Cannot follow groups' messages for their sounds and the tray\n");
    return G_SOURCE_REMOVE;
}

void pidginTrayLoad(PurplePlugin *plugin, ChatMutedFunction chatMuted)
{
    // Only in Pidgin's conversation window, found already
    if (!pidginUiFound() || g_trayHandle)
        return;
    if (!LOOK_UP(pidgin_conversations_get_conv_ui_ops) || !LOOK_UP(pidgin_conv_window_get_active_gtkconv) ||
        !LOOK_UP(gtk_check_menu_item_set_active) || !LOOK_UP(gtk_check_menu_item_get_active)) {
        purple_debug_warning(config::pluginId, "Cannot alert the tray of groups' messages: some of Pidgin or GTK is not found\n");
        return;
    }
    g_trayHandle  = plugin;
    g_chatMuted   = chatMuted;
    g_connectIdle = g_idle_add(connectSignals, plugin);
}

// Its signals are disconnected as the plugin unloads, all at once
void pidginTrayUnload()
{
    if (g_connectIdle) {
        g_source_remove(g_connectIdle);
        g_connectIdle = 0;
    }
    if (g_soundsBackIdle) {
        g_source_remove(g_soundsBackIdle);
        g_soundsBackIdle = 0;
        putAllSoundsBack();
    }
    g_trayHandle = nullptr;
    g_chatMuted  = nullptr;
}

#else

void pidginTrayLoad(PurplePlugin *, ChatMutedFunction)
{
}

void pidginTrayUnload()
{
}

#endif
