#include "fixture.h"
#include "libpurple-mock.h"
#include "buildopt.h"
#include "receiving.h"
#include "td-client.h"
#include "client-utils.h"
#include "config.h"
#include "thumbnail.h"
#include <glib/gstdio.h>

// A picture, as files go as one by their content, and a thumbnailer for it, which copies it, and
// makes no JPEG of it, but tells which file it was to be: while the object lives
class FakeThumbnails {
public:
    std::string directory;
    std::string picture;
    std::string jpeg;

    FakeThumbnails()
    {
        static const char png[] = "\x89PNG\r\n\x1a\n\0\0\0\rIHDR";
        gchar *dir = g_dir_make_tmp("sent-thumbnail-XXXXXX", nullptr);
        directory = dir ? dir : "";
        g_free(dir);
        picture = directory + "/photo.png";
        g_file_set_contents(picture.c_str(), png, sizeof(png) - 1, nullptr);
        g_mkdir((directory + "/thumbnailers").c_str(), 0755);
        g_file_set_contents((directory + "/thumbnailers/copy.thumbnailer").c_str(),
                            "[Thumbnailer Entry]\nExec=cp %i %o\nMimeType=image/png;\n", -1, nullptr);
        setThumbnailerDirectories({directory + "/thumbnailers"});
        setThumbnailConverter([this](const std::string &found, unsigned size, const std::string &made,
                                     int &width, int &height) {
            EXPECT_EQ(320u, size);
            EXPECT_TRUE(g_file_test(found.c_str(), G_FILE_TEST_IS_REGULAR));
            jpeg   = made;
            width  = 32;
            height = 24;
            return g_file_set_contents(made.c_str(), "JPEG", -1, nullptr) != FALSE;
        });
        m_done = getSentThumbnailsDone();
    }

    ~FakeThumbnails()
    {
        setThumbnailConverter(nullptr);
        setThumbnailerDirectories({});
        g_unlink((directory + "/thumbnailers/copy.thumbnailer").c_str());
        g_rmdir((directory + "/thumbnailers").c_str());
        g_unlink(picture.c_str());
        g_rmdir(directory.c_str());
    }

    // The thumbnailer run, and so the thumbnail made
    void wait()
    {
        for (int i = 0; (getSentThumbnailsDone() == m_done) && (i < 1000); i++)
            g_main_context_iteration(nullptr, TRUE);
        ASSERT_NE(m_done, getSentThumbnailsDone());
        m_done = getSentThumbnailsDone();
    }

    object_ptr<inputThumbnail> expected() const
    {
        auto result        = make_object<inputThumbnail>();
        result->thumbnail_ = make_object<inputFileLocal>(jpeg);
        result->width_     = 32;
        result->height_    = 24;
        return result;
    }
private:
    unsigned m_done;
};

class FileTransferTest: public CommTest {
protected:
    // Sends the file to the first contact by file transfer, uploaded as the type given, and checks
    // the message it goes in once uploaded; the request of that
    uint64_t sendFile(const std::string &path, object_ptr<FileType> uploadedAs,
                      object_ptr<InputMessageContent> message);
    // A document, as /path
    uint64_t sendDocument()
    {
        return sendFile(PATH, make_object<fileTypeDocument>(),
                        makeInputMessageDocument(make_object<inputFileId>(1234), nullptr, false,
                                                 make_object<formattedText>()));
    }
    // The message of that request made and sent, as TDLib does it: the transfer is done
    void confirmSent(uint64_t sending, const std::string &path, size_t size = 10000)
    {
        tgl.reply(sending, makeMessage(10, selfId, chatIds[0], true, 1, makeTextMessage("")));
        tgl.update(makeUpdateMessageSendSucceeded(
            makeMessage(20, selfId, chatIds[0], true, 1, makeTextMessage("")), 10));
        prpl.verifyEvents(XferCompletedEvent(path, TRUE, size), XferEndEvent(path));
    }
    static constexpr const char *PATH = "/path";
};

uint64_t FileTransferTest::sendFile(const std::string &path, object_ptr<FileType> uploadedAs,
                                    object_ptr<InputMessageContent> message)
{
    const int32_t fileId = 1234;
    setFakeFileSize(path.c_str(), 10000);
    pluginInfo().send_file(connection, purpleUserName(0).c_str(), path.c_str());
    prpl.verifyEvents(XferAcceptedEvent(purpleUserName(0), path));
    tgl.verifyRequest(preliminaryUploadFile(make_object<inputFileLocal>(path), std::move(uploadedAs), 1));

    // Here whole, and being uploaded: just begun, or all of it
    auto uploading = [&path](bool active, int64_t uploaded) {
        auto local = make_object<localFile>();
        local->path_                     = path;
        local->is_downloading_completed_ = true;
        local->downloaded_prefix_size_   = 10000;
        local->downloaded_size_          = 10000;
        auto remote = make_object<remoteFile>();
        remote->is_uploading_active_ = active;
        remote->uploaded_size_       = uploaded;
        auto result = make_object<file>();
        result->id_            = fileId;
        result->size_          = 10000;
        result->expected_size_ = 10000;
        result->local_         = std::move(local);
        result->remote_        = std::move(remote);
        return result;
    };
    tgl.reply(uploading(true, 0));
    prpl.verifyEvents(XferStartEvent(path), XferProgressEvent(path, 0));
    tgl.update(make_object<updateFile>(uploading(false, 10000)));
    prpl.verifyEvents(XferProgressEvent(path, 10000));
    return tgl.verifyRequest(*makeSendMessage(chatIds[0], 0, nullptr, nullptr, nullptr, std::move(message)));
}

// A picture sent as a file goes with a thumbnail, waited for if the upload is done first, and kept
// till the message is sent
TEST_F(FileTransferTest, SendFile_PictureThumbnail)
{
    const int32_t  fileId = 1234;
    FakeThumbnails thumbnails;
    loginWithOneContact();
    const std::string &path = thumbnails.picture;

    setFakeFileSize(path.c_str(), 10000);
    pluginInfo().send_file(connection, purpleUserName(0).c_str(), path.c_str());
    prpl.verifyEvents(XferAcceptedEvent(purpleUserName(0), path));
    tgl.verifyRequest(preliminaryUploadFile(make_object<inputFileLocal>(path), make_object<fileTypeDocument>(), 1));
    // Here whole, and being uploaded: just begun, or all of it
    auto uploading = [&path](bool active, int64_t uploaded) {
        auto result = makeFile(fileId, 10000, path);
        result->remote_->is_uploading_active_    = active;
        result->remote_->is_uploading_completed_ = false;
        result->remote_->uploaded_size_          = uploaded;
        return result;
    };
    tgl.reply(uploading(true, 0));
    prpl.verifyEvents(XferStartEvent(path), XferProgressEvent(path, 0));
    tgl.update(make_object<updateFile>(uploading(false, 10000)));
    prpl.verifyEvents(XferProgressEvent(path, 10000));
    tgl.verifyNoRequests();

    thumbnails.wait();
    uint64_t sending = tgl.verifyRequest(*makeSendMessage(
        chatIds[0], 0, nullptr, nullptr, nullptr,
        makeInputMessageDocument(make_object<inputFileId>(fileId), thumbnails.expected(), false,
                                 make_object<formattedText>())));
    std::string jpeg = thumbnails.jpeg;
    EXPECT_TRUE(g_file_test(jpeg.c_str(), G_FILE_TEST_EXISTS));
    tgl.reply(sending, makeMessage(10, selfId, chatIds[0], true, 1, makeTextMessage("")));
    EXPECT_TRUE(g_file_test(jpeg.c_str(), G_FILE_TEST_EXISTS));
    tgl.update(makeUpdateMessageSendSucceeded(makeMessage(20, selfId, chatIds[0], true, 1, makeTextMessage("")),
                                              10));
    prpl.verifyEvents(XferCompletedEvent(path, TRUE, 10000), XferEndEvent(path));
    EXPECT_FALSE(g_file_test(jpeg.c_str(), G_FILE_TEST_EXISTS));
}

TEST_F(FileTransferTest, Document_AlreadyDownloaded)
{
    const int64_t messageId = 1;
    const int32_t date      = 10001;
    const int32_t fileId    = 1234;
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId,
        userIds[0],
        chatIds[0],
        false,
        date,
        make_object<messageDocument>(
            make_object<document>(
                "doc.file.name", "mime/type", nullptr, nullptr,
                make_object<file>(
                    fileId, 10000, 10000,
                    make_object<localFile>("/path", true, true, false, true, 0, 10000, 10000),
                    make_object<remoteFile>("beh", "bleh", false, true, 10000)
                )
            ),
            make_object<formattedText>("caption", std::vector<object_ptr<textEntity>>())
        )
    )));
    tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, messageId), nullptr, true)
    });
    prpl.verifyEvents(
        ServGotImEvent(
            connection,
            purpleUserName(0),
            "<a href=\"file://file:///path\">doc.file.name [mime/type]</a>\ncaption",
            PURPLE_MESSAGE_RECV,
            date
        )
    );
}

TEST_F(FileTransferTest, BigDocument_RequestDownload)
{
    purple_account_set_string(account, "media-size-threshold", "0.5");

    const int32_t date   = 10001;
    const int32_t fileId = 1234;
    purple_account_set_string(account, "download-behaviour", "hyperlink");
    loginWithOneContact();

    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(make_object<file>(
            fileId, 600000, 600000,
            make_object<localFile>("", true, true, false, false, 0, 0, 0),
            make_object<remoteFile>("beh", "bleh", false, true, 600000)
        ), 640, 480));
    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        makeMessageDocument("doc.file.name", "mime/type", std::move(sizes[0]->photo_), "caption")
    )));
    tgl.verifyRequest(
        viewMessages(chatIds[0], std::vector<int64_t>(1, 1), nullptr, true)
    );
    prpl.verifyEvents(
        ServGotImEvent(connection, purpleUserName(0), "caption", PURPLE_MESSAGE_RECV, date),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            userFirstNames[0] + " " + userLastNames[0] + ": Requesting doc.file.name [mime/type] download",
            PURPLE_MESSAGE_SYSTEM, date
        ),
        RequestActionEvent(connection, account, nullptr, nullptr, 2)
    );

    prpl.requestedAction("_Yes");
    tgl.verifyRequest(downloadFile(fileId, 1, 0, 0, true));
    tgl.reply(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, false, true, 0, 10000, 10000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    ));

    prpl.verifyEvents(ServGotImEvent(
        connection,
        purpleUserName(0),
        "<a href=\"file://file:///path\">doc.file.name [mime/type]</a>",
        PURPLE_MESSAGE_RECV,
        date
    ));
}

