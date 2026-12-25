#ifndef _INVITEE_CHOOSER_H
#define _INVITEE_CHOOSER_H

// Whom to add to a group, of those the protocol found by what was typed into Pidgin's Invite
// dialog: knowing nothing of the protocol, for a library both plugins may share. Pidgin's dialog
// takes a name only; the protocol looks for whoever goes by it, as it can, and hands them here.

#include <purple.h>
#include <functional>
#include <string>
#include <vector>

struct Invitee {
    std::string label;   // the person's name
    std::string details; // what tells people of one name apart, such as a @username or phone number
};

// Told the index of each of those found to add
using InviteesChosen = std::function<void(const std::vector<size_t> &indices)>;
// Told why nobody is added, for the group's tab
using InviteRefused  = std::function<void(const std::string &reason)>;

// One found is added at once, if found by what was typed exactly, and it is no name they gave
// themselves; of several, or one found otherwise (loose), those picked from a list, in Pidgin. With none, the reason given for that
// is told, the protocol's own: what it can find people by. With no list to pick from, without
// Pidgin, that more than one goes by the name, or no contact by it exactly.
void chooseInvitees(PurpleAccount *account, const std::string &groupName, const std::string &typed,
                    const std::vector<Invitee> &found, const std::string &noneFound, bool loose,
                    InviteesChosen chosen, InviteRefused refused);

#endif
