#ifndef _PURPLE_INFO_H
#define _PURPLE_INFO_H

#include "identifiers.h"
#include <purple.h>
#include <td/telegram/td_api.h>

#if !GLIB_CHECK_VERSION(2,32,0)
#define G_SOURCE_REMOVE         FALSE
#define G_SOURCE_CONTINUE       TRUE
#endif

static constexpr int
    GROUP_TYPE_BASIC   = 1,
    GROUP_TYPE_SUPER   = 2,
    GROUP_TYPE_CHANNEL = 3;

class PurpleTdClient;

const char  *getChatNameComponent();
GList       *getChatJoinInfo();
std::string  getPurpleChatName(const td::td_api::chat &chat);
GHashTable  *getChatComponents(const td::td_api::chat &chat);
// Those only for joining or creating a group, empty: Pidgin's tooltip of a chat lists those a chat
// has not, escaping their value, which is no string, with a warning
void         completeChatComponents(PurpleChat *chat);

const char  *getChatName(GHashTable *components);
const char  *getChatJoinString(GHashTable *components);
const char  *getChatGroupName(GHashTable *components);
int          getChatGroupType(GHashTable *components);

ChatId       getTdlibChatId(const char *chatName);

namespace AccountOptions {
    constexpr const char *AutoDownloadLimit          = "media-size-threshold";
    constexpr const char *AutoDownloadLimitDefault   = "32";
    constexpr const char *BigDownloadHandling        = "media-handling-behavior";
    constexpr const char *BigDownloadHandlingAsk     = "ask";
    constexpr const char *BigDownloadHandlingDiscard = "discard";
    constexpr const char *BigDownloadHandlingDefault = BigDownloadHandlingAsk;
    constexpr const char *EnableSecretChats          = "enable-secret-chats";
    constexpr gboolean    EnableSecretChatsDefault   = TRUE;
    constexpr const char *AnimatedStickers           = "animated-stickers";
    constexpr gboolean    AnimatedStickersDefault    = TRUE;
    constexpr const char *ShowSelfDestruct           = "show-self-destruct";
    constexpr gboolean    ShowSelfDestructDefault    = TRUE;
    constexpr const char *DownloadMedia              = "download-media";
    constexpr gboolean    DownloadMediaDefault       = TRUE;
    constexpr const char *StrikeOutDeleted           = "strike-out-deleted";
    constexpr gboolean    StrikeOutDeletedDefault    = FALSE;
    constexpr const char *WipeOwnDeleted             = "wipe-own-deleted";
    constexpr gboolean    WipeOwnDeletedDefault      = TRUE;
    constexpr const char *WipeDeletedElsewhere       = "wipe-deleted-elsewhere";
    constexpr gboolean    WipeDeletedElsewhereDefault = TRUE;
    constexpr const char *WipeOthersDeleted          = "wipe-others-deleted";
    constexpr gboolean    WipeOthersDeletedDefault   = FALSE;
    constexpr const char *LogMedia                   = "log-media";
    constexpr gboolean    LogMediaDefault            = FALSE;
    constexpr const char *FillInPortions             = "fill-in-portions";
    constexpr gboolean    FillInPortionsDefault      = TRUE;
    constexpr const char *ShowUnjoinedChats          = "show-unjoined-chats";
    constexpr gboolean    ShowUnjoinedChatsDefault   = FALSE;
    constexpr const char *FoldCustomEmoji            = "fold-custom-emoji";
    constexpr const char *PrefetchVideos             = "prefetch-videos";
    constexpr const char *PrefetchVideosNone         = "none";
    constexpr const char *PrefetchVideosSmallest     = "smallest";
    constexpr const char *PrefetchVideosLargestWithinLimit = "largest-within-limit";
    constexpr const char *PrefetchVideosLargest      = "largest";
    constexpr const char *PrefetchVideosDefault      = PrefetchVideosLargestWithinLimit;
    constexpr gboolean    FoldCustomEmojiDefault     = FALSE;
    constexpr const char *DownloadBehaviour          = "download-behaviour";
    constexpr const char *DownloadBehaviourHyperlink = "hyperlink";
    constexpr const char *DownloadBehaviourStandard  = "file-transfer";
    const char           *DownloadBehaviourDefault();
    constexpr const char *KeepInlineDownloads        = "keep-inline-downloads";
    constexpr gboolean    KeepInlineDownloadsDefault = FALSE;
    constexpr const char *SendFilesByContent         = "send-files-by-content";
    constexpr gboolean    SendFilesByContentDefault  = FALSE;
    constexpr const char *ReadReceipts               = "read-receipts";
    constexpr gboolean    ReadReceiptsDefault        = TRUE;
    // With the account's password, which Pidgin keeps only if told to remember it
    constexpr const char *EncryptDatabase            = "encrypt-database";
    constexpr gboolean    EncryptDatabaseDefault     = FALSE;
};

namespace BuddyOptions {
    constexpr const char *ProfilePhotoId = "tdlib-profile-photo-id";
    // Of a public group or channel: its public name, to find it by should TDLib not know its id
    constexpr const char *PublicName = "tdlib-public-name";
    // Of a deleted account: the group it was in, and its name
    constexpr const char *GroupBeforeDeletion = "tdlib-group-before-deletion";
    constexpr const char *AliasBeforeDeletion = "tdlib-alias-before-deletion";
};

namespace GroupOptions {
    // Marks the group of deleted accounts, holding the name we gave it
    constexpr const char *DeletedAccounts = "tdlib-deleted-accounts";
};

unsigned getAutoDownloadLimitKb(PurpleAccount *account);
bool     isSizeWithinLimit(unsigned size, unsigned limit);
bool     ignoreBigDownloads(PurpleAccount *account);
PurpleTdClient *getTdClient(PurpleConnection *gc);
PurpleTdClient *getTdClient(PurpleAccount *account);
PurpleTdClient *getTdClient(PurpleConversation *conv);
// Whether the account, or the conversation's, is a Telegram one of this plugin's
bool isOurAccount(PurpleAccount *account);
bool isOurConversation(PurpleConversation *conv);
const char *getUiName();
bool        canDisableReadReceipts();
bool        isReadReceiptsEnabled(PurpleAccount *account);

#endif