// Over 2 GiB, its size was cut to 32 bits, became negative, then 0: within any limit, so fetched unasked
TEST_F(FileTransferTest, HugeDocument_RequestDownload)
{
    purple_account_set_string(account, "media-size-threshold", "0.5");

    const int32_t date   = 10001;
    const int32_t fileId = 1234;
    purple_account_set_string(account, "download-behaviour", "hyperlink");
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        makeMessageDocument("doc.file.name", "mime/type", makeFile(fileId, 3000000000), "caption")
    )));
    tgl.verifyRequest(viewMessages(chatIds[0], std::vector<int64_t>(1, 1), nullptr, true));
    prpl.verifyEvents(
        ServGotImEvent(connection, purpleUserName(0), "caption", PURPLE_MESSAGE_RECV, date),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            userFirstNames[0] + " " + userLastNames[0] + ": Requesting doc.file.name [mime/type] download",
            PURPLE_MESSAGE_SYSTEM, date
        ),
        RequestActionEvent(connection, account, nullptr, nullptr, 2)
    );
    tgl.verifyNoRequests();
    prpl.requestedAction("_No");
    tgl.verifyNoRequests();
}

TEST_F(FileTransferTest, BigDocument_Ignore)
{
    purple_account_set_string(account, "media-size-threshold", "0.5");
    purple_account_set_string(account, "media-handling-behavior", "discard");

    const int32_t date   = 10001;
    const int32_t fileId = 1234;
    purple_account_set_string(account, "download-behaviour", "hyperlink");
    loginWithOneContact();

    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(make_object<file>(
            fileId, 655360, 655360,
            make_object<localFile>("", true, true, false, false, 0, 0, 0),
            make_object<remoteFile>("beh", "bleh", false, true, 655360)
        ), 640, 480));
    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        makeMessageDocument("doc.file.name", "mime/type", std::move(sizes[0]->photo_), "caption")
    )));
    tgl.verifyRequest(
        viewMessages(chatIds[0], std::vector<int64_t>(1, 1), nullptr, true)
    );
    prpl.verifyEvents(
        ServGotImEvent(connection, purpleUserName(0), "caption", PURPLE_MESSAGE_RECV, date),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            userFirstNames[0] + " " + userLastNames[0] + ": Ignoring doc.file.name [mime/type] download (purple_str_size_to_units)",
            PURPLE_MESSAGE_SYSTEM, date
        )
    );
}

TEST_F(FileTransferTest, SecretPhoto_AlreadyDownloaded)
{
    const int32_t date   = 10001;
    const int32_t fileId = 1234;
    // This test is about the message being refused, so say so rather than leaning on whatever
    // ShowSelfDestructDefault happens to be: the FreeBSD port, for one, compiles it the other way.
    purple_account_set_bool(account, "show-self-destruct", FALSE);
    loginWithOneContact();

    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(make_object<file>(
            fileId, 10000, 10000,
            make_object<localFile>("/path", true, true, false, true, 0, 10000, 10000),
            make_object<remoteFile>("beh", "bleh", false, true, 10000)
        ), 640, 480));
    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        makeMessagePhoto(
            make_object<photo>(false, nullptr, std::move(sizes)),
            make_object<formattedText>("caption", std::vector<object_ptr<textEntity>>()),
            false, false, true
        )
    )));
    tgl.verifyRequest(
        viewMessages(chatIds[0], std::vector<int64_t>(1, 1), nullptr, true)
    );

    // Secret photos are always ignored
    prpl.verifyEvents(
        ServGotImEvent(connection, purpleUserName(0), "caption", PURPLE_MESSAGE_RECV, date),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            userFirstNames[0] + " " + userLastNames[0] + ": Ignoring secret file (photo)",
            PURPLE_MESSAGE_SYSTEM, date
        )
    );
}

#ifndef NoPidgin
TEST_F(FileTransferTest, PhotoWithoutCaption)
{
    const int32_t date   = 10001;
    const int32_t fileId = 1234;
    loginWithOneContact();

    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(make_object<file>(
            fileId, 10000, 10000,
            make_object<localFile>("", true, true, false, false, 0, 0, 0),
            make_object<remoteFile>("beh", "bleh", false, true, 10000)
        ), 640, 480));
    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        makeMessagePhoto(
            make_object<photo>(false, nullptr, std::move(sizes)),
            make_object<formattedText>("", std::vector<object_ptr<textEntity>>()),
            false, false, false
        )
    )));
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0), "[photo]", PURPLE_MESSAGE_RECV, date));
    tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, 1), nullptr, true),
        make_object<downloadFile>(fileId, 1, 0, 0, true)
    });
}
#endif

#ifndef NoPidgin
// One too big to be fetched unasked stays as its stand-in, the message logged as it is, its tab
// not made beforehand for it to be written into unlogged
TEST_F(FileTransferTest, BigPhoto_StandIn)
{
    purple_account_set_string(account, "media-size-threshold", "0.5");
    const int32_t date   = 10001;
    const int32_t fileId = 1234;
    setLogMarkersEnabled(true);
    loginWithOneContact();

    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(makeFile(fileId, 655360), 640, 480));
    tgl.update(make_object<updateNewMessage>(makeMessage(1, userIds[0], chatIds[0], false, date,
        makeMessagePhoto(make_object<photo>(false, nullptr, std::move(sizes)), makeFormattedText("caption"),
                         false, false, false))));
    tgl.verifyRequest(viewMessages(chatIds[0], {1}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0), "[photo]\ncaption<!--tdlib-message 1-->",
                                     PURPLE_MESSAGE_RECV, date));
}
#endif

TEST_F(FileTransferTest, SendFile_ErrorInUploadResponse)
{
    const char *const PATH = "/path";
    loginWithOneContact();

    setFakeFileSize(PATH, 9000);
    pluginInfo().send_file(connection, purpleUserName(0).c_str(), PATH);
    prpl.verifyEvents(XferAcceptedEvent(purpleUserName(0), PATH));
    tgl.verifyRequest(preliminaryUploadFile(
        make_object<inputFileLocal>(PATH),
        make_object<fileTypeDocument>(),
        1
    ));

    tgl.reply(make_object<error>(1, "error"));
    prpl.verifyEvents(XferRemoteCancelEvent(PATH));
}

TEST_F(FileTransferTest, SendFile_SendMessageResponseError)
{
    const char *const PATH   = "/path";
    const int32_t     fileId = 1234;
    loginWithOneContact();

    setFakeFileSize(PATH, 9000);
    pluginInfo().send_file(connection, purpleUserName(0).c_str(), PATH);
    prpl.verifyEvents(XferAcceptedEvent(purpleUserName(0), PATH));
    tgl.verifyRequest(preliminaryUploadFile(
        make_object<inputFileLocal>(PATH),
        make_object<fileTypeDocument>(),
        1
    ));

    tgl.reply(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(PATH, false, false, false, true, 0, 10000, 10000),
        make_object<remoteFile>("", "", true, false, 0)
    ));
    prpl.verifyEvents(
        XferStartEvent(PATH),
        XferProgressEvent(PATH, 0)
    );

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(PATH, false, false, false, true, 0, 10000, 10000),
        make_object<remoteFile>("", "", true, false, 5000)
    )));
    prpl.verifyEvents(XferProgressEvent(PATH, 5000));

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(PATH, false, false, false, true, 0, 10000, 10000),
        make_object<remoteFile>("", "", true, false, 9500)
    )));
    prpl.verifyEvents(XferProgressEvent(PATH, 9000));

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(PATH, false, false, false, true, 0, 10000, 10000),
        make_object<remoteFile>("", "", false, false, 10000)
    )));
    prpl.verifyEvents(XferProgressEvent(PATH, 9000));
    tgl.verifyRequest(*makeSendMessage(
        chatIds[0],
        0,
        nullptr,
        nullptr,
        nullptr,
        makeInputMessageDocument(
            make_object<inputFileId>(fileId),
            nullptr,
            false,
            make_object<formattedText>()
        )
    ));

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(PATH, false, false, false, true, 0, 10000, 10000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    )));

    tgl.reply(make_object<error>(100, "error"));
    prpl.verifyEvents(
        XferRemoteCancelEvent(PATH),
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            "Failed to send message: code 100 (error)",
            PURPLE_MESSAGE_SYSTEM, 0
        )
    );
}

// Uploaded, the file is not sent till its message is: the transfer is done then
TEST_F(FileTransferTest, SendFile_DoneWhenSent)
{
    const int64_t sendingId = 10;
    loginWithOneContact();

    uint64_t sending = sendDocument();
    tgl.reply(sending, makeMessage(sendingId, selfId, chatIds[0], true, 1, makeTextMessage("")));
    prpl.verifyNoEvents();

    tgl.update(makeUpdateMessageSendSucceeded(
        makeMessage(20, selfId, chatIds[0], true, 1, makeTextMessage("")), sendingId));
    prpl.verifyEvents(XferCompletedEvent(PATH, TRUE, 10000), XferEndEvent(PATH));
}

TEST_F(FileTransferTest, SendFile_SendFailed)
{
    const int64_t sendingId = 10;
    loginWithOneContact();

    uint64_t sending = sendDocument();
    tgl.reply(sending, makeMessage(sendingId, selfId, chatIds[0], true, 1, makeTextMessage("")));
    tgl.update(makeUpdateMessageSendFailed(makeMessage(20, selfId, chatIds[0], true, 2, makeTextMessage("")),
                                           sendingId, 100, "error"));
    prpl.verifyEvents(
        XferRemoteCancelEvent(PATH),
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ConversationWriteEvent(purpleUserName(0), purpleUserName(0), "Failed to send message: code 100 (error)",
                               PURPLE_MESSAGE_SYSTEM, 2)
    );
}

// Cancelled while its message is being sent, the message is deleted, which stops that
TEST_F(FileTransferTest, SendFile_CancelledWhileSending)
{
    const int64_t sendingId = 10;
    loginWithOneContact();

    uint64_t sending = sendDocument();
    tgl.reply(sending, makeMessage(sendingId, selfId, chatIds[0], true, 1, makeTextMessage("")));
    purple_xfer_cancel_local(prpl.getLastXfer());
    prpl.verifyEvents(XferLocalCancelEvent(PATH));
    tgl.verifyRequest(td::td_api::deleteMessages(chatIds[0], {sendingId}, true));

    tgl.update(makeUpdateDeleteMessages(chatIds[0], sendingId, true, false));
    prpl.verifyNoEvents();
}

