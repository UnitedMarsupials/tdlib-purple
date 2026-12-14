#include "member-mute.h"
#include "format.h"
#include "translate.h"
#include <string>
#include <vector>

// The members muted in a group, and those whose mentions are: their names, space-separated
static const char MUTED_HERE_KEY[]          = "tdlib-purple-muted-members";
static const char MENTIONS_MUTED_HERE_KEY[] = "tdlib-purple-mentions-muted-members";
// A buddy's sounds, as Pidgin keeps them; and its mentions muted
static const char MUTED_KEY[]               = "gtk-mute-sound";
static const char MENTIONS_MUTED_KEY[]      = "tdlib-purple-mute-mentions";

static MemberMuteChanged g_changed = nullptr;

void setMemberMuteChangedHandler(MemberMuteChanged handler)
{
    g_changed = handler;
}

static bool isHere(MemberMute mute)
{
    return (mute == MemberMute::MutedHere) || (mute == MemberMute::MentionsMutedHere);
}

static PurpleBlistNode *getNode(PurpleAccount *account, const char *chat, const char *who, MemberMute mute)
{
    if (isHere(mute)) {
        PurpleChat *found = chat ? purple_blist_find_chat(account, chat) : nullptr;
        return found ? &found->node : nullptr;
    }
    PurpleBuddy *buddy = who ? purple_find_buddy(account, who) : nullptr;
    if (!buddy)
        return nullptr;
    // Pidgin keeps an IM's sounds on the buddy's contact, and opens the IM so
    PurpleContact *contact = (mute == MemberMute::Muted) ? purple_buddy_get_contact(buddy) : nullptr;
    return contact ? &contact->node : &buddy->node;
}

bool isMemberMutePossible(PurpleAccount *account, const char *chat, const char *who, MemberMute mute)
{
    return getNode(account, chat, who, mute) != nullptr;
}

static std::vector<std::string> splitNames(const char *names)
{
    std::vector<std::string> result;
    std::string              all = names ? names : "";
    for (size_t start = 0; start < all.size();) {
        size_t end = all.find(' ', start);
        if (end == std::string::npos)
            end = all.size();
        if (end > start)
            result.push_back(all.substr(start, end - start));
        start = end + 1;
    }
    return result;
}

static const char *getNamesKey(MemberMute mute)
{
    return (mute == MemberMute::MutedHere) ? MUTED_HERE_KEY : MENTIONS_MUTED_HERE_KEY;
}

bool getMemberMute(PurpleAccount *account, const char *chat, const char *who, MemberMute mute)
{
    PurpleBlistNode *node = getNode(account, chat, who, mute);
    if (!node || !who)
        return false;
    switch (mute) {
    case MemberMute::Muted:
        return purple_blist_node_get_bool(node, MUTED_KEY);
    case MemberMute::MentionsMuted:
        return purple_blist_node_get_bool(node, MENTIONS_MUTED_KEY);
    case MemberMute::MutedHere:
    case MemberMute::MentionsMutedHere:
        for (const std::string &name: splitNames(purple_blist_node_get_string(node, getNamesKey(mute))))
            if (name == who)
                return true;
        return false;
    }
    return false;
}

void setMemberMute(PurpleAccount *account, const char *chat, const char *who, MemberMute mute, bool on)
{
    PurpleBlistNode *node = getNode(account, chat, who, mute);
    if (!node || !who || (getMemberMute(account, chat, who, mute) == on))
        return;
    if (!isHere(mute))
        purple_blist_node_set_bool(node, (mute == MemberMute::Muted) ? MUTED_KEY : MENTIONS_MUTED_KEY, on);
    else {
        const char *key = getNamesKey(mute);
        std::string kept;
        for (const std::string &name: splitNames(purple_blist_node_get_string(node, key)))
            if (name != who)
                kept += (kept.empty() ? "" : " ") + name;
        if (on)
            kept += (kept.empty() ? "" : " ") + std::string(who);
        if (!kept.empty())
            purple_blist_node_set_string(node, key, kept.c_str());
        else
            purple_blist_node_remove_setting(node, key);
    }
    if (g_changed)
        g_changed(account, chat, who, mute);
}

