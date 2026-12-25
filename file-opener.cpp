#include "file-opener.h"
#include "config.h"
#include "format.h"
#include "pidgin-ui.h"
#include "receiving.h"
#include "translate.h"
#include <glib/gstdio.h>
#include <memory>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

static std::string g_opener;
static unsigned    g_openersEnded = 0;
static bool        g_filesTakenForThere = false;

unsigned getOpenersEnded()
{
    return g_openersEnded;
}

void setFileOpener(const std::string &program)
{
    g_opener = program;
}

bool isFileThere(const std::string &path)
{
    return g_filesTakenForThere || g_file_test(path.c_str(), G_FILE_TEST_EXISTS);
}

void setFilesTakenForThere(bool taken)
{
    g_filesTakenForThere = taken;
}

#ifndef _WIN32
namespace {

struct Opening {
    std::string program;
    int         errors;   // what it writes to its standard error, read from the start
    OpenEnded   ended;
};

// Its standard error, a file of its own: not a pipe, which a viewer it starts would inherit, and be
// killed by writing to once it is no longer read
void redirectErrors(gpointer data)
{
    int fd = open(static_cast<const char *>(data), O_WRONLY | O_APPEND);
    if (fd >= 0) {
        dup2(fd, STDERR_FILENO);
        close(fd);
    }
}

// The start of what it wrote, as much as a line in the conversation holds
std::string readErrors(int fd)
{
    char    buffer[512];
    ssize_t size = pread(fd, buffer, sizeof(buffer), 0);
    if (size <= 0)
        return std::string();
    const gchar *end = nullptr;
    g_utf8_validate(buffer, size, &end);
    std::string text(buffer, end - buffer);
    while (!text.empty() && g_ascii_isspace(text.back()))
        text.pop_back();
    if ((end - buffer) < size || size == ssize_t(sizeof(buffer)))
        text += "…";
    return text;
}

void openerExited(GPid pid, gint status, gpointer data)
{
    std::unique_ptr<Opening> opening(static_cast<Opening *>(data));
    g_spawn_close_pid(pid);
    g_openersEnded++;
    if (WIFEXITED(status) && (WEXITSTATUS(status) == 0)) {
        close(opening->errors);
        opening->ended(std::string());
        return;
    }
    std::string errors = readErrors(opening->errors);
    close(opening->errors);
    std::string reason =
        WIFEXITED(status) ?
        // TRANSLATOR: In-chat error message, the reason in "Could not open {0}: {1}". Arguments are a program, as "xdg-open", and its exit code.
        formatMessage(_("{0} failed with exit code {1}"), {opening->program, std::to_string(WEXITSTATUS(status))}) :
        // TRANSLATOR: In-chat error message, the reason in "Could not open {0}: {1}". Arguments are a program, as "xdg-open", and a signal's number.
        formatMessage(_("{0} was killed by signal {1}"),
                      {opening->program, std::to_string(WIFSIGNALED(status) ? WTERMSIG(status) : 0)});
    if (!errors.empty())
        reason += ": " + errors;
    purple_debug_warning(config::pluginId, "Opener %s: %s\n", opening->program.c_str(), reason.c_str());
    opening->ended(reason);
}

} // namespace
#endif

void openLocalFile(PurpleConnection *gc, const std::string &path, OpenEnded ended)
{
    std::string uri = makeFileUri(path);
#ifndef _WIN32
    // Only where the desktop is this computer's, as Pidgin's is; not where the front-end passes the
    // link on to someone elsewhere, as bitlbee does
    std::string program = g_opener;
    if (program.empty() && pidginUiFound()) {
        gchar *found = g_find_program_in_path("xdg-open");
        if (found)
            program = "xdg-open";
        g_free(found);
    }
    gchar *errorsPath = nullptr;
    int    errors     = program.empty() ? -1 : g_file_open_tmp("tdlib-purple-opener-XXXXXX", &errorsPath, nullptr);
    if (errors >= 0) {
        gchar  *argv[] = {const_cast<gchar *>(program.c_str()), const_cast<gchar *>(uri.c_str()), nullptr};
        GPid    pid;
        GError *error   = nullptr;
        bool    started = g_spawn_async(nullptr, argv, nullptr,
                                        GSpawnFlags(G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD |
                                                    G_SPAWN_STDOUT_TO_DEV_NULL),
                                        redirectErrors, errorsPath, &pid, &error);
        // Gone once the opener, and whatever it starts, are done with it
        g_unlink(errorsPath);
        g_free(errorsPath);
        if (started) {
            purple_debug_misc(config::pluginId, "Opening %s with %s\n", uri.c_str(), program.c_str());
            g_child_watch_add(pid, openerExited, new Opening{program, errors, std::move(ended)});
            return;
        }
        close(errors);
        // TRANSLATOR: In-chat error message, the reason in "Could not open {0}: {1}". Arguments are a program, as "xdg-open", and why it could not be run.
        std::string reason = formatMessage(_("{0} could not be run: {1}"), {program, error->message});
        g_error_free(error);
        ended(reason);
        return;
    }
#endif
    purple_debug_misc(config::pluginId, "Opening %s\n", uri.c_str());
    purple_notify_uri(gc, uri.c_str());
}