// Its message deleted elsewhere while being sent, the transfer is not done
TEST_F(FileTransferTest, SendFile_DeletedWhileSending)
{
    const int64_t sendingId = 10;
    loginWithOneContact();

    uint64_t sending = sendDocument();
    tgl.reply(sending, makeMessage(sendingId, selfId, chatIds[0], true, 1, makeTextMessage("")));
    tgl.update(makeUpdateDeleteMessages(chatIds[0], sendingId, true, false));
    prpl.verifyEvents(XferRemoteCancelEvent(PATH));
    tgl.verifyNoRequests();

    tgl.update(makeUpdateMessageSendSucceeded(makeMessage(20, selfId, chatIds[0], true, 1, makeTextMessage("")),
                                              sendingId));
    prpl.verifyNoEvents();
}

// Cancelled before the message is made, it is deleted once it is
TEST_F(FileTransferTest, SendFile_CancelledBeforeMessage)
{
    const int64_t sendingId = 10;
    loginWithOneContact();

    uint64_t sending = sendDocument();
    purple_xfer_cancel_local(prpl.getLastXfer());
    prpl.verifyEvents(XferLocalCancelEvent(PATH));
    tgl.verifyNoRequests();

    tgl.reply(sending, makeMessage(sendingId, selfId, chatIds[0], true, 1, makeTextMessage("")));
    tgl.verifyRequest(td::td_api::deleteMessages(chatIds[0], {sendingId}, true));
}

// Its message being sent at logout, TDLib sends it after the next login
TEST_F(FileTransferTest, SendFile_LogoutWhileSending)
{
    loginWithOneContact();

    uint64_t sending = sendDocument();
    tgl.reply(sending, makeMessage(10, selfId, chatIds[0], true, 1, makeTextMessage("")));
    pluginInfo().close(connection);
    prpl.verifyEvents(XferCompletedEvent(PATH, TRUE, 10000), XferEndEvent(PATH));
}

TEST_F(FileTransferTest, SendFile_UnknownUser)
{
    const char *const PATH = "/path";
    login();

    setFakeFileSize(PATH, 9000);
    pluginInfo().send_file(connection, "Antonie van Leeuwenhoek", PATH);
    prpl.verifyEvents(
        XferAcceptedEvent("Antonie van Leeuwenhoek", PATH),
        XferLocalCancelEvent(PATH)
    );
}

TEST_F(FileTransferTest, WebpSticker)
{
    // Pictures in the log too, as they are written
    purple_account_set_bool(account, "log-media", TRUE);
    const int32_t date      = 10001;
    const int32_t fileId    = 1234;
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        make_object<messageSticker>(makeSticker(320, 200, "",
            makeFile(fileId, 10000, TEST_SOURCE_DIR "/test.webp")), false)
    )));
    tgl.verifyRequest(viewMessages(chatIds[0], {1}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(
        connection,
        purpleUserName(0),
        "\n<img id=\"" + std::to_string(getLastImgstoreId()) + "\">",
        (PurpleMessageFlags)(PURPLE_MESSAGE_RECV | PURPLE_MESSAGE_IMAGES),
        date
    ));
    // As it is, for the front-end's GdkPixbuf to decode
    gchar *data = nullptr;
    gsize  size = 0;
    ASSERT_TRUE(g_file_get_contents(TEST_SOURCE_DIR "/test.webp", &data, &size, nullptr));
    g_free(data);
    ASSERT_EQ(size, purple_imgstore_get_size(purple_imgstore_find_by_id(getLastImgstoreId())));
}

TEST_F(FileTransferTest, WebpSticker_NoLoader)
{
    const int32_t date      = 10001;
    const int32_t fileId    = 1234;
    setImageLoaders({});
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        make_object<messageSticker>(makeSticker(320, 200, "",
            makeFile(fileId, 10000, TEST_SOURCE_DIR "/test.webp")), false)
    )));
    tgl.verifyRequest(viewMessages(chatIds[0], {1}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(
        connection,
        purpleUserName(0),
        "<a href=\"file://file://" TEST_SOURCE_DIR "/test.webp\">sticker</a>",
        PURPLE_MESSAGE_RECV,
        date
    ));
}

TEST_F(FileTransferTest, WebpSticker_NoLoader_Emoji)
{
    const int32_t date      = 10001;
    const int32_t fileId    = 1234;
    setImageLoaders({});
    loginWithOneContact();

    // Where it cannot be shown, the emoji it goes with stands in for it
    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        make_object<messageSticker>(makeSticker(320, 200, "\U0001F63A",
            makeFile(fileId, 10000, TEST_SOURCE_DIR "/test.webp")), false)
    )));
    tgl.verifyRequest(viewMessages(chatIds[0], {1}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(
        connection,
        purpleUserName(0),
        "<a href=\"file://file://" TEST_SOURCE_DIR "/test.webp\">\U0001F63A</a>",
        PURPLE_MESSAGE_RECV,
        date
    ));
}

static object_ptr<messageSticker> makeStickerContent(int32_t fileId, const std::string &path)
{
    auto content      = make_object<messageSticker>();
    content->sticker_ = makeSticker(320, 200, "", makeFile(fileId, 10000, path));
    return content;
}

// Converted only where it can be written over its stand-in, in Pidgin
#if !defined(NoLottie) && !defined(NoPidgin)
TEST_F(FileTransferTest, AnimatedStickerDecode)
#else
TEST_F(FileTransferTest, DISABLED_AnimatedStickerDecode)
#endif
{
    const int32_t date    = 10001;
    const int32_t fileId  = 1234;
    loginWithOneContact();

    // No thumbnail, only .tgs
    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        make_object<messageSticker>(makeSticker(320, 200, "",
            make_object<file>(
                fileId, 10000, 10000,
                make_object<localFile>(TEST_SOURCE_DIR "/test.tgs", true, true, false, true, 0, 10000, 10000),
                make_object<remoteFile>("beh", "bleh", false, true, 10000)
            )), false)
    )));
    // Shown at once, as its stand-in, while it is converted (here before the message is out of the
    // way), and then asked for again, to be shown with its animation, which only Pidgin's tab can take
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0), "[sticker]", PURPLE_MESSAGE_RECV, date));
    tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, 1), nullptr, true),
        make_object<getMessage>(chatIds[0], 1)
    });

    // Another of the same is shown converted at once, the conversion found by the sticker's own file
    // from then on, as the log names it
    forgetImageFiles();
    ASSERT_EQ(0, findImageFile(TEST_SOURCE_DIR "/test.tgs"));
    tgl.update(make_object<updateNewMessage>(makeMessage(
        2, userIds[0], chatIds[0], false, date + 1, makeStickerContent(fileId, TEST_SOURCE_DIR "/test.tgs"))));
    const int converted = findImageFile(TEST_SOURCE_DIR "/test.tgs");
    EXPECT_NE(0, converted);
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0), "\n<img id=\"" + std::to_string(converted) + "\">",
                                     PurpleMessageFlags(PURPLE_MESSAGE_RECV | PURPLE_MESSAGE_IMAGES), date + 1));
    tgl.verifyRequest(viewMessages(chatIds[0], {2}, nullptr, true));
}

// One's own, as sent from another device, is animated too
#if !defined(NoLottie) && !defined(NoPidgin)
TEST_F(FileTransferTest, AnimatedStickerDecodeOutgoing)
#else
TEST_F(FileTransferTest, DISABLED_AnimatedStickerDecodeOutgoing)
#endif
{
    const int32_t date    = 10001;
    const int32_t fileId  = 1234;
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeMessage(
        1, selfId, chatIds[0], true, date, makeStickerContent(fileId, TEST_SOURCE_DIR "/test.tgs"))));
    prpl.verifyEvents(
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ConversationWriteEvent(purpleUserName(0), selfFirstName + " " + selfLastName, "[sticker]",
                               PURPLE_MESSAGE_SEND, date)
    );
    tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, 1), nullptr, true),
        make_object<getMessage>(chatIds[0], 1)
    });
}

// One's own, sent from here and fetched while being sent: asked for again by the id it has once sent
#if !defined(NoLottie) && !defined(NoPidgin)
TEST_F(FileTransferTest, AnimatedStickerOutgoing_SentWhileFetched)
#else
TEST_F(FileTransferTest, DISABLED_AnimatedStickerOutgoing_SentWhileFetched)
#endif
{
    const int32_t date      = 10001;
    const int32_t fileId    = 1234;
    const int64_t sendingId = 10;
    const int64_t sentId    = 20;
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeMessage(
        sendingId, selfId, chatIds[0], true, date, makeStickerContent(fileId, ""))));
    prpl.verifyEvents(
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ConversationWriteEvent(purpleUserName(0), selfFirstName + " " + selfLastName, "[sticker]",
                               PURPLE_MESSAGE_SEND, date)
    );
    uint64_t download = tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, sendingId), nullptr, true),
        make_object<downloadFile>(fileId, 1, 0, 0, true)
    })[1];

    tgl.update(makeUpdateMessageSendSucceeded(
        makeMessage(sentId, selfId, chatIds[0], true, date, makeStickerContent(fileId, "")), sendingId));
    tgl.reply(download, makeFile(fileId, 10000, TEST_SOURCE_DIR "/test.tgs"));
    tgl.verifyRequest(getMessage(chatIds[0], sentId));
}

#ifndef NoPidgin
TEST_F(FileTransferTest, Sticker_AnimatedDisabled_AlreadyDownloaded)
{
    const int32_t date      = 10001;
    const int32_t fileId[2] = {1234, 1235};
    const int32_t thumbId   = 1236;
    purple_account_set_bool(account, "animated-stickers", FALSE);
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        make_object<messageSticker>(makeSticker(320, 200, "",
            make_object<file>(
                fileId[0], 10000, 10000,
                nullptr,
                make_object<remoteFile>("beh", "bleh", false, true, 10000)
            )), false)
    )));
    // Shown at once, as its stand-in, and asked for again once it is here
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0), "[sticker]", PURPLE_MESSAGE_RECV, date));
    uint64_t download = tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, 1), nullptr, true),
        make_object<downloadFile>(fileId[0], 1, 0, 0, true)
    })[1];
    tgl.reply(download, make_object<file>(
        fileId[0], 10000, 10000,
        make_object<localFile>("/sticker", true, true, false, true, 0, 10000, 10000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    ));
    tgl.verifyRequest(getMessage(chatIds[0], 1));

    // Now with thumbnail and main file, both already downloaded
    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        make_object<messageSticker>(makeSticker(320, 200, "",
            make_object<file>(
                fileId[1], 10000, 10000,
                make_object<localFile>("/sticker2.tgs", true, true, false, true, 0, 10000, 10000),
                make_object<remoteFile>("beh", "bleh", false, true, 10000)
            )
        ,
            make_object<thumbnail>(
                make_object<thumbnailFormatJpeg>(),
                320, 200,
                make_object<file>(
                    thumbId, 10000, 10000,
                    make_object<localFile>("/thumb", true, true, false, true, 0, 10000, 10000),
                    make_object<remoteFile>("beh", "bleh", false, true, 10000)
                )
            )), false)
    )));

    tgl.verifyRequest(viewMessages(chatIds[0], {1}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(
        connection,
        purpleUserName(0),
        // Sticker replaced with thumbnail because it's .tgs
        "<a href=\"file://file:///thumb\">sticker</a>",
        PURPLE_MESSAGE_RECV,
        date
    ));
}
#endif

