#ifndef _ACCOUNT_REMOVAL_H
#define _ACCOUNT_REMOVAL_H

#include <purple.h>
#include <string>

// An account being deleted, while it is still there: what is kept of it on disk is found, and a
// dialog offers to delete each kind of it, none ticked. Nothing is deleted unless ticked, and what
// is answered is done after the account is gone, by what was found now.
// databaseDirectory: TDLib's folder of the account
void offerToDeleteAccountData(PurpleAccount *account, const std::string &databaseDirectory, void *handle);

#endif
