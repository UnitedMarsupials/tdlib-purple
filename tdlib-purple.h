#ifndef _TDLIB_PURPLE_H
#define _TDLIB_PURPLE_H

#include "pidgin-link-progress.h"
#include "transceiver.h"
#include <purple.h>

extern "C" {
    gboolean purple_init_plugin(PurplePlugin *plugin);
};
void tgprpl_set_test_backend(ITransceiverBackend *backend);
void tgprpl_set_single_thread();
// What clicking a tdlib:// link does; public for the tests
// What becomes of the file it is to, if any, is said by the progress
void tgprpl_open_message_link(const char *link, const LinkProgressRef &progress = nullptr);
// Whether the chat of that name is muted in Telegram's apps, which its sounds in Pidgin follow;
// public for the tests
bool tgprpl_chat_muted(PurpleAccount *account, const char *chatName);

#endif
