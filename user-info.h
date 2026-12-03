#ifndef _USER_INFO_H
#define _USER_INFO_H

#include <td/telegram/td_api.h>
#include <purple.h>
#include <string>
#include <vector>

// When the user was last online, as far as they let it be known; empty if not at all
std::string getLastOnline(const td::td_api::UserStatus &status);

// The largest size of a profile photo
const td::td_api::file *getLargestPhoto(const td::td_api::chatPhoto &photo);

// What is known of the user, as "Get Info" lists it: their pictures, current and earlier, if the
// earlier are given, then their names, number and the rest. The ids of the pictures put in the
// image store are added, for the caller to let go once the information is shown.
void addUserInfo(PurpleNotifyUserInfo *info, PurpleAccount *account, const td::td_api::user &user,
                 const td::td_api::chatPhotos *photos, std::vector<int> &imageIds);

#endif