#ifndef NoPidgin
TEST_F(FileTransferTest, Sticker_AnimatedDisabled_ThumbnailAboveLimit)
{
    const int32_t date      = 10001;
    const int32_t fileId    = 1234;
    const int32_t thumbId   = 1236;
    purple_account_set_bool(account, "animated-stickers", FALSE);
    purple_account_set_string(account, "media-size-threshold", "0.1");
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        make_object<messageSticker>(makeSticker(320, 200, "",
            make_object<file>(
                fileId, 10000, 10000,
                make_object<localFile>("/sticker.tgs", true, true, false, true, 0, 10000, 10000),
                make_object<remoteFile>("beh", "bleh", false, true, 10000)
            )
        ,
            make_object<thumbnail>(
                make_object<thumbnailFormatJpeg>(),
                320, 200,
                make_object<file>(
                    thumbId, 100000000, 100000000,
                    make_object<localFile>("", true, true, false, false, 0, 0, 0),
                    make_object<remoteFile>("beh", "bleh", false, true, 100000000)
                )
            )), false)
    )));
    // The animation here, but not to be shown: its thumbnail fetched instead, however big, its
    // stand-in shown meanwhile
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0), "[sticker]", PURPLE_MESSAGE_RECV, date));
    uint64_t download = tgl.verifyRequests({
        make_object<viewMessages>(chatIds[0], std::vector<int64_t>(1, 1), nullptr, true),
        make_object<downloadFile>(thumbId, 1, 0, 0, true)
    })[1];
    tgl.reply(download, make_object<file>(
        thumbId, 100000000, 100000000,
        make_object<localFile>("/thumb", true, true, false, true, 0, 100000000, 100000000),
        make_object<remoteFile>("beh", "bleh", false, true, 100000000)
    ));
    tgl.verifyRequest(getMessage(chatIds[0], 1));
}
#endif

TEST_F(FileTransferTest, Document_DownloadProgress_StuckAtStart)
{
    const int32_t date   = 10001;
    const int32_t fileId = 1234;
    // Not shown as links to their messages here, nor fetched as file transfers: fetched before they are shown
    purple_account_set_string(account, "download-behaviour", "hyperlink");
    loginWithOneContact();

    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(make_object<file>(
            fileId, 10000, 10000,
            make_object<localFile>("", true, true, false, false, 0, 0, 0),
            make_object<remoteFile>("beh", "bleh", false, true, 10000)
        ), 640, 480));
    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        makeMessageDocument("doc.file.name", "mime/type", std::move(sizes[0]->photo_), "photo")
    )));
    uint64_t downloadReqId = tgl.verifyRequest(
        downloadFile(fileId, 1, 0, 0, true)
    );
    prpl.verifyNoEvents();

    tgl.runTimeouts();
    std::string tempFileName;
    prpl.verifyEvents(
        XferAcceptedEvent(purpleUserName(0), &tempFileName),
        ServGotImEvent(connection, purpleUserName(0), "photo", PURPLE_MESSAGE_RECV, date),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            userFirstNames[0] + " " + userLastNames[0] + ": Downloading doc.file.name [mime/type]",
            PURPLE_MESSAGE_SYSTEM, date
        )
    );
    tgl.verifyRequest(viewMessages(chatIds[0], {1}, nullptr, true));

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, true, false, 0, 0, 2000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    )));
    prpl.verifyEvents(
        XferStartEvent(tempFileName),
        XferProgressEvent(tempFileName, 2000)
    );

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, true, false, 0, 0, 5000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    )));
    prpl.verifyEvents(
        XferProgressEvent(tempFileName, 5000)
    );

    tgl.reply(downloadReqId, make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, false, true, 0, 10000, 10000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    ));
    ASSERT_FALSE(g_file_test(tempFileName.c_str(), G_FILE_TEST_EXISTS));
    prpl.verifyEvents(
        XferCompletedEvent(tempFileName, TRUE, 10000),
        XferEndEvent(tempFileName),
        ServGotImEvent(
            connection,
            purpleUserName(0),
            "<a href=\"file://file:///path\">doc.file.name [mime/type]</a>",
            PURPLE_MESSAGE_RECV,
            date
        )
    );

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, false, true, 0, 10000, 10000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    )));
}

TEST_F(FileTransferTest, Document_DownloadProgress)
{
    const int32_t date   = 10001;
    const int32_t fileId = 1234;
    const int32_t date2  = 10002;
    const int64_t messageId2 = 2;
    // Not shown as links to their messages here, nor fetched as file transfers: fetched before they are shown
    purple_account_set_string(account, "download-behaviour", "hyperlink");
    loginWithOneContact();

    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(make_object<file>(
            fileId, 10000, 10000,
            make_object<localFile>("", true, true, false, false, 0, 0, 0),
            make_object<remoteFile>("beh", "bleh", false, true, 10000)
        ), 640, 480));
    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        makeMessageDocument("doc.file.name", "mime/type", std::move(sizes[0]->photo_), "photo")
    )));
    uint64_t downloadReqId = tgl.verifyRequest(
        downloadFile(fileId, 1, 0, 0, true)
    );
    prpl.verifyNoEvents();

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, true, false, 0, 0, 2000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    )));

    tgl.runTimeouts();
    std::string tempFileName;
    prpl.verifyEvents(
        XferAcceptedEvent(purpleUserName(0), &tempFileName),
        XferStartEvent(&tempFileName),
        ServGotImEvent(connection, purpleUserName(0), "photo", PURPLE_MESSAGE_RECV, date),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            userFirstNames[0] + " " + userLastNames[0] + ": Downloading doc.file.name [mime/type]",
            PURPLE_MESSAGE_SYSTEM, date
        )
    );
    tgl.verifyRequest(viewMessages(chatIds[0], {1}, nullptr, true));

    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId2, userIds[0], chatIds[0], false, date2, makeTextMessage("followUp")
    )));
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId2}, nullptr, true));
    prpl.verifyEvents(ServGotImEvent(connection, purpleUserName(0), "followUp", PURPLE_MESSAGE_RECV, date2));

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, true, false, 0, 0, 5000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    )));

    prpl.verifyEvents(XferProgressEvent(tempFileName, 5000));

    tgl.reply(downloadReqId, make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, false, true, 0, 10000, 10000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    ));
    ASSERT_FALSE(g_file_test(tempFileName.c_str(), G_FILE_TEST_EXISTS));
    prpl.verifyEvents(
        XferCompletedEvent(tempFileName, TRUE, 10000),
        XferEndEvent(tempFileName),
        ServGotImEvent(
            connection,
            purpleUserName(0),
            "<a href=\"file://file:///path\">doc.file.name [mime/type]</a>",
            PURPLE_MESSAGE_RECV,
            date
        )
    );

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, false, true, 0, 10000, 10000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    )));
}

// Telegram takes files of up to 4 GB: the size and the progress of one past 2 GB are its own
TEST_F(FileTransferTest, Document_DownloadProgress_Huge)
{
    const int32_t date   = 10001;
    const int32_t fileId = 1234;
    const int64_t size   = 3000000000;
    if (sizeof(size_t) <= 4)
        GTEST_SKIP() << "libpurple's sizes are of 32 bits here";
    purple_account_set_string(account, "download-behaviour", "hyperlink");
    loginWithOneContact();
    auto makeProgress = [&](int64_t downloaded) {
        auto update   = make_object<updateFile>();
        update->file_ = makeFile(fileId, size);
        update->file_->local_->path_                  = "/path";
        update->file_->local_->is_downloading_active_ = true;
        update->file_->local_->downloaded_size_       = downloaded;
        return update;
    };

    // Small enough to be fetched unasked, as far as was said at first
    tgl.update(make_object<updateNewMessage>(makeMessage(
        1, userIds[0], chatIds[0], false, date,
        makeMessageDocument("doc.file.name", "mime/type", makeFile(fileId, 10000), "")
    )));
    uint64_t downloadReqId = tgl.verifyRequest(downloadFile(fileId, 1, 0, 0, true));
    tgl.update(makeProgress(2000));
    tgl.runTimeouts();
    std::string tempFileName;
    prpl.verifyEvents(
        XferAcceptedEvent(purpleUserName(0), &tempFileName),
        XferStartEvent(&tempFileName),
        NewConversationEvent(PURPLE_CONV_TYPE_IM, account, purpleUserName(0)),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            userFirstNames[0] + " " + userLastNames[0] + ": Downloading doc.file.name [mime/type]",
            PURPLE_MESSAGE_SYSTEM, date
        )
    );
    tgl.verifyRequest(viewMessages(chatIds[0], {1}, nullptr, true));

    tgl.update(makeProgress(2500000000));
    prpl.verifyEvents(XferProgressEvent(tempFileName, 2500000000));

    tgl.reply(downloadReqId, makeFile(fileId, size, "/path"));
    prpl.verifyEvents(
        XferCompletedEvent(tempFileName, TRUE, size),
        XferEndEvent(tempFileName),
        ServGotImEvent(connection, purpleUserName(0), "<a href=\"file://file:///path\">doc.file.name [mime/type]</a>",
                       PURPLE_MESSAGE_RECV, date)
    );
}

TEST_F(FileTransferTest, Document_DownloadProgress_StuckAtStart_Cancel)
{
    const int32_t date   = 10001;
    const int32_t fileId = 1234;
    // Not shown as links to their messages here, nor fetched as file transfers: fetched before they are shown
    purple_account_set_string(account, "download-behaviour", "hyperlink");
    loginWithOneContact();

    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(make_object<file>(
            fileId, 10000, 10000,
            make_object<localFile>("", true, true, false, false, 0, 0, 0),
            make_object<remoteFile>("beh", "bleh", false, true, 10000)
        ), 640, 480));
    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        makeMessageDocument("doc.file.name", "mime/type", std::move(sizes[0]->photo_), "photo")
    )));
    uint64_t downloadFileReqId = tgl.verifyRequest(
        downloadFile(fileId, 1, 0, 0, true)
    );
    prpl.verifyNoEvents();

    tgl.runTimeouts();
    std::string tempFileName;
    prpl.verifyEvents(
        XferAcceptedEvent(purpleUserName(0), &tempFileName),
        ServGotImEvent(connection, purpleUserName(0), "photo", PURPLE_MESSAGE_RECV, date),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            userFirstNames[0] + " " + userLastNames[0] + ": Downloading doc.file.name [mime/type]",
            PURPLE_MESSAGE_SYSTEM, date
        )
    );
    tgl.verifyRequest(viewMessages(chatIds[0], {1}, nullptr, true));

    purple_xfer_cancel_local(prpl.getLastXfer());
    prpl.verifyEvents(XferLocalCancelEvent(tempFileName));
    tgl.reply(downloadFileReqId, make_object<error>(400, "Download cancelled"));
    ASSERT_FALSE(g_file_test(tempFileName.c_str(), G_FILE_TEST_EXISTS));
    tgl.verifyRequest(cancelDownloadFile(fileId, false));

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, false, false, 0, 1000, 1000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    )));
}

