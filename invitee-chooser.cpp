#include "invitee-chooser.h"
#include "format.h"
#include "pidgin-ui.h"
#include "translate.h"

void chooseInvitees(PurpleAccount *account, const std::string &groupName, const std::string &typed,
                    const std::vector<Invitee> &found, const std::string &noneFound, bool loose,
                    InviteesChosen chosen, InviteRefused refused)
{
    if (found.empty()) {
        refused(noneFound);
        return;
    }
    if ((found.size() == 1) && !loose) {
        chosen({0});
        return;
    }
    std::vector<ListItem> items;
    for (const Invitee &invitee: found) {
        ListItem item;
        item.label   = invitee.label;
        item.details = invitee.details;
        item.account = account;
        items.push_back(std::move(item));
    }
    // TRANSLATOR: Dialog title, argument is the group's name
    std::string title = formatMessage(_("Add to {}"), groupName);
    std::string prompt = (found.size() == 1) ?
                         // TRANSLATOR: Dialog text, over the one person found by what was typed, but not a contact saved by that name, to add to a group. Argument is what was typed.
                         formatMessage(_("No contact is saved as \"{}\" exactly: add this one?"), typed) :
                         // TRANSLATOR: Dialog text, over a list of people found by what was typed as a name, to add to a group. Argument is what was typed.
                         formatMessage(_("More than one person goes by \"{}\": whom to add?"), typed);
    if (chooseFromList(title, prompt, items, [chosen](const std::vector<int> &indices) {
            std::vector<size_t> picked;
            for (int index: indices)
                if (index >= 0)
                    picked.push_back(size_t(index));
            if (!picked.empty())
                chosen(picked);
        }))
        return;
    refused((found.size() == 1) ?
            // TRANSLATOR: Error message, argument is a name no contact is saved by, though someone was found by it, or by a name like it
            formatMessage(_("No contact is saved with exactly the name '{}'"), typed) :
            // TRANSLATOR: Error message, argument is a name several people go by
            formatMessage(_("More than one user known with name '{}'"), typed));
}
