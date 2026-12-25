#include "identifiers.h"
#include "buildopt.h"
#include <glib.h>

const UserId       UserId::invalid       = UserId(0);
const ChatId       ChatId::invalid       = ChatId(0);
const BasicGroupId BasicGroupId::invalid = BasicGroupId(0);
const SupergroupId SupergroupId::invalid = SupergroupId(0);
const SecretChatId SecretChatId::invalid = SecretChatId(0);
const MessageId    MessageId::invalid    = MessageId(0);

UserId getId(const td::td_api::user &user)
{
    return UserId(user.id_);
}

ChatId getId(const td::td_api::chat &chat)
{
    return ChatId(chat.id_);
}

BasicGroupId getId(const td::td_api::basicGroup &group)
{
    return BasicGroupId(group.id_);
}

SupergroupId getId(const td::td_api::supergroup &group)
{
    return SupergroupId(group.id_);
}

SecretChatId getId(const td::td_api::secretChat &secretChat)
{
    return SecretChatId(secretChat.id_);
}

MessageId getId(const td::td_api::message &message)
{
    return MessageId(message.id_);
}

UserId getUserId(const td::td_api::chatTypePrivate &privType)
{
    return UserId(privType.user_id_);
}

UserId getUserId(const td::td_api::chatMember &member)
{
    return getUserId(member.member_id_);
}

UserId getUserId(const td::td_api::call &call)
{
    return UserId(call.user_id_);
}

UserId getSenderUserId(const td::td_api::message &message)
{
    return getUserId(message.sender_id_);
}

UserId getSenderUserId(const td::td_api::messageOriginUser &forwardOrigin)
{
    return UserId(forwardOrigin.sender_user_id_);
}

UserId getUserId(const td::td_api::secretChat &secretChat)
{
    return UserId(secretChat.user_id_);
}

UserId getUserId(const td::td_api::updateUserFullInfo &update)
{
    return UserId(update.user_id_);
}

UserId getUserId(const td::td_api::updateUserStatus &update)
{
    return UserId(update.user_id_);
}

UserId getUserId(const td::td_api::updateChatAction &update)
{
    return getUserId(update.sender_id_);
}

UserId getUserId(const td::td_api::importedContacts &contacts, unsigned index)
{
    return UserId(contacts.user_ids_[index]);
}

UserId getUserId(const td::td_api::users &users, unsigned index)
{
    return UserId(users.user_ids_[index]);
}

UserId getUserId(const td::td_api::object_ptr<td::td_api::MessageSender>& sender) {
    if(sender && (sender->get_id() == td::td_api::messageSenderUser::ID)) {
        return UserId(static_cast<const td::td_api::messageSenderUser &>(*sender.get()).user_id_);
    }
    return UserId::invalid;
}

ChatId getChatId(const td::td_api::updateChatPosition &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::updateChatTitle &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::updateChatMessageAutoDeleteTime &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::updateChatPermissions &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::updateChatActionBar &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::updateChatNotificationSettings &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::messageOriginChannel &forwardOrigin)
{
    return ChatId(forwardOrigin.chat_id_);
}

ChatId getChatId(const td::td_api::message &message)
{
    return ChatId(message.chat_id_);
}

ChatId getChatId(const td::td_api::updateChatUnreadReactionCount &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::updateChatReadInbox &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::updateChatAction &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::updateChatLastMessage &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::updateMessageContent &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::updateDeleteMessages &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::updateMessageInteractionInfo &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::updateMessageEdited &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::updateMessageUnreadReactions &update)
{
    return ChatId(update.chat_id_);
}

ChatId getChatId(const td::td_api::messageSenderChat &sender)
{
    return ChatId(sender.chat_id_);
}

ChatId getChatId(const td::td_api::messageLinkInfo &info)
{
    return ChatId(info.chat_id_);
}

BasicGroupId getBasicGroupId(const td::td_api::updateBasicGroupFullInfo &update)
{
    return BasicGroupId(update.basic_group_id_);
}

BasicGroupId getBasicGroupId(const td::td_api::chatTypeBasicGroup &chatType)
{
    return BasicGroupId(chatType.basic_group_id_);
}

SupergroupId getSupergroupId(const td::td_api::updateSupergroupFullInfo &update)
{
    return SupergroupId(update.supergroup_id_);
}

SupergroupId getSupergroupId(const td::td_api::chatTypeSupergroup &chatType)
{
    return SupergroupId(chatType.supergroup_id_);
}

SecretChatId getSecretChatId(const td::td_api::chatTypeSecret &chatType)
{
    return SecretChatId(chatType.secret_chat_id_);
}

MessageId getPollMessageId([[maybe_unused]] const td::td_api::message &message)
{
#if TDLIB_API_POLL_MEDIA
    if (message.content_ && (message.content_->get_id() == td::td_api::messagePollOptionAdded::ID))
        return MessageId(static_cast<const td::td_api::messagePollOptionAdded &>(*message.content_).poll_message_id_);
    if (message.content_ && (message.content_->get_id() == td::td_api::messagePollOptionDeleted::ID))
        return MessageId(static_cast<const td::td_api::messagePollOptionDeleted &>(*message.content_).poll_message_id_);
#endif
    return MessageId(0);
}

MessageId getReplyMessageId(const td::td_api::message &message)
{
    if (message.reply_to_ && message.reply_to_->get_id() == td::td_api::messageReplyToMessage::ID) {
        const auto &reply_to = static_cast<const td::td_api::messageReplyToMessage &>(*message.reply_to_);
        return MessageId(reply_to.message_id_);
    }
    return MessageId(0);
}

MessageId getLastReadMessageId(const td::td_api::chat &chat)
{
    return MessageId(chat.last_read_inbox_message_id_);
}

MessageId getLastReadMessageId(const td::td_api::updateChatReadInbox &update)
{
    return MessageId(update.last_read_inbox_message_id_);
}

MessageId getMessageId(const td::td_api::updateMessageContent &update)
{
    return MessageId(update.message_id_);
}

MessageId getMessageId(const td::td_api::updateDeleteMessages &update, unsigned index)
{
    return MessageId(update.message_ids_[index]);
}

MessageId getMessageId(const td::td_api::updateMessageInteractionInfo &update)
{
    return MessageId(update.message_id_);
}

MessageId getMessageId(const td::td_api::updateMessageEdited &update)
{
    return MessageId(update.message_id_);
}

MessageId getMessageId(const td::td_api::updateMessageUnreadReactions &update)
{
    return MessageId(update.message_id_);
}

MessageId getOldMessageId(const td::td_api::updateMessageSendSucceeded &update)
{
    return MessageId(update.old_message_id_);
}

MessageId getOldMessageId(const td::td_api::updateMessageSendFailed &update)
{
    return MessageId(update.old_message_id_);
}

ChatId getChatId(const td::td_api::chats &chats, unsigned index)
{
    return ChatId(chats.chat_ids_[index]);
}

ChatId getChatId(const td::td_api::chatInviteLinkInfo &info)
{
    return ChatId(info.chat_id_);
}
