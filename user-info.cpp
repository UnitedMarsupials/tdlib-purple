#include "user-info.h"
#include "client-utils.h"
#include "config.h"
#include "format.h"
#include "receiving.h"
#include "sticker.h"
#include "translate.h"
#include <ctime>

std::string getLastOnline(const td::td_api::UserStatus &status)
{
    switch (status.get_id()) {
        case td::td_api::userStatusOnline::ID:
            // TRANSLATOR: Buddy infobox, value for "last online"
            return _("now");
        case td::td_api::userStatusOffline::ID: {
            const td::td_api::userStatusOffline &offline = static_cast<const td::td_api::userStatusOffline &>(status);
            time_t    timestamp = offline.was_online_;
            struct tm local;
            return localtime_r(&timestamp, &local) ? purple_date_format_long(&local) : "";
        }
        case td::td_api::userStatusRecently::ID:
            // TRANSLATOR: Buddy infobox, value for "last online"
            return _("recently");
        case td::td_api::userStatusLastWeek::ID:
            // TRANSLATOR: Buddy infobox, value for "last online"
            return _("last week");
        case td::td_api::userStatusLastMonth::ID:
            // TRANSLATOR: Buddy infobox, value for "last online"
            return _("last month");
    }

    return "";
}

const td::td_api::file *getLargestPhoto(const td::td_api::chatPhoto &photo)
{
    const td::td_api::photoSize *largest = nullptr;
    for (const auto &size: photo.sizes_)
        if (size && size->photo_ && (!largest || (size->width_ > largest->width_)))
            largest = size.get();
    return largest ? largest->photo_.get() : nullptr;
}

// The small picture Pidgin keeps as the buddy's icon, named in blist.xml; else TDLib's, if it has
// it already. Read into the image store, for the info window to show.
static int readUserIcon(PurpleAccount *account, const td::td_api::user &user)
{
    std::string  path;
    PurpleBuddy *buddy = purple_find_buddy(account, getPurpleBuddyName(user).c_str());
    const char  *icon  = buddy ? purple_blist_node_get_string(PURPLE_BLIST_NODE(buddy), "buddy_icon") : nullptr;
    if (icon) {
        gchar *iconPath = g_build_filename(purple_buddy_icons_get_cache_dir(), icon, nullptr);
        path = iconPath;
        g_free(iconPath);
    }
    const td::td_api::file *small = user.profile_photo_ ? user.profile_photo_->small_.get() : nullptr;
    if ((path.empty() || !g_file_test(path.c_str(), G_FILE_TEST_IS_REGULAR)) &&
        small && small->local_ && small->local_->is_downloading_completed_)
        path = small->local_->path_;
    gchar *data = nullptr;
    gsize  size = 0;
    if (path.empty() || !g_file_get_contents(path.c_str(), &data, &size, nullptr))
        return 0;
    return purple_imgstore_add_with_id(data, size, path.c_str());
}

// A link to a profile photo at its full size: what it is, and how much, if known
static std::string makeUserPhotoAnchor(PurpleAccount *account, UserId userId, int64_t photoId,
                                       const td::td_api::file *photo, const std::string &what)
{
    int64_t     bytes = photo ? (photo->size_ ? photo->size_ : photo->expected_size_) : 0;
    std::string label = what;
    if (bytes > 0) {
        char *units = purple_str_size_to_units(bytes);
        label += ", ";
        label += units;
        g_free(units);
    }
    return "<a href=\"" + makeUserPhotoLink(account, userId, photoId) + "\">" + escapeForDisplay(label) + "</a>";
}

// The user's profile photo, small, over a link to it at its full size, as the phone app opens it
// when tapped; then links to their earlier ones, which it pages through, as Telegram keeps them.
// Each is downloaded only when clicked, and not if TDLib has it still.
static void addUserPhotos(PurpleNotifyUserInfo *info, PurpleAccount *account, const td::td_api::user &user,
                          const td::td_api::chatPhotos *photos, std::vector<int> &imageIds)
{
    const td::td_api::profilePhoto *current = user.profile_photo_.get();
    std::string html;
    // The one shown, even if they change it while the window is open
    std::string link = (current && current->big_ && messageLinksEnabled()) ?
                       makeUserPhotoLink(account, getId(user), current->id_) : std::string();
    int         imageId = (current && canShowImages()) ? readUserIcon(account, user) : 0;
    if (imageId) {
        // Clicked, the picture opens at its full size, as the link under it does
        imageIds.push_back(imageId);
        html = makeInlineImageText(imageId, false);
        if (!link.empty())
            html = "<a href=\"" + link + "\">" + html + "</a>";
    }
    if (!link.empty())
        html += (html.empty() ? "" : "<br>") +
                // TRANSLATOR: Link under a contact's picture, in their information, to the picture at its full size. Its size follows, as in "Full size, 120 KiB".
                makeUserPhotoAnchor(account, getId(user), current->id_, current->big_.get(), _("Full size"));
    if (!html.empty())
        purple_notify_user_info_add_pair(info, nullptr, html.c_str());

    std::string earlier;
    for (size_t i = 0; photos && messageLinksEnabled() && (i < photos->photos_.size()); i++) {
        const td::td_api::chatPhoto *photo = photos->photos_[i].get();
        if (!photo || (current && (photo->id_ == current->id_)))
            continue;
        time_t    added = photo->added_date_;
        struct tm local;
        std::string date = localtime_r(&added, &local) ? purple_date_format_long(&local) : "";
        earlier += (earlier.empty() ? "" : "<br>") +
                   makeUserPhotoAnchor(account, getId(user), photo->id_, getLargestPhoto(*photo), date);
    }
    if (!earlier.empty())
        // TRANSLATOR: Buddy infobox, key, before links to the pictures a contact had before, by their dates.
        purple_notify_user_info_add_pair(info, _("Earlier pictures"), earlier.c_str());
}

void addUserInfo(PurpleNotifyUserInfo *info, PurpleAccount *account, const td::td_api::user &user,
                 const td::td_api::chatPhotos *photos, std::vector<int> &imageIds)
{
    addUserPhotos(info, account, user, photos, imageIds);
    // TRANSLATOR: Buddy infobox, key
    purple_notify_user_info_add_pair(info, _("First name"), user.first_name_.c_str());
    // TRANSLATOR: Buddy infobox, key
    purple_notify_user_info_add_pair(info, _("Last name"), user.last_name_.c_str());
    // Username field was removed in newer tdlib versions
    if (!user.phone_number_.empty()) {
        // TRANSLATOR: Buddy infobox, key
        purple_notify_user_info_add_pair(info, _("Phone number"), user.phone_number_.c_str());
    }
    if (user.status_) {
        std::string lastOnline = getLastOnline(*user.status_);
        if (!lastOnline.empty()) {
            // TRANSLATOR: Buddy infobox, key
            purple_notify_user_info_add_pair(info, _("Last online"), lastOnline.c_str());
        }
    }
    std::string username = getPurpleBuddyName(user);
    // TRANSLATOR: Buddy infobox, key
    purple_notify_user_info_add_pair(info, _("Internal id"), username.c_str());
}