TEST_F(FileTransferTest, Document_DownloadProgress_Cancel)
{
    const int32_t date   = 10001;
    const int32_t fileId = 1234;
    // Not shown as links to their messages here, nor fetched as file transfers: fetched before they are shown
    purple_account_set_string(account, "download-behaviour", "hyperlink");
    loginWithOneContact();

    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(make_object<file>(
            fileId, 10000, 10000,
            make_object<localFile>("", true, true, false, false, 0, 0, 0),
            make_object<remoteFile>("beh", "bleh", false, true, 10000)
        ), 640, 480));
    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        makeMessageDocument("doc.file.name", "mime/type", std::move(sizes[0]->photo_), "photo")
    )));
    auto downloadFileReqId = tgl.verifyRequest(
        downloadFile(fileId, 1, 0, 0, true)
    );
    prpl.verifyNoEvents();

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, true, false, 0, 0, 2000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    )));

    tgl.runTimeouts();
    std::string tempFileName;
    prpl.verifyEvents(
        XferAcceptedEvent(purpleUserName(0), &tempFileName),
        XferStartEvent(&tempFileName),
        ServGotImEvent(connection, purpleUserName(0), "photo", PURPLE_MESSAGE_RECV, date),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            userFirstNames[0] + " " + userLastNames[0] + ": Downloading doc.file.name [mime/type]",
            PURPLE_MESSAGE_SYSTEM, date
        )
    );
    tgl.verifyRequest(viewMessages(chatIds[0], {1}, nullptr, true));

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, true, false, 0, 0, 5000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    )));

    prpl.verifyEvents(
        XferProgressEvent(tempFileName, 5000)
    );

    purple_xfer_cancel_local(prpl.getLastXfer());
    prpl.verifyEvents(XferLocalCancelEvent(tempFileName));
    tgl.reply(downloadFileReqId, make_object<error>(400, "Download cancelled"));
    ASSERT_FALSE(g_file_test(tempFileName.c_str(), G_FILE_TEST_EXISTS));
    tgl.verifyRequest(cancelDownloadFile(fileId, false));

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, false, false, 0, 6000, 6000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    )));
}

TEST_F(FileTransferTest, SendFileToNonContact)
{
    const char *const PATH   = "/path";
    const int32_t     fileId = 1234;
    setFakeFileSize(PATH, 10000);

    login();

    // Normaly users without chats have to be group chat members, but for the test it doesn't matter
    auto userUpdate = standardUpdateUser(0);
    userUpdate->user_->is_contact_ = false;
    tgl.update(std::move(userUpdate));

    // Send ﬁle successfully
    pluginInfo().send_file(
        connection,
        purpleUserName(0).c_str(),
        PATH
    );
    prpl.verifyEvents(
        XferAcceptedEvent(purpleUserName(0), PATH)
    );
    tgl.verifyRequest(createPrivateChat(userIds[0], false));

    tgl.update(standardPrivateChat(0));
    tgl.reply(makeChat(
        chatIds[0],
        make_object<chatTypePrivate>(userIds[0]),
        purpleUserName(0),
        nullptr, 0, 0, 0
    ));
    tgl.verifyRequest(preliminaryUploadFile(
        make_object<inputFileLocal>(PATH),
        make_object<fileTypeDocument>(),
        1
    ));

    tgl.reply(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(PATH, false, false, false, true, 0, 10000, 10000),
        make_object<remoteFile>("", "", true, false, 0)
    ));
    prpl.verifyEvents(
        XferStartEvent(PATH),
        XferProgressEvent(PATH, 0)
    );
    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(PATH, false, false, false, true, 0, 10000, 10000),
        make_object<remoteFile>("", "", false, false, 10000)
    )));
    prpl.verifyEvents(XferProgressEvent(PATH, 10000));
    uint64_t sending = tgl.verifyRequest(*makeSendMessage(
        chatIds[0],
        0,
        nullptr,
        nullptr,
        nullptr,
        makeInputMessageDocument(
            make_object<inputFileId>(fileId),
            nullptr,
            false,
            make_object<formattedText>()
        )
    ));
    ASSERT_EQ(0, pluginInfo().send_im(
        connection,
        purpleUserName(0).c_str(),
        "message2",
        PURPLE_MESSAGE_SEND
    ));
    tgl.verifyRequest(*makeSendMessage(
        chatIds[0],
        0,
        nullptr,
        nullptr,
        nullptr,
        make_object<inputMessageText>(
            make_object<formattedText>("message2", std::vector<object_ptr<textEntity>>()),
            nullptr,
            false
        )
    ));
    confirmSent(sending, PATH);
}

TEST_F(FileTransferTest, SendFileToNonContact_CreatePrivateChatFail)
{
    const char *const PATH   = "/path";
    setFakeFileSize(PATH, 10000);

    login();

    // Normaly users without chats have to be group chat members, but for the test it doesn't matter
    tgl.update(standardUpdateUser(1));

    pluginInfo().send_file(
        connection,
        purpleUserName(1).c_str(),
        PATH
    );
    prpl.verifyEvents(
        XferAcceptedEvent(purpleUserName(1), PATH)
    );
    tgl.verifyRequest(createPrivateChat(userIds[1], false));

    tgl.reply(make_object<error>(100, "error"));
    prpl.verifyEvents(XferLocalCancelEvent(PATH));
}

TEST_F(FileTransferTest, SendFileToNonContact_TurboCancel)
{
    const char *const PATH   = "/path";
    setFakeFileSize(PATH, 10000);

    login();

    // Normaly users without chats have to be group chat members, but for the test it doesn't matter
    tgl.update(standardUpdateUser(1));

    pluginInfo().send_file(
        connection,
        purpleUserName(1).c_str(),
        PATH
    );
    prpl.verifyEvents(
        XferAcceptedEvent(purpleUserName(1), PATH)
    );
    tgl.verifyRequest(createPrivateChat(userIds[1], false));

    purple_xfer_cancel_local(prpl.getLastXfer());
    prpl.discardEvents();

    tgl.update(standardPrivateChat(0));
    tgl.reply(makeChat(
        chatIds[0],
        make_object<chatTypePrivate>(userIds[0]),
        userFirstNames[0] + " " + userLastNames[0],
        nullptr, 0, 0, 0
    ));
}

TEST_F(FileTransferTest, ReceiveDocument_StandardTransfer_TinyFile)
{
    const int64_t messageId = 1;
    const int32_t date      = 10001;
    const int32_t fileId    = 1234;
    uint8_t       data[]    = {1, 2, 3, 4, 5};
    const char *outputFileName = ".test_download";

    setUiName("spectrum"); // No longer pidgin - now downloads will use libpurple transfers
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId,
        userIds[0],
        chatIds[0],
        false,
        date,
        make_object<messageDocument>(
            make_object<document>(
                "doc.file.name", "mime/type", nullptr, nullptr,
                make_object<file>(
                    fileId, 10000, 10000,
                    make_object<localFile>("", true, true, false, false, 0, 0, 0),
                    make_object<remoteFile>("beh", "bleh", false, true, 10000)
                )
            ),
            make_object<formattedText>("document", std::vector<object_ptr<textEntity>>())
        )
    )));

    // Showing the caption creates the conversation, so the read receipt is sent now
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));

    prpl.verifyEvents(
        ServGotImEvent(connection, purpleUserName(0), "document", PURPLE_MESSAGE_RECV, date),
        XferRequestEvent(PURPLE_XFER_RECEIVE, purpleUserName(0).c_str(), "doc.file.name")
    );

    purple_xfer_request_accepted(prpl.getLastXfer(), outputFileName);
    prpl.verifyEvents(
        XferAcceptedEvent(purpleUserName(0), outputFileName),
        XferStartEvent(outputFileName)
    );

    tgl.verifyRequest(downloadFile(fileId, 1, 0, 0, true));

    char *tdlibFileName = nullptr;
    int fd = g_file_open_tmp("tdlib_test_XXXXXX", &tdlibFileName, nullptr);
    ASSERT_TRUE(fd >= 0);
    ASSERT_EQ((ssize_t)sizeof(data), write(fd, data, sizeof(data)));
    ::close(fd);

    tgl.reply(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(tdlibFileName, true, true, false, true, 0, 10000, 10000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    ));
    tgl.update(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(tdlibFileName, true, true, false, true, 0, 10000, 10000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    ));

    prpl.verifyEvents(
        XferWriteFileEvent(outputFileName, data, sizeof(data)),
        XferCompletedEvent(outputFileName, TRUE, sizeof(data)),
        XferEndEvent(outputFileName)
    );

    remove(tdlibFileName);
    g_free(tdlibFileName);
}

TEST_F(FileTransferTest, ReceiveDocument_StandardTransfer_Progress)
{
    const int64_t messageId = 1;
    const int32_t date      = 10001;
    const int32_t fileId    = 1234;
    uint8_t       data[]    = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    const char *outputFileName = ".test_download";

    setUiName("spectrum"); // No longer pidgin - now downloads will use libpurple transfers
    loginWithOneContact();

    tgl.update(make_object<updateNewMessage>(makeMessage(
        messageId,
        userIds[0],
        chatIds[0],
        false,
        date,
        make_object<messageDocument>(
            make_object<document>(
                "doc.file.name", "mime/type", nullptr, nullptr,
                make_object<file>(
                    fileId, 10000, 10000,
                    make_object<localFile>("", true, true, false, false, 0, 0, 0),
                    make_object<remoteFile>("beh", "bleh", false, true, 10000)
                )
            ),
            make_object<formattedText>("document", std::vector<object_ptr<textEntity>>())
        )
    )));
    // Showing the caption creates the conversation, so the read receipt is sent now
    tgl.verifyRequest(viewMessages(chatIds[0], {messageId}, nullptr, true));
    prpl.verifyEvents(
        ServGotImEvent(connection, purpleUserName(0), "document", PURPLE_MESSAGE_RECV, date),
        XferRequestEvent(PURPLE_XFER_RECEIVE, purpleUserName(0).c_str(), "doc.file.name")
    );

    purple_xfer_request_accepted(prpl.getLastXfer(), outputFileName);
    prpl.verifyEvents(
        XferAcceptedEvent(purpleUserName(0), outputFileName),
        XferStartEvent(outputFileName)
    );

    tgl.verifyRequest(downloadFile(fileId, 1, 0, 0, true));

    char *tdlibFileName = nullptr;
    int fd = g_file_open_tmp("tdlib_test_XXXXXX", &tdlibFileName, nullptr);
    ASSERT_TRUE(fd >= 0);
    ASSERT_EQ((ssize_t)sizeof(data), write(fd, data, sizeof(data)));
    ::close(fd);

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(tdlibFileName, true, true, true, false, 0, 0, 2000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    )));
    prpl.verifyEvents(XferProgressEvent(outputFileName, 2000));

    tgl.reply(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(tdlibFileName, true, true, false, true, 0, 10000, 10000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    ));
    tgl.update(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(tdlibFileName, true, true, false, true, 0, 10000, 10000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    ));

    prpl.verifyEvents(
        XferWriteFileEvent(outputFileName, data, 10),
        XferWriteFileEvent(outputFileName, data+10, sizeof(data)-10),
        XferCompletedEvent(outputFileName, TRUE, sizeof(data)),
        XferEndEvent(outputFileName)
    );

    remove(tdlibFileName);
    g_free(tdlibFileName);
}

