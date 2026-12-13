#ifndef _PIDGIN_TRAY_H
#define _PIDGIN_TRAY_H

#include <purple.h>

// A group's new messages alert Pidgin's tray icon, as a buddy's do, and a click on the icon opens
// the group's tab: Pidgin itself counts a chat's messages there only when they name the user. Not
// for a group whose sounds are off, as they are for one muted in Telegram's apps unless set
// otherwise in Pidgin. Looked up at run time, as the rest of Pidgin's; without Pidgin, nothing is
// done.

// Whether the chat of that name, as its conversation has it, is muted in Telegram's apps
using ChatMutedFunction = bool (*)(PurpleAccount *account, const char *chatName);

void pidginTrayLoad(PurplePlugin *plugin, ChatMutedFunction chatMuted);
void pidginTrayUnload();

#endif
