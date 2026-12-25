#ifndef _IDENTIFIERS_H
#define _IDENTIFIERS_H

#include <stdint.h>
#include <string>
#include <limits>
#include <stdlib.h>
#include <errno.h>
#include <td/telegram/td_api.h>

template<typename IntType>
class Identifier {
protected:
    using IdType = IntType;
    explicit Identifier(IntType value) : m_value(value) {}
    static IntType convertFromString(const char *s);
public:
    bool    valid() const { return (m_value != 0); }
    IntType value() const { return m_value; }
private:
    IntType m_value;
};

template <typename IntType>
IntType Identifier<IntType>::convertFromString(const char *s)
{
    long long x;
    static_assert(sizeof(x) >= sizeof(IntType), "long long must hold identifier type");
    errno = 0;
    x = strtoll(s, nullptr, 10);
    if (errno || (x < std::numeric_limits<IntType>::min()) || (x > std::numeric_limits<IntType>::max()))
        return 0;

    return x;
}

#define DEFINE_ID_CLASS(classname, inttype) \
class classname: public Identifier<inttype> { \
private: \
    explicit classname(IdType id) : Identifier(id) {} \
public: \
    classname() : classname(classname::invalid) {} \
    static classname fromString(const char *s) { return classname(convertFromString(s)); } \
    bool operator==(const classname &other) const { return (value() == other.value()); } \
    bool operator!=(const classname &other) const { return (value() != other.value()); } \
    bool operator<(const classname &other) const  { return (value() < other.value()); } \
    static const classname invalid;

DEFINE_ID_CLASS(UserId, int64_t)
    friend UserId getId(const td::td_api::user &user);
    friend UserId getUserId(const td::td_api::chatTypePrivate &privType);
    friend UserId getUserId(const td::td_api::chatMember &member);
    friend UserId getUserId(const td::td_api::call &call);
    friend UserId getSenderUserId(const td::td_api::message &message);
    friend UserId getSenderUserId(const td::td_api::messageOriginUser &forwardOrigin);
    friend UserId getUserId(const td::td_api::secretChat &secretChat);
    friend UserId getUserId(const td::td_api::updateUserFullInfo &update);
    friend UserId getUserId(const td::td_api::updateUserStatus &update);
    friend UserId getUserId(const td::td_api::updateChatAction &update);
    friend UserId getUserId(const td::td_api::importedContacts &contacts, unsigned index);
    friend UserId getUserId(const td::td_api::users &users, unsigned index);
    friend UserId getUserId(const td::td_api::object_ptr<td::td_api::MessageSender>& sender);
};

DEFINE_ID_CLASS(ChatId, int64_t)
    friend ChatId getId(const td::td_api::chat &chat);
    friend ChatId getChatId(const td::td_api::updateChatPosition &update);
    friend ChatId getChatId(const td::td_api::updateChatTitle &update);
    friend ChatId getChatId(const td::td_api::updateChatMessageAutoDeleteTime &update);
    friend ChatId getChatId(const td::td_api::updateChatPermissions &update);
    friend ChatId getChatId(const td::td_api::updateChatActionBar &update);
    friend ChatId getChatId(const td::td_api::updateChatNotificationSettings &update);
    friend ChatId getChatId(const td::td_api::messageOriginChannel &forwardOrigin);
    friend ChatId getChatId(const td::td_api::message &message);
    friend ChatId getChatId(const td::td_api::chats &chats, unsigned index);
    friend ChatId getChatId(const td::td_api::chatInviteLinkInfo &info);
    friend ChatId getChatId(const td::td_api::updateChatAction &update);
    friend ChatId getChatId(const td::td_api::updateChatUnreadReactionCount &update);
    friend ChatId getChatId(const td::td_api::updateChatReadInbox &update);
    friend ChatId getChatId(const td::td_api::updateChatLastMessage &update);
    friend ChatId getChatId(const td::td_api::updateMessageContent &update);
    friend ChatId getChatId(const td::td_api::updateDeleteMessages &update);
    friend ChatId getChatId(const td::td_api::updateMessageInteractionInfo &update);
    friend ChatId getChatId(const td::td_api::updateMessageEdited &update);
    friend ChatId getChatId(const td::td_api::updateMessageUnreadReactions &update);
    friend ChatId getChatId(const td::td_api::messageSenderChat &sender);
    friend ChatId getChatId(const td::td_api::messageLinkInfo &info);
};

DEFINE_ID_CLASS(BasicGroupId, int64_t)
    friend BasicGroupId getId(const td::td_api::basicGroup &group);
    friend BasicGroupId getBasicGroupId(const td::td_api::updateBasicGroupFullInfo &update);
    friend BasicGroupId getBasicGroupId(const td::td_api::chatTypeBasicGroup &chatType);
};

DEFINE_ID_CLASS(SupergroupId, int64_t)
    friend SupergroupId getId(const td::td_api::supergroup &group);
    friend SupergroupId getSupergroupId(const td::td_api::updateSupergroupFullInfo &update);
    friend SupergroupId getSupergroupId(const td::td_api::chatTypeSupergroup &chatType);
};

DEFINE_ID_CLASS(SecretChatId, int32_t)
    friend SecretChatId getId(const td::td_api::secretChat &secretChat);
    friend SecretChatId getSecretChatId(const td::td_api::chatTypeSecret &chatType);
};