TEST_F(FileTransferTest, ActiveUploadAtLogout_BeforeUploadResponse)
{
    const char *const PATH = "/path";
    loginWithOneContact();

    setFakeFileSize(PATH, 9000);
    pluginInfo().send_file(connection, purpleUserName(0).c_str(), PATH);
    prpl.verifyEvents(XferAcceptedEvent(purpleUserName(0), PATH));
    tgl.verifyRequest(preliminaryUploadFile(
        make_object<inputFileLocal>(PATH),
        make_object<fileTypeDocument>(),
        1
    ));

    pluginInfo().close(connection);
    prpl.verifyEvents(XferLocalCancelEvent(PATH));
}

TEST_F(FileTransferTest, ActiveUploadAtLogout_AfterUploadResponse)
{
    const char *const PATH = "/path";
    const int32_t     fileId = 1234;
    loginWithOneContact();

    setFakeFileSize(PATH, 9000);
    pluginInfo().send_file(connection, purpleUserName(0).c_str(), PATH);
    prpl.verifyEvents(XferAcceptedEvent(purpleUserName(0), PATH));
    tgl.verifyRequest(preliminaryUploadFile(
        make_object<inputFileLocal>(PATH),
        make_object<fileTypeDocument>(),
        1
    ));

    tgl.reply(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>(PATH, false, false, false, true, 0, 10000, 10000),
        make_object<remoteFile>("", "", true, false, 0)
    ));
    prpl.verifyEvents(
        XferStartEvent(PATH),
        XferProgressEvent(PATH, 0)
    );
    pluginInfo().close(connection);
    prpl.verifyEvents(XferLocalCancelEvent(PATH));
}

TEST_F(FileTransferTest, ActiveUploadAtLogout_SendFileToNonContact_LogoutBeforeChatResponse)
{
    const char *const PATH   = "/path";
    setFakeFileSize(PATH, 10000);

    login();

    // Normaly users without chats have to be group chat members, but for the test it doesn't matter
    auto userUpdate = standardUpdateUser(0);
    userUpdate->user_->is_contact_ = false;
    tgl.update(std::move(userUpdate));

    // Send ﬁle successfully
    pluginInfo().send_file(
        connection,
        purpleUserName(0).c_str(),
        PATH
    );
    prpl.verifyEvents(
        XferAcceptedEvent(purpleUserName(0), PATH)
    );
    tgl.verifyRequest(createPrivateChat(userIds[0], false));

    pluginInfo().close(connection);
    prpl.verifyEvents(XferLocalCancelEvent(PATH));
}

TEST_F(FileTransferTest, ActiveDownloadAtLogout_StuckAtStart)
{
    const int32_t date   = 10001;
    const int32_t fileId = 1234;
    // Not shown as links to their messages here, nor fetched as file transfers: fetched before they are shown
    purple_account_set_string(account, "download-behaviour", "hyperlink");
    loginWithOneContact();

    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(make_object<file>(
            fileId, 10000, 10000,
            make_object<localFile>("", true, true, false, false, 0, 0, 0),
            make_object<remoteFile>("beh", "bleh", false, true, 10000)
        ), 640, 480));
    tgl.update(make_object<updateNewMessage>(makeMessage(
        1,
        userIds[0],
        chatIds[0],
        false,
        date,
        makeMessageDocument("doc.file.name", "mime/type", std::move(sizes[0]->photo_), "photo")
    )));
    tgl.verifyRequest(downloadFile(fileId, 1, 0, 0, true));
    prpl.verifyNoEvents();

    tgl.update(make_object<updateFile>(make_object<file>(
        fileId, 10000, 10000,
        make_object<localFile>("/path", true, true, true, false, 0, 0, 2000),
        make_object<remoteFile>("beh", "bleh", false, true, 10000)
    )));

    tgl.runTimeouts();
    std::string tempFileName;
    prpl.verifyEvents(
        XferAcceptedEvent(purpleUserName(0), &tempFileName),
        XferStartEvent(&tempFileName),
        ServGotImEvent(connection, purpleUserName(0), "photo", PURPLE_MESSAGE_RECV, date),
        ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            userFirstNames[0] + " " + userLastNames[0] + ": Downloading doc.file.name [mime/type]",
            PURPLE_MESSAGE_SYSTEM, date
        )
    );
    tgl.verifyRequest(viewMessages(chatIds[0], {1}, nullptr, true));

    ASSERT_TRUE(g_file_test(tempFileName.c_str(), G_FILE_TEST_EXISTS));
    pluginInfo().close(connection);
    prpl.verifyEvents(XferLocalCancelEvent(tempFileName));
    ASSERT_FALSE(g_file_test(tempFileName.c_str(), G_FILE_TEST_EXISTS));
}

TEST_F(FileTransferTest, PhotoSizeWithinLimit)
{
    purple_account_set_string(account, "media-size-threshold", "0.5");
    login();

    // Listed with one above the limit first
    std::vector<object_ptr<photoSize>> sizes;
    sizes.push_back(makePhotoSize(makeFile(1, 700 * 1024, "", "big"), 1280, 960));
    sizes.push_back(makePhotoSize(makeFile(2, 100 * 1024, "", "small"), 320, 240));
    object_ptr<messagePhoto> content = makeMessagePhoto(makePhotoWithSizes(std::move(sizes)),
                                                        makeFormattedText(""), false, false, false);

    const file *selected = selectPhotoSize(account, *content);
    ASSERT_NE(nullptr, selected);
    ASSERT_EQ(2, selected->id_);
}

// The smallest size that does, unless the original is hardly bigger
TEST_F(FileTransferTest, PhotoSizeNearOriginal)
{
    auto choose = [](int32_t originalWidth, int32_t originalKb, unsigned limitKb) {
        std::vector<object_ptr<photoSize>> sizes;
        sizes.push_back(makePhotoSize(makeFile(1, 20 * 1024), 320, 240));
        sizes.push_back(makePhotoSize(makeFile(2, 100 * 1024), 800, 600));
        sizes.push_back(makePhotoSize(makeFile(3, originalKb * 1024), originalWidth, originalWidth * 3 / 4));
        object_ptr<photo> picture = makePhotoWithSizes(std::move(sizes));
        const file *chosen = chooseShownPhotoSize(picture.get(), 500, limitKb);
        return chosen ? chosen->id_ : 0;
    };
    EXPECT_EQ(3, choose(898, 120, 0));  // 800 is 89.09% of it
    EXPECT_EQ(2, choose(899, 120, 0));  // and 88.99% of this
    EXPECT_EQ(2, choose(1280, 200, 0));
    // Not past the limit on what is fetched unasked
    EXPECT_EQ(3, choose(850, 120, 150));
    EXPECT_EQ(2, choose(850, 200, 150));
    EXPECT_EQ(2, choose(850, 120, 10)); // as all of them are
}

// What /paste reads with xclip outside Pidgin, attached to the message written after
class PasteTest: public CommTest {
protected:
    // xclip, answering for the clipboard's types as the script given for them does
    void paste(const char *targets, const char *uriList);
};

void PasteTest::paste(const char *targets, const char *uriList)
{
    gchar *dir = g_dir_make_tmp("paste-test-XXXXXX", nullptr);
    ASSERT_NE(nullptr, dir);
    std::string script = std::string(dir) + "/xclip";
    std::string text   = std::string("#!/bin/sh\n"
                                     "case \"$4\" in\n"
                                     "TARGETS) printf '") + targets + "';;\n"
                         "text/uri-list) printf '" + uriList + "';;\n"
                         "*) exit 1;;\n"
                         "esac\n";
    ASSERT_TRUE(g_file_set_contents(script.c_str(), text.c_str(), -1, nullptr));
    g_chmod(script.c_str(), 0755);
    std::string path = getenv("PATH") ? getenv("PATH") : "";
    setenv("PATH", (std::string(dir) + ":" + path).c_str(), 1);

    PurpleConversation *conv = purple_find_conversation_with_account(PURPLE_CONV_TYPE_IM, purpleUserName(0).c_str(),
                                                                     account);
    if (!conv)
        conv = purple_conversation_new(PURPLE_CONV_TYPE_IM, account, purpleUserName(0).c_str());
    prpl.discardEvents();
    prpl.runCommand("paste", conv, {});

    setenv("PATH", path.c_str(), 1);
    g_unlink(script.c_str());
    g_rmdir(dir);
    g_free(dir);
}

// Files copied, said by their placeholders; written into the message, they go as an album, captioned
// by what follows them, after the text before them
TEST_F(PasteTest, FilesAsAlbum)
{
    loginWithOneContact();
    gchar *dir = g_dir_make_tmp("paste-album-XXXXXX", nullptr);
    ASSERT_NE(nullptr, dir);
    std::string a = std::string(dir) + "/a.pdf";
    std::string b = std::string(dir) + "/b.pdf";
    for (const std::string &file: {a, b})
        ASSERT_TRUE(g_file_set_contents(file.c_str(), "%PDF-1.4\n", -1, nullptr));

    std::string list = "file://" + a + "\\r\\nfile://" + b + "\\r\\n";
    paste("TARGETS\\ntext/uri-list\\n", list.c_str());
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), "",
        "Pasted [a.pdf#1], [b.pdf#2]: write it into the message, where it goes, to send it there.",
        (PurpleMessageFlags)(PURPLE_MESSAGE_SYSTEM | PURPLE_MESSAGE_NO_LOG), 0
    ));

    ASSERT_EQ(0, pluginInfo().send_im(connection, purpleUserName(0).c_str(), "Here: [a.pdf#1]\n[b.pdf#2] Both",
                                      PURPLE_MESSAGE_SEND));
    auto album = make_object<sendMessageAlbum>();
    album->chat_id_ = chatIds[0];
    album->input_message_contents_.push_back(makeInputMessageDocument(make_object<inputFileLocal>(a),
                                                                      nullptr, false, make_object<formattedText>()));
    album->input_message_contents_.push_back(makeInputMessageDocument(
        make_object<inputFileLocal>(b), nullptr, false,
        make_object<formattedText>("Both", std::vector<object_ptr<textEntity>>())));
    tgl.verifyRequests({
        makeSendMessage(chatIds[0], 0, nullptr, nullptr, nullptr, make_object<inputMessageText>(
            make_object<formattedText>("Here: ", std::vector<object_ptr<textEntity>>()), nullptr, false)),
        std::move(album)
    });

    for (const std::string &file: {a, b})
        g_unlink(file.c_str());
    g_rmdir(dir);
    g_free(dir);
}

