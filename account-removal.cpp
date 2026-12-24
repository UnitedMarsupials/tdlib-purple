#include "account-removal.h"
#include "live-route.h"
#include "receiving.h"
#include "format.h"
#include "translate.h"
#include <glib/gstdio.h>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <memory>
#include <vector>

namespace {

// What is found of one kind: the files, then the folders, each after what is in it, to be removed
// in that order
struct Found {
    std::vector<std::string> files;
    std::vector<std::string> folders;
    guint64                  size = 0;
};

enum class Kind {
    Logs,
    Media,
    Files,
    Database,
    Count
};

const char *const KindIds[] = {"logs", "media", "files", "database"};

// TDLib's folders of pictures, videos and voice messages; any other of its folders holds files of
// other kinds
const char *const MediaFolders[] = {"photos", "videos", "voice", "video_notes", "animations", "stickers",
                                    "thumbnails", "profile_photos", "wallpapers", "secret_thumbnails"};

// What is not a folder is taken as a file, a link too: removed, what it points to is left alone
void findAll(const std::string &path, Found &found)
{
    GStatBuf status;
    if (g_lstat(path.c_str(), &status) != 0)
        return;
    if (!S_ISDIR(status.st_mode)) {
        found.files.push_back(path);
        if (S_ISREG(status.st_mode))
            found.size += status.st_size;
        return;
    }
    GDir *dir = g_dir_open(path.c_str(), 0, nullptr);
    if (!dir)
        return;
    while (const char *name = g_dir_read_name(dir))
        findAll(path + G_DIR_SEPARATOR_S + name, found);
    g_dir_close(dir);
    found.folders.push_back(path);
}

struct RemovalPlan {
    std::string logsDirectory;
    std::string databaseDirectory;
    Found       kinds[size_t(Kind::Count)];
};

// A folder of its own, not a link to one elsewhere, which may hold more than this account's
bool isOwnFolder(const std::string &path)
{
    GStatBuf status;
    return !path.empty() && (g_lstat(path.c_str(), &status) == 0) && S_ISDIR(status.st_mode);
}

void findData(RemovalPlan &plan)
{
    if (isOwnFolder(plan.logsDirectory))
        findAll(plan.logsDirectory, plan.kinds[size_t(Kind::Logs)]);
    if (!isOwnFolder(plan.databaseDirectory))
        return;
    GDir *dir = g_dir_open(plan.databaseDirectory.c_str(), 0, nullptr);
    if (!dir)
        return;
    while (const char *name = g_dir_read_name(dir)) {
        std::string path = plan.databaseDirectory + G_DIR_SEPARATOR_S + name;
        Kind        kind = Kind::Database;
        // Live locations' routes, kept where the conversation's history is: with the chat logs
        if (!strcmp(name, "live-locations"))
            kind = Kind::Logs;
        else if (g_file_test(path.c_str(), G_FILE_TEST_IS_DIR) && !g_file_test(path.c_str(), G_FILE_TEST_IS_SYMLINK))
            kind = (std::find_if(std::begin(MediaFolders), std::end(MediaFolders), [name](const char *media) {
                       return !strcmp(media, name);
                   }) != std::end(MediaFolders))
                       ? Kind::Media
                       : Kind::Files;
        findAll(path, plan.kinds[size_t(kind)]);
    }
    g_dir_close(dir);
}

std::string formatSize(guint64 size)
{
    char       *text = g_format_size(size);
    std::string result(text);
    g_free(text);
    return result;
}

std::string getKindLabel(Kind kind, guint64 size)
{
    switch (kind) {
    case Kind::Logs:
        // TRANSLATOR: Check box of the dialog offered as a Telegram account is deleted. Argument is how much there is, as "1.2 MB".
        return formatMessage(_("Chat logs ({})"), formatSize(size));
    case Kind::Media:
        // TRANSLATOR: Check box of the dialog offered as a Telegram account is deleted. Argument is how much there is, as "1.2 MB".
        return formatMessage(_("Downloaded pictures, videos and voice messages ({})"), formatSize(size));
    case Kind::Files:
        // TRANSLATOR: Check box of the dialog offered as a Telegram account is deleted. Argument is how much there is, as "1.2 MB".
        return formatMessage(_("Downloaded documents and other files ({})"), formatSize(size));
    case Kind::Database:
    case Kind::Count:
        break;
    }
    // TRANSLATOR: Check box of the dialog offered as a Telegram account is deleted. Argument is how much there is, as "1.2 MB".
    return formatMessage(_("Telegram's database of the account: its messages, contacts and sign-in ({})"),
                         formatSize(size));
}

void dataKept(void *data, PurpleRequestFields *)
{
    delete static_cast<RemovalPlan *>(data);
}

void deleteData(void *data, PurpleRequestFields *fields)
{
    std::unique_ptr<RemovalPlan> plan(static_cast<RemovalPlan *>(data));
    std::vector<std::string>     failures;
    guint64                      freed = 0;
    bool                         any   = false;
    for (size_t kind = 0; kind < size_t(Kind::Count); kind++) {
        const Found &found = plan->kinds[kind];
        if (found.files.empty() && found.folders.empty())
            continue;
        if (!purple_request_fields_get_bool(fields, KindIds[kind]))
            continue;
        any = true;
        for (const std::string &file: found.files)
            if (g_remove(file.c_str()) != 0)
                failures.push_back(file + ": " + g_strerror(errno));
        // A folder left with what is not deleted stays, quietly
        for (const std::string &folder: found.folders)
            g_rmdir(folder.c_str());
        if (failures.empty())
            freed += found.size;
    }
    if (!any)
        return;
    // Emptied of everything, the folders go too
    g_rmdir(plan->databaseDirectory.c_str());
    g_rmdir(plan->logsDirectory.c_str());

    if (failures.empty()) {
        // TRANSLATOR: Information dialog, title, after deleting a Telegram account's data.
        purple_notify_message(nullptr, PURPLE_NOTIFY_MSG_INFO, _("Account deleted"),
                              // TRANSLATOR: Information dialog, primary content, after deleting a Telegram account's data. Argument is how much, as "1.2 MB".
                              formatMessage(_("Deleted, {} freed."), formatSize(freed)).c_str(), nullptr, nullptr,
                              nullptr);
        return;
    }
    std::string list;
    for (size_t i = 0; (i < failures.size()) && (i < 10); i++)
        list += failures[i] + "\n";
    if (failures.size() > 10)
        list += "…\n";
    // TRANSLATOR: Error dialog, title, after deleting a Telegram account's data.
    purple_notify_message(nullptr, PURPLE_NOTIFY_MSG_ERROR, _("Account deleted"),
                          // TRANSLATOR: Error dialog, primary content, after deleting a Telegram account's data. Argument is how many files.
                          formatMessage(_("Not all was deleted: {} files are left."),
                                        std::to_string(failures.size())).c_str(),
                          list.c_str(), nullptr, nullptr);
}

} // namespace