DEFINE_ID_CLASS(MessageId, int64_t)
    friend MessageId getId(const td::td_api::message &message);
    friend MessageId getReplyMessageId(const td::td_api::message &message);
    friend MessageId getPollMessageId(const td::td_api::message &message);
    friend MessageId getMessageId(const td::td_api::updateMessageContent &update);
    friend MessageId getMessageId(const td::td_api::updateDeleteMessages &update, unsigned index);
    friend MessageId getMessageId(const td::td_api::updateMessageInteractionInfo &update);
    friend MessageId getMessageId(const td::td_api::updateMessageEdited &update);
    friend MessageId getMessageId(const td::td_api::updateMessageUnreadReactions &update);
    friend MessageId getOldMessageId(const td::td_api::updateMessageSendSucceeded &update);
    friend MessageId getOldMessageId(const td::td_api::updateMessageSendFailed &update);
    friend MessageId getLastReadMessageId(const td::td_api::chat &chat);
    friend MessageId getLastReadMessageId(const td::td_api::updateChatReadInbox &update);
};

#undef DEFINE_ID_CLASS

UserId       getId(const td::td_api::user &user);
ChatId       getId(const td::td_api::chat &chat);
BasicGroupId getId(const td::td_api::basicGroup &group);
SupergroupId getId(const td::td_api::supergroup &group);
SecretChatId getId(const td::td_api::secretChat &secretChat);
MessageId    getId(const td::td_api::message &message);

UserId       getUserId(const td::td_api::chatTypePrivate &privType);
UserId       getUserId(const td::td_api::chatMember &member);
UserId       getUserId(const td::td_api::call &call);
UserId       getSenderUserId(const td::td_api::message &message);
UserId       getSenderUserId(const td::td_api::messageOriginUser &forwardOrigin);
UserId       getUserId(const td::td_api::secretChat &secretChat);
UserId       getUserId(const td::td_api::updateUserFullInfo &update);
UserId       getUserId(const td::td_api::updateUserStatus &update);
UserId       getUserId(const td::td_api::updateChatAction &update);
UserId       getUserId(const td::td_api::importedContacts &contacts, unsigned index);
ChatId       getChatId(const td::td_api::chats &chats, unsigned index);
ChatId       getChatId(const td::td_api::chatInviteLinkInfo &info);
UserId       getUserId(const td::td_api::users &users, unsigned index);
UserId       getUserId(const td::td_api::object_ptr<td::td_api::MessageSender>& sender);

ChatId       getChatId(const td::td_api::updateChatPosition &update);
ChatId       getChatId(const td::td_api::updateChatTitle &update);
ChatId       getChatId(const td::td_api::updateChatMessageAutoDeleteTime &update);
ChatId       getChatId(const td::td_api::updateChatPermissions &update);
ChatId       getChatId(const td::td_api::updateChatActionBar &update);
ChatId       getChatId(const td::td_api::updateChatNotificationSettings &update);
ChatId       getChatId(const td::td_api::messageOriginChannel &forwardOrigin);
ChatId       getChatId(const td::td_api::message &message);
ChatId       getChatId(const td::td_api::updateChatAction &update);
ChatId       getChatId(const td::td_api::updateChatUnreadReactionCount &update);
ChatId       getChatId(const td::td_api::updateChatReadInbox &update);
ChatId       getChatId(const td::td_api::updateChatLastMessage &update);
ChatId       getChatId(const td::td_api::updateMessageContent &update);
ChatId       getChatId(const td::td_api::updateDeleteMessages &update);
ChatId       getChatId(const td::td_api::updateMessageInteractionInfo &update);
ChatId       getChatId(const td::td_api::updateMessageEdited &update);
ChatId       getChatId(const td::td_api::updateMessageUnreadReactions &update);
ChatId       getChatId(const td::td_api::messageSenderChat &sender);
ChatId       getChatId(const td::td_api::messageLinkInfo &info);

BasicGroupId getBasicGroupId(const td::td_api::updateBasicGroupFullInfo &update);
BasicGroupId getBasicGroupId(const td::td_api::chatTypeBasicGroup &chatType);

SupergroupId getSupergroupId(const td::td_api::updateSupergroupFullInfo &update);
SupergroupId getSupergroupId(const td::td_api::chatTypeSupergroup &chatType);

SecretChatId getSecretChatId(const td::td_api::chatTypeSecret &chatType);

MessageId    getReplyMessageId(const td::td_api::message &message);
// The poll an answer was added to or removed from, by such a message
MessageId    getPollMessageId(const td::td_api::message &message);
MessageId    getMessageId(const td::td_api::updateMessageContent &update);
MessageId    getMessageId(const td::td_api::updateDeleteMessages &update, unsigned index);
MessageId    getMessageId(const td::td_api::updateMessageInteractionInfo &update);
MessageId    getMessageId(const td::td_api::updateMessageEdited &update);
MessageId    getMessageId(const td::td_api::updateMessageUnreadReactions &update);
MessageId    getOldMessageId(const td::td_api::updateMessageSendSucceeded &update);
MessageId    getOldMessageId(const td::td_api::updateMessageSendFailed &update);
// Of those received
MessageId    getLastReadMessageId(const td::td_api::chat &chat);
MessageId    getLastReadMessageId(const td::td_api::updateChatReadInbox &update);

namespace std {
    static inline std::string to_string(UserId id) { return to_string(id.value()); }
}

#endif