bool isMemberMuted(PurpleAccount *account, const char *chat, const char *who)
{
    return getMemberMute(account, chat, who, MemberMute::Muted) || getMemberMute(account, chat, who, MemberMute::MutedHere);
}

bool areMemberMentionsMuted(PurpleAccount *account, const char *chat, const char *who)
{
    return getMemberMute(account, chat, who, MemberMute::MentionsMuted) ||
           getMemberMute(account, chat, who, MemberMute::MentionsMutedHere);
}

static std::string getLooseName(const char *name)
{
    gchar      *folded = g_utf8_casefold(name, -1);
    std::string result;
    for (const gchar *c = folded; c && *c; c = g_utf8_next_char(c))
        if (!g_unichar_isspace(g_utf8_get_char(c)))
            result.append(c, g_utf8_next_char(c) - c);
    g_free(folded);
    return result;
}

bool isSameName(const char *name, const char *typed)
{
    if (!name || !typed || !g_utf8_validate(name, -1, nullptr) || !g_utf8_validate(typed, -1, nullptr))
        return false;
    std::string loose = getLooseName(typed);
    return !loose.empty() && (getLooseName(name) == loose);
}

// How the group lists a member: by their buddy's alias, else their own
static std::string getMemberName(PurpleConversation *conv, const char *who)
{
    PurpleBuddy         *buddy  = purple_find_buddy(purple_conversation_get_account(conv), who);
    PurpleConvChat      *chat   = purple_conversation_get_chat_data(conv);
    PurpleConvChatBuddy *member = chat ? purple_conv_chat_cb_find(chat, who) : nullptr;
    const char          *alias  = buddy ? purple_buddy_get_contact_alias(buddy) : member ? member->alias : nullptr;
    return (alias && *alias) ? alias : who;
}

// A group's member by name: as listed, else by alias, in any case, spaces or not
static const char *findMember(PurpleConversation *conv, const std::string &name)
{
    PurpleAccount  *account = purple_conversation_get_account(conv);
    PurpleConvChat *chat    = purple_conversation_get_chat_data(conv);
    GList          *members = chat ? purple_conv_chat_get_users(chat) : nullptr;
    for (GList *item = members; item; item = item->next)
        if (name == static_cast<PurpleConvChatBuddy *>(item->data)->name)
            return static_cast<PurpleConvChatBuddy *>(item->data)->name;
    for (GList *item = members; item; item = item->next) {
        auto        *member = static_cast<PurpleConvChatBuddy *>(item->data);
        PurpleBuddy *buddy  = purple_find_buddy(account, member->name);
        const char  *alias  = buddy ? purple_buddy_get_contact_alias(buddy) : member->alias;
        if (isSameName(alias, name.c_str()) || isSameName(member->alias, name.c_str()))
            return member->name;
    }
    return nullptr;
}

static std::string describeMute(MemberMute mute, bool on = true)
{
    if (!on)
        switch (mute) {
        case MemberMute::Muted:
            // TRANSLATOR: In-chat notice, after a group member's name and a colon, as /unmute set it
            return _("no longer muted everywhere");
        case MemberMute::MutedHere:
            // TRANSLATOR: In-chat notice, after a group member's name and a colon, as /unmute set it
            return _("no longer muted in this group");
        case MemberMute::MentionsMuted:
            // TRANSLATOR: In-chat notice, after a group member's name and a colon, as /unmute set it
            return _("mentions no longer muted everywhere");
        case MemberMute::MentionsMutedHere:
            // TRANSLATOR: In-chat notice, after a group member's name and a colon, as /unmute set it
            return _("mentions no longer muted in this group");
        }
    switch (mute) {
    case MemberMute::Muted:
        // TRANSLATOR: In-chat notice, after a group member's name and a colon, as /mute set or tells it
        return _("muted everywhere");
    case MemberMute::MutedHere:
        // TRANSLATOR: In-chat notice, after a group member's name and a colon, as /mute set or tells it
        return _("muted in this group");
    case MemberMute::MentionsMuted:
        // TRANSLATOR: In-chat notice, after a group member's name and a colon, as /mute set or tells it
        return _("mentions muted everywhere");
    case MemberMute::MentionsMutedHere:
        // TRANSLATOR: In-chat notice, after a group member's name and a colon, as /mute set or tells it
        return _("mentions muted in this group");
    }
    return std::string();
}