void offerToDeleteAccountData(PurpleAccount *account, const std::string &databaseDirectory, void *handle)
{
    // The account's live locations' ways are charted no more, whatever of them is kept: a page given
    // one's address is not shown what an account added again under the same name is told. The
    // account's alone, not another's whose folder's name begins the same.
    forgetLiveTracks(databaseDirectory + G_DIR_SEPARATOR_S);
    auto *plan = new RemovalPlan;
    // Any conversation's log folder is in the account's, as libpurple names them
    char *conversationLogs  = purple_log_get_log_dir(PURPLE_LOG_IM, "-", account);
    char *logs              = conversationLogs ? g_path_get_dirname(conversationLogs) : nullptr;
    plan->logsDirectory     = logs ? logs : "";
    plan->databaseDirectory = databaseDirectory;
    g_free(logs);
    g_free(conversationLogs);
    findData(*plan);

    PurpleRequestFields     *fields = purple_request_fields_new();
    PurpleRequestFieldGroup *group  = purple_request_field_group_new(nullptr);
    bool                     any    = false;
    for (size_t kind = 0; kind < size_t(Kind::Count); kind++) {
        const Found &found = plan->kinds[kind];
        if (found.files.empty())
            continue;
        any = true;
        purple_request_field_group_add_field(
            group, purple_request_field_bool_new(KindIds[kind], getKindLabel(Kind(kind), found.size).c_str(), FALSE));
    }
    purple_request_fields_add_group(fields, group);
    if (!any) {
        purple_request_fields_destroy(fields);
        delete plan;
        return;
    }

    std::string accountName = purple_account_get_username(account);
    // TRANSLATOR: Dialog offered as a Telegram account is deleted, primary content. Argument is the account's name, as its phone number.
    std::string primary = formatMessage(_("Delete what is kept of {} on this computer?"), accountName);
    std::string secondary =
        // TRANSLATOR: Dialog offered as a Telegram account is deleted, secondary content. Arguments are the full paths of two folders: the account's data, and its chat logs.
        formatMessage(_("Only what is ticked is deleted. All but the chat logs is in {0}, live locations' routes "
                        "too, which are kept with the chat logs: deleting that folder wipes it all out at once. "
                        "The chat logs are in {1}. A log shows its pictures from the downloaded ones, unless it "
                        "was told to keep copies of its own: those deleted, a log kept is left without them. This "
                        "computer also stays among the account's active sessions in Telegram until it is ended "
                        "there, as from the phone."),
                      {plan->databaseDirectory, plan->logsDirectory});
    // TRANSLATOR: Dialog offered as a Telegram account is deleted, title.
    purple_request_fields(handle, _("Account deleted"), primary.c_str(), secondary.c_str(), fields,
                          // TRANSLATOR: Dialog offered as a Telegram account is deleted, alternative is "_Keep". The underscore marks accelerator keys, they must be different!
                          _("_Delete"), G_CALLBACK(deleteData),
                          // TRANSLATOR: Dialog offered as a Telegram account is deleted, alternative is "_Delete". The underscore marks accelerator keys, they must be different!
                          _("_Keep"), G_CALLBACK(dataKept), nullptr, nullptr, nullptr, plan);
}
