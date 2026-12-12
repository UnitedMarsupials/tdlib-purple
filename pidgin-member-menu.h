#ifndef _PIDGIN_MEMBER_MENU_H
#define _PIDGIN_MEMBER_MENU_H

#include <purple.h>

// In Pidgin, the menu of a group's member, right-clicked in the list of members, has "Mute", whose
// items mute the member, or their mentions of the user, everywhere or in that group, as
// member-mute.h keeps it. Looked up at run time, as the rest of Pidgin's; without Pidgin, nothing
// is done. As purple-gowhatsapp's pidgin_member_menu.c, for a library both plugins may share.
void pidginMemberMenuLoad(PurplePlugin *plugin);
void pidginMemberMenuUnload();

#endif
