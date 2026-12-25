#include "thumbnail.h"
#include <gtest/gtest.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <sys/types.h>
#include <string>

// Thumbnailers as freedesktop.org registers them, for the type of a file without one kept for it
class ThumbnailTest: public testing::Test {
protected:
    std::string directory;
    std::string thumbnailers;
    std::string file;

    void SetUp() override
    {
        gchar *dir = g_dir_make_tmp("thumbnail-test-XXXXXX", nullptr);
        ASSERT_NE(nullptr, dir);
        directory = dir;
        g_free(dir);
        thumbnailers = directory + "/thumbnailers";
        g_mkdir(thumbnailers.c_str(), 0755);
        file = directory + "/notes.txt";
        ASSERT_TRUE(g_file_set_contents(file.c_str(), "Notes\n", -1, nullptr));
        setThumbnailerDirectories({directory + "/none", thumbnailers});
    }

    void TearDown() override
    {
        setThumbnailerDirectories({});
        GDir *dir = g_dir_open(thumbnailers.c_str(), 0, nullptr);
        while (const gchar *name = dir ? g_dir_read_name(dir) : nullptr)
            g_unlink((thumbnailers + "/" + name).c_str());
        if (dir)
            g_dir_close(dir);
        g_rmdir(thumbnailers.c_str());
        g_unlink(file.c_str());
        g_rmdir(directory.c_str());
    }

    void addThumbnailer(const std::string &name, const std::string &entry)
    {
        std::string path = thumbnailers + "/" + name + ".thumbnailer";
        ASSERT_TRUE(g_file_set_contents(path.c_str(), ("[Thumbnailer Entry]\n" + entry).c_str(), -1, nullptr));
    }

    // What the thumbnailer made, read before it goes, or nothing
    std::string find(const std::string &mimeType)
    {
        bool        told = false;
        std::string content;
        findThumbnail(file, mimeType, 85, [&](const std::string &png) {
            told = true;
            gchar *data = nullptr;
            if (!png.empty() && g_file_get_contents(png.c_str(), &data, nullptr, nullptr))
                content = data;
            g_free(data);
        });
        for (int i = 0; !told && (i < 1000); i++)
            g_main_context_iteration(nullptr, TRUE);
        EXPECT_TRUE(told);
        return content;
    }
};

TEST_F(ThumbnailTest, MadeByThumbnailer)
{
    // Of another type, and one whose program is not there, first
    addThumbnailer("a-other", "Exec=cp %i %o\nMimeType=image/png;\n");
    addThumbnailer("b-missing", "TryExec=no-such-thumbnailer\nExec=no-such-thumbnailer %i %o\nMimeType=text/plain;\n");
    addThumbnailer("c-copying", "TryExec=cp\nExec=sh -c 'echo %s >> %o; cat %i >> %o'\nMimeType=text/x-foo;text/plain;\n");
    EXPECT_EQ("85\nNotes\n", find("text/plain"));
}

TEST_F(ThumbnailTest, NoThumbnailer)
{
    addThumbnailer("failing", "Exec=false %i %o\nMimeType=text/plain;\n");
    EXPECT_EQ("", find("text/plain"));
    EXPECT_EQ("", find("application/pdf"));
}

// One taking too long is given up on: told once, at once, that there is none, and not again as it
// is stopped
TEST_F(ThumbnailTest, TakesTooLong)
{
    // It says which process it is, for its end to be seen
    addThumbnailer("slow", "Exec=sh -c 'trap \"\" TERM; echo $$ > \"$0\".pid; exec sleep 30' %i\nMimeType=text/plain;\n");
    setThumbnailerTimeout(100);
    int         told = 0;
    std::string png  = "unset";
    gint64      start = g_get_monotonic_time();
    findThumbnail(file, "text/plain", 85, [&](const std::string &made) {
        told++;
        png = made;
    });
    for (int i = 0; !told && (i < 1000); i++)
        g_main_context_iteration(nullptr, TRUE);
    EXPECT_EQ(1, told);
    EXPECT_EQ("", png);
    EXPECT_LT(g_get_monotonic_time() - start, 5 * G_USEC_PER_SEC);

    // Its end, once killed and waited for, tells no one
    const std::string pidFile = file + ".pid";
    gchar            *content = nullptr;
    ASSERT_TRUE(g_file_get_contents(pidFile.c_str(), &content, nullptr, nullptr));
    const pid_t pid = pid_t(g_ascii_strtoll(content, nullptr, 10));
    g_free(content);
    g_remove(pidFile.c_str());
    ASSERT_LT(1, pid);
    const gint64 until = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
    while (!kill(pid, 0) && (g_get_monotonic_time() < until)) {
        g_main_context_iteration(nullptr, FALSE);
        g_usleep(1000);
    }
    EXPECT_NE(0, kill(pid, 0));
    EXPECT_EQ(1, told);
    setThumbnailerTimeout(0);
}