// A file pasted again keeps its number, and another of the same name gets one of its own
TEST_F(PasteTest, SameName)
{
    loginWithOneContact();
    paste("TARGETS\\ntext/uri-list\\n", "file:///path/a.pdf\\r\\n");
    prpl.discardEvents();
    paste("TARGETS\\ntext/uri-list\\n", "file:///path/a.pdf\\r\\nfile:///other/a.pdf\\r\\n");
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), "",
        "Pasted [a.pdf#1], [a.pdf#2]: write it into the message, where it goes, to send it there.",
        (PurpleMessageFlags)(PURPLE_MESSAGE_SYSTEM | PURPLE_MESSAGE_NO_LOG), 0
    ));
}

// A picture pasted, sent as a file, goes with the thumbnail made of it meanwhile; as a picture, with none
TEST_F(PasteTest, PictureAsFileThumbnail)
{
    FakeThumbnails thumbnails;
    loginWithOneContact();
    paste("TARGETS\\ntext/uri-list\\n", ("file://" + thumbnails.picture + "\\r\\n").c_str());
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), "",
        "Pasted [Image#1] (or [photo.png#1], as a file): write it into the message, where it goes, to send it there.",
        (PurpleMessageFlags)(PURPLE_MESSAGE_SYSTEM | PURPLE_MESSAGE_NO_LOG), 0
    ));
    thumbnails.wait();

    ASSERT_EQ(0, pluginInfo().send_im(connection, purpleUserName(0).c_str(), "[photo.png#1]", PURPLE_MESSAGE_SEND));
    tgl.verifyRequest(*makeSendMessage(chatIds[0], 0, nullptr, nullptr, nullptr,
                                       makeInputMessageDocument(make_object<inputFileLocal>(thumbnails.picture),
                                                                thumbnails.expected(), false,
                                                                make_object<formattedText>())));
    ASSERT_EQ(0, pluginInfo().send_im(connection, purpleUserName(0).c_str(), "[Image#1]", PURPLE_MESSAGE_SEND));
    tgl.verifyRequest(*makeSendMessage(chatIds[0], 0, nullptr, nullptr, nullptr,
                                       makeInputMessagePhoto(make_object<inputFileLocal>(thumbnails.picture),
                                                             nullptr, std::vector<std::int32_t>(), 0, 0,
                                                             make_object<formattedText>(), false, nullptr, false)));
}

// Files go as what their content is, whatever their names say: a picture and a video together, as
// an album, and what is neither as a document, apart
TEST_F(PasteTest, KindsByContent)
{
    loginWithOneContact();
    gchar *dir = g_dir_make_tmp("paste-kinds-XXXXXX", nullptr);
    ASSERT_NE(nullptr, dir);
    std::string photo = std::string(dir) + "/photo.pdf";
    std::string video = std::string(dir) + "/movie.txt";
    std::string notes = std::string(dir) + "/notes.png";
    static const char png[] = "\x89PNG\r\n\x1a\n\0\0\0\rIHDR";
    static const char mp4[] = "\0\0\0\x20" "ftypisom\0\0\x02\0isomiso2avc1mp41";
    ASSERT_TRUE(g_file_set_contents(photo.c_str(), png, sizeof(png) - 1, nullptr));
    ASSERT_TRUE(g_file_set_contents(video.c_str(), mp4, sizeof(mp4) - 1, nullptr));
    ASSERT_TRUE(g_file_set_contents(notes.c_str(), "Notes, of no picture at all\n", -1, nullptr));

    std::string list = "file://" + photo + "\\r\\nfile://" + video + "\\r\\nfile://" + notes + "\\r\\n";
    paste("TARGETS\\ntext/uri-list\\n", list.c_str());
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), "",
        "Pasted [Image#1] (or [photo.pdf#1], as a file), [Video#2] (or [movie.txt#2], as a file), [notes.png#3]: "
        "write it into the message, where it goes, to send it there.",
        (PurpleMessageFlags)(PURPLE_MESSAGE_SYSTEM | PURPLE_MESSAGE_NO_LOG), 0
    ));

    ASSERT_EQ(0, pluginInfo().send_im(connection, purpleUserName(0).c_str(), "[image#1] [Video#2] [notes.png#3]",
                                      PURPLE_MESSAGE_SEND));
    auto album = make_object<sendMessageAlbum>();
    album->chat_id_ = chatIds[0];
    album->input_message_contents_.push_back(makeInputMessagePhoto(
        make_object<inputFileLocal>(photo), nullptr, std::vector<std::int32_t>(), 0, 0,
        make_object<formattedText>(), false, nullptr, false));
    album->input_message_contents_.push_back(makeInputMessageVideo(make_object<inputFileLocal>(video),
                                                                   make_object<formattedText>()));
    tgl.verifyRequests({
        std::move(album),
        makeSendMessage(chatIds[0], 0, nullptr, nullptr, nullptr,
                        makeInputMessageDocument(make_object<inputFileLocal>(notes), nullptr, false,
                                                 make_object<formattedText>()))
    });

    // By its name, the picture goes as a file, as it is
    ASSERT_EQ(0, pluginInfo().send_im(connection, purpleUserName(0).c_str(), "[photo.pdf#1]", PURPLE_MESSAGE_SEND));
    tgl.verifyRequest(*makeSendMessage(chatIds[0], 0, nullptr, nullptr, nullptr,
                                       makeInputMessageDocument(make_object<inputFileLocal>(photo), nullptr, false,
                                                                make_object<formattedText>())));

    // A file gone by the time the message is sent: nothing of it is
    g_unlink(notes.c_str());
    ASSERT_EQ(0, pluginInfo().send_im(connection, purpleUserName(0).c_str(), "Notes: [notes.png#3]",
                                      PURPLE_MESSAGE_SEND));
    tgl.verifyNoRequests();
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), purpleUserName(0),
        "The message is not sent: [notes.png#3] is gone from " + notes + ".",
        PURPLE_MESSAGE_SYSTEM, 0
    ));

    for (const std::string &file: {photo, video, notes})
        g_unlink(file.c_str());
    g_rmdir(dir);
    g_free(dir);
}

// An Ogg page: capture pattern, version, type, granule position, serial number, sequence, CRC (not
// checked), one segment of the length of the packet, which follows
static std::string makeOggPage(unsigned type, uint64_t granule, unsigned sequence, const std::string &packet)
{
    std::string result("OggS", 4);
    result += '\0';
    result += char(type);
    for (int b = 0; b < 8; b++)
        result += char((granule >> (8 * b)) & 0xFF);
    result += std::string("\1\0\0\0", 4);
    result += char(sequence);
    result += std::string(3, '\0');
    result += std::string(4, '\0');
    result += '\1';
    result += char(packet.size());
    return result + packet;
}

// An Opus recording: its headers, its first audio page, of one 20 ms packet, and its last, at the
// granule position, counted from where the recording begins, which need not be 0
static std::string makeOpusFile(uint64_t lastGranule, uint64_t origin = 0)
{
    // Version 1, one channel, 312 samples to skip, recorded at 48 kHz, no gain, mapping 0
    std::string opusHead("OpusHead\1\1\x38\x01\x80\xbb\0\0\0\0\0", 19);
    std::string packet("\xf8\xff", 2);
    return makeOggPage(2, 0, 0, opusHead) + makeOggPage(0, 0, 1, std::string("OpusTags\0\0\0\0\0\0\0\0", 16)) +
           makeOggPage(0, origin + 960, 2, packet) + makeOggPage(4, origin + lastGranule, 3, packet);
}

// An Opus recording goes as a voice message, by its content, its length read from its last page;
// Vorbis, though in Ogg too, goes as a file
TEST_F(PasteTest, VoiceByContent)
{
    loginWithOneContact();
    gchar *dir = g_dir_make_tmp("paste-voice-XXXXXX", nullptr);
    ASSERT_NE(nullptr, dir);
    std::string voice  = std::string(dir) + "/note.dat";
    std::string vorbis = std::string(dir) + "/song.ogg";
    std::string cut    = std::string(dir) + "/cut.dat";
    std::string content = makeOpusFile(312 + 48000 * 3 - 100);
    ASSERT_TRUE(g_file_set_contents(voice.c_str(), content.data(), content.size(), nullptr));
    // Cut out of a longer one, ten seconds in: as long all the same
    std::string cutContent = makeOpusFile(312 + 48000 * 3 - 100, 48000 * 10);
    ASSERT_TRUE(g_file_set_contents(cut.c_str(), cutContent.data(), cutContent.size(), nullptr));
    std::string vorbisHead("\x01vorbis\0\0\0\0\x01\x44\xac\0\0\0\0\0\0\0\xee\x02\0\0\0\0\0\0\xb8\x01", 30);
    std::string vorbisContent = makeOggPage(2, 0, 0, vorbisHead);
    ASSERT_TRUE(g_file_set_contents(vorbis.c_str(), vorbisContent.data(), vorbisContent.size(), nullptr));

    std::string list = "file://" + voice + "\\r\\nfile://" + vorbis + "\\r\\nfile://" + cut + "\\r\\n";
    paste("TARGETS\\ntext/uri-list\\n", list.c_str());
    prpl.verifyEvents(ConversationWriteEvent(
        purpleUserName(0), "",
        "Pasted [Voice#1] (or [note.dat#1], as a file), [song.ogg#2], [Voice#3] (or [cut.dat#3], as a file): "
        "write it into the message, where it goes, to send it there.",
        (PurpleMessageFlags)(PURPLE_MESSAGE_SYSTEM | PURPLE_MESSAGE_NO_LOG), 0
    ));

    // Alone, though next to another; three seconds, rounded up
    ASSERT_EQ(0, pluginInfo().send_im(connection, purpleUserName(0).c_str(), "[Voice#1] [song.ogg#2]",
                                      PURPLE_MESSAGE_SEND));
    tgl.verifyRequests({
        makeSendMessage(chatIds[0], 0, nullptr, nullptr, nullptr,
                        makeInputMessageVoiceNote(make_object<inputFileLocal>(voice), 3, make_object<formattedText>())),
        makeSendMessage(chatIds[0], 0, nullptr, nullptr, nullptr,
                        makeInputMessageDocument(make_object<inputFileLocal>(vorbis), nullptr, false,
                                                 make_object<formattedText>()))
    });

    ASSERT_EQ(0, pluginInfo().send_im(connection, purpleUserName(0).c_str(), "[Voice#3]", PURPLE_MESSAGE_SEND));
    tgl.verifyRequest(*makeSendMessage(chatIds[0], 0, nullptr, nullptr, nullptr,
                                       makeInputMessageVoiceNote(make_object<inputFileLocal>(cut), 3,
                                                                 make_object<formattedText>())));

    // By its name, as a file
    ASSERT_EQ(0, pluginInfo().send_im(connection, purpleUserName(0).c_str(), "[note.dat#1]", PURPLE_MESSAGE_SEND));
    tgl.verifyRequest(*makeSendMessage(chatIds[0], 0, nullptr, nullptr, nullptr,
                                       makeInputMessageDocument(make_object<inputFileLocal>(voice), nullptr, false,
                                                                make_object<formattedText>())));

    for (const std::string &file: {voice, vorbis, cut})
        g_unlink(file.c_str());
    g_rmdir(dir);
    g_free(dir);
}

