#ifndef _MEMBER_MUTE_H
#define _MEMBER_MUTE_H

// A group's member muted: no sound and no alert of the tray for the member's messages, shown all
// the same; or only the member's mentions of the user muted, taken then as plain messages. Either
// everywhere, kept on the member's buddy, and offered only for a buddy (muted everywhere is the
// buddy's sounds off, as Pidgin's own switch for the buddy's conversation has them); or in one
// group, kept on the group's chat in the buddy list. Libpurple's alone, knowing nothing of
// Telegram, as purple-gowhatsapp's member_mute.c, for a library both plugins may share.

#include <purple.h>

enum class MemberMute {
    Muted,             // everywhere: the buddy's messages
    MutedHere,         // in this group: the member's messages
    MentionsMuted,     // everywhere: the buddy's mentions of the user
    MentionsMutedHere, // in this group: the member's mentions of the user
};

// Whether the setting can be kept: the member a buddy, or the group in the buddy list
bool isMemberMutePossible(PurpleAccount *account, const char *chat, const char *who, MemberMute mute);
bool getMemberMute(PurpleAccount *account, const char *chat, const char *who, MemberMute mute);
void setMemberMute(PurpleAccount *account, const char *chat, const char *who, MemberMute mute, bool on);

// In the group, whether the member's messages, or mentions, are muted, everywhere or there
bool isMemberMuted(PurpleAccount *account, const char *chat, const char *who);
bool areMemberMentionsMuted(PurpleAccount *account, const char *chat, const char *who);

// Whether two names are one as people write them: in any case, spaces or not ("az" for "A Z")
bool isSameName(const char *name, const char *typed);

// /mute [mentions] [MEMBER] [here], and /unmute so: in a group, the member (by name, as listed, or
// as their alias, in any case, spaces or not), or their mentions of the user, muted everywhere (a
// buddy only), or with "here" in this group only; in a buddy's conversation, the buddy, everywhere.
// /mute alone, in a group, tells who is muted there. What it did, or why not, is written into the
// conversation.
void runMuteCommand(PurpleConversation *conv, const char *args, bool on);

// Told of each setting changed, for the user interface to show it
using MemberMuteChanged = void (*)(PurpleAccount *account, const char *chat, const char *who, MemberMute mute);
void setMemberMuteChangedHandler(MemberMuteChanged handler);

#endif