// An answer to the command, as the plugin's others: unlogged, with no time, which Pidgin leaves out
// only for one not marked as a system message (it showed the epoch's then)
static void writeNotice(PurpleConversation *conv, const std::string &text)
{
    gchar *escaped = g_markup_escape_text(text.c_str(), -1);
    purple_conversation_write(conv, nullptr, escaped, PURPLE_MESSAGE_NO_LOG, 0);
    g_free(escaped);
}

void runMuteCommand(PurpleConversation *conv, const char *args, bool on)
{
    PurpleAccount *account = purple_conversation_get_account(conv);
    bool           isGroup = (purple_conversation_get_type(conv) == PURPLE_CONV_TYPE_CHAT);
    gchar         *trimmed = g_strstrip(g_strdup(args ? args : ""));
    std::string    rest    = trimmed;
    g_free(trimmed);
    bool mentions = false;
    bool here     = false;
    if ((rest.compare(0, 8, "mentions") == 0) && ((rest.size() == 8) || (rest[8] == ' '))) {
        mentions = true;
        rest.erase(0, 8);
        rest.erase(0, rest.find_first_not_of(' ') == std::string::npos ? rest.size() : rest.find_first_not_of(' '));
    }
    if (isGroup && ((rest == "here") || ((rest.size() > 5) && (rest.compare(rest.size() - 5, 5, " here") == 0)))) {
        here = true;
        rest.erase(rest.size() - 4);
        rest.erase(rest.find_last_not_of(' ') == std::string::npos ? 0 : rest.find_last_not_of(' ') + 1);
    }
    const char *chat   = isGroup ? purple_conversation_get_name(conv) : nullptr;
    const char *member = isGroup ? (rest.empty() ? nullptr : findMember(conv, rest)) : purple_conversation_get_name(conv);
    std::string shown  = isGroup ? (member ? getMemberName(conv, member) : rest) : purple_conversation_get_title(conv);

    if (on && !mentions && !here && rest.empty() && isGroup) {
        // Who is muted in the group
        std::string     muted;
        PurpleConvChat *chatData = purple_conversation_get_chat_data(conv);
        for (GList *item = chatData ? purple_conv_chat_get_users(chatData) : nullptr; item; item = item->next) {
            auto *buddy = static_cast<PurpleConvChatBuddy *>(item->data);
            for (MemberMute mute: {MemberMute::Muted, MemberMute::MutedHere, MemberMute::MentionsMuted,
                                   MemberMute::MentionsMutedHere})
                if (getMemberMute(account, chat, buddy->name, mute))
                    muted += "\n" + getMemberName(conv, buddy->name) + ": " + describeMute(mute);
        }
        // TRANSLATOR: In-chat notice, as /mute alone lists who is muted in the group; a line per member follows
        writeNotice(conv, muted.empty() ? _("Nobody is muted here.") : _("Muted here:") + muted);
    } else if (!member)
        // TRANSLATOR: In-chat notice, after /mute or /unmute named nobody in the group. Argument is the name given; keep "/mute [mentions] MEMBER [here]" and "/unmute" as they are.
        writeNotice(conv, formatMessage(_("No member \"{}\" here. Write /mute [mentions] MEMBER [here], or /unmute so."), rest));
    else {
        MemberMute mute = mentions ? (here ? MemberMute::MentionsMutedHere : MemberMute::MentionsMuted)
                                   : (here ? MemberMute::MutedHere : MemberMute::Muted);
        if (!isMemberMutePossible(account, chat, member, mute))
            writeNotice(conv, here ?
                              // TRANSLATOR: In-chat notice, after /mute ... here. Argument is the member's name.
                              formatMessage(_("{} cannot be muted here: the group is not in the buddy list."), shown) :
                              // TRANSLATOR: In-chat notice, after /mute without "here". Argument is the member's name; keep "here" as it is.
                              formatMessage(_("{} is not a buddy: write \"here\" to mute in this group only."), shown));
        else {
            setMemberMute(account, chat, member, mute, on);
            writeNotice(conv, formatMessage("{}: {}.", {shown, describeMute(mute, on)}));
        }
    }
}