// A photo of ours, shown as it is sent, is uploaded: that is no edit, nor is it shown again
TEST_F(FileTransferTest, SentPhotoUploaded)
{
    const int32_t date   = 10001;
    const int32_t fileId = 1234;
    loginWithOneContact();

    auto makeContent = [fileId](const char *uniqueId, bool uploaded) {
        std::vector<object_ptr<photoSize>> sizes;
        sizes.push_back(makePhotoSize(make_object<file>(
                fileId, 10000, 10000,
                make_object<localFile>("/path", true, true, false, true, 0, 10000, 10000),
                make_object<remoteFile>(uploaded ? "beh" : "", uniqueId, !uploaded, uploaded, uploaded ? 10000 : 0)
            ), 640, 480));
        return makeMessagePhoto(make_object<photo>(false, nullptr, std::move(sizes)),
                                make_object<formattedText>("", std::vector<object_ptr<textEntity>>()),
                                false, false, false);
    };
    tgl.update(make_object<updateNewMessage>(makeMessage(1, selfId, chatIds[0], true, date, makeContent("", false))));
    prpl.discardEvents();
    tgl.verifyRequest(viewMessages(chatIds[0], {1}, nullptr, true));

    tgl.update(make_object<td::td_api::updateMessageContent>(chatIds[0], 1, makeContent("bleh", true)));
    prpl.verifyNoEvents();
    tgl.verifyNoRequests();
}

// A message's media, edited, goes by a placeholder, as pasted things do: kept, the caption alone is
// edited; another put in its place replaces it; taken out, or with more put in, the edit is refused
TEST_F(PasteTest, MediaEdited)
{
    loginWithOneContact();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const ChatId    chat    = ChatId::fromString(std::to_string(chatIds[0]).c_str());
    const MessageId message = MessageId::fromString("1");

    gchar *dir = g_dir_make_tmp("media-edit-XXXXXX", nullptr);
    ASSERT_NE(nullptr, dir);
    std::string photo = std::string(dir) + "/photo.jpg";
    std::string doc   = std::string(dir) + "/doc.pdf";
    std::string later = std::string(dir) + "/image-3.jpg";
    for (const std::string &file: {photo, doc, later})
        ASSERT_TRUE(g_file_set_contents(file.c_str(), "\xff\xd8\xff\xe0", 4, nullptr));
    std::string list = "file://" + doc + "\\r\\n";
    paste("TARGETS\\ntext/uri-list\\n", list.c_str());
    prpl.discardEvents();

    SentMedia media;
    media.present  = true;
    media.kind     = AttachmentKind::Photo;
    media.fileId   = 99;
    media.path     = photo;
    media.mimeType = "image/jpeg";
    auto edit = [&](const char *text) {
        client->askEditMessage(chat, message, "caption", "caption", true, 0, media);
        prpl.verifyEvents(RequestInputEvent(nullptr, account, nullptr, nullptr));
        prpl.inputEnter(text);
    };

    // The photo kept, which is #2, the document being #1
    edit("[Image#2] new caption");
    tgl.verifyRequest(editMessageCaption(chatIds[0], 1, nullptr, makeFormattedText("new caption"), false));
    tgl.reply(make_object<error>(400, "whatever"));
    prpl.discardEvents();

    // The document in its place
    edit("[doc.pdf#1] with the document");
    {
        auto request = make_object<editMessageMedia>();
        request->chat_id_    = chatIds[0];
        request->message_id_ = 1;
        request->input_message_content_ = makeInputMessageDocument(make_object<inputFileLocal>(doc), nullptr, false,
                                                                   makeFormattedText("with the document"));
        tgl.verifyRequest(*request);
    }

    // Neither the media taken out, nor more of it
    for (const char *text: {"just a caption", "[Image#2] [doc.pdf#1] both"}) {
        edit(text);
        tgl.verifyNoRequests();
        prpl.verifyEvents(ConversationWriteEvent(
            purpleUserName(0), purpleUserName(0),
            *text == 'j' ? "The message is left as it was: Telegram takes no picture, video or file out of a "
                           "message; it can be replaced, or the message deleted."
                         : "The message is left as it was: A message holds one picture, video or file, which can "
                           "be replaced, but no more.",
            PURPLE_MESSAGE_ERROR, 0));
    }

    // Media not here yet is fetched first: as a file of the name made for it, being the fetched one's
    SentMedia remote = media;
    remote.fileId = 100;
    remote.path   = "";
    client->askEditMessage(chat, MessageId::fromString("2"), "", "", true, 0, remote);
    prpl.verifyEvents(RequestInputEvent(nullptr, account, nullptr, nullptr));
    prpl.inputEnter("[image-3.jpg#3]");
    tgl.verifyRequest(downloadFile(100, 32, 0, 0, true));
    tgl.reply(::makeFile(100, 4, later));
    {
        auto request = make_object<editMessageMedia>();
        request->chat_id_    = chatIds[0];
        request->message_id_ = 2;
        request->input_message_content_ = makeInputMessageDocument(make_object<inputFileLocal>(later), nullptr, false,
                                                                   makeFormattedText(""));
        tgl.verifyRequest(*request);
    }

    for (const std::string &file: {photo, doc, later})
        g_unlink(file.c_str());
    g_rmdir(dir);
    g_free(dir);
}

// A file sent by file transfer goes as a document, whatever it is; with the account set to send
// files by their content, as what that is, as a pasted one does, whatever its name: a recording as a
// voice message, with its length, a video as a video, a picture as a photo, each uploaded as such
TEST_F(FileTransferTest, SendFile_ByContent)
{
    loginWithOneContact();
    gchar *dir = g_dir_make_tmp("send-kinds-XXXXXX", nullptr);
    ASSERT_NE(nullptr, dir);
    std::string voice = std::string(dir) + "/note.bin";
    std::string video = std::string(dir) + "/movie.ogg";
    std::string photo = std::string(dir) + "/picture.mp4";
    std::string notes = std::string(dir) + "/notes.png";
    std::string opus  = makeOpusFile(312 + 48000 * 12 - 100);
    static const char png[] = "\x89PNG\r\n\x1a\n\0\0\0\rIHDR";
    static const char mp4[] = "\0\0\0\x20" "ftypisom\0\0\x02\0isomiso2avc1mp41";
    ASSERT_TRUE(g_file_set_contents(voice.c_str(), opus.data(), opus.size(), nullptr));
    ASSERT_TRUE(g_file_set_contents(video.c_str(), mp4, sizeof(mp4) - 1, nullptr));
    ASSERT_TRUE(g_file_set_contents(photo.c_str(), png, sizeof(png) - 1, nullptr));
    ASSERT_TRUE(g_file_set_contents(notes.c_str(), "Notes, of no picture at all\n", -1, nullptr));

    for (const std::string &file: {voice, video, photo, notes})
        confirmSent(sendFile(file, make_object<fileTypeDocument>(),
                             makeInputMessageDocument(make_object<inputFileId>(1234), nullptr, false,
                                                      make_object<formattedText>())),
                    file);

    purple_account_set_bool(account, "send-files-by-content", TRUE);
    confirmSent(sendFile(voice, make_object<fileTypeVoiceNote>(),
                         makeInputMessageVoiceNote(make_object<inputFileId>(1234), 12,
                                                   make_object<formattedText>())),
                voice);
    confirmSent(sendFile(video, make_object<fileTypeVideo>(),
                         makeInputMessageVideo(make_object<inputFileId>(1234), make_object<formattedText>())),
                video);
    confirmSent(sendFile(photo, make_object<fileTypePhoto>(),
                         makeInputMessagePhoto(make_object<inputFileId>(1234), nullptr, std::vector<std::int32_t>(),
                                               0, 0, make_object<formattedText>(), false, nullptr, false)),
                photo);
    confirmSent(sendFile(notes, make_object<fileTypeDocument>(),
                         makeInputMessageDocument(make_object<inputFileId>(1234), nullptr, false,
                                                  make_object<formattedText>())),
                notes);

    for (const std::string &file: {voice, video, photo, notes})
        g_unlink(file.c_str());
    g_rmdir(dir);
    g_free(dir);
}

// The account action opens TDLib's folder of the account, where downloads go, as a file's link is
TEST_F(FileTransferTest, OpenDownloadsFolder)
{
    login();
    PurpleTdClient *client = PurpleTdClient::findConnected(("+" + selfPhoneNumber).c_str());
    ASSERT_NE(nullptr, client);
    const std::string folder = std::string(purple_user_dir()) + "/" + config::configSubdir + "/+" + selfPhoneNumber;
    const std::string away   = folder + ".away";
    ASSERT_EQ(0, g_mkdir_with_parents(folder.c_str(), 0700));

    client->openDownloadsFolder();
    prpl.verifyEvents(NotifyUriEvent("file://" + folder));

    // Not made yet: said so
    takeLastNotifyMessage();
    ASSERT_EQ(0, g_rename(folder.c_str(), away.c_str()));
    client->openDownloadsFolder();
    ASSERT_EQ(0, g_rename(away.c_str(), folder.c_str()));
    prpl.verifyNoEvents();
    ASSERT_EQ(std::string(config::pluginName) + "\nCannot open the folder of downloaded files\nThere is no folder " +
                  folder + " yet.",
              takeLastNotifyMessage());
}
