#ifndef _FILE_TRANSFER_H
#define _FILE_TRANSFER_H

#include "account-data.h"

// TDLib's priorities run from 1, the lowest, to 32
enum {
    FILE_DOWNLOAD_PRIORITY       = 1,
    BACKGROUND_DOWNLOAD_PRIORITY = 1,
    // Someone is waiting for it, having clicked on its link
    OPEN_DOWNLOAD_PRIORITY       = 32,
};

// A request for the whole of a file; synchronous, its answer is the file once it is here
td::td_api::object_ptr<td::td_api::downloadFile> makeDownloadFile(int32_t fileId, int32_t priority,
                                                                   bool synchronous);
bool saveImage(int id, char **fileName);
// What a file sent by file transfer goes as: a document, or, if the account sends files by their
// content, what that is, as for a pasted one
AttachmentKind getSentFileKind(PurpleAccount *account, const std::string &path);
void startDocumentUpload(ChatId chatId, const std::string &filename, PurpleXfer *xfer,
                         TdAccountData &account,
                         TdTransceiver::ResponseCb response);
void uploadResponseError(PurpleXfer *xfer, const std::string &message, TdAccountData &account);
void startDocumentUploadProgress(ChatId chatId, PurpleXfer *xfer, AttachmentKind kind,
                                 std::shared_ptr<SentThumbnail> thumbnail, const td::td_api::file &file,
                                 TdAccountData &account,
                                 TdTransceiver::ResponseCb sendMessageResponse);
void downloadFileInline(int32_t fileId, ChatId chatId, TgMessageInfo &message,
                        const std::string &fileDescription,
                        td::td_api::object_ptr<td::td_api::file> thumbnail,
                        TdAccountData &account);
void updateFileTransferProgress(const td::td_api::file &file, TdAccountData &account, TdTransceiver::ResponseCb sendMessageResponse);

// The file saved through a transfer of libpurple's, marked, once saved, as come from the origin
void requestStandardDownload(ChatId chatId, const TgMessageInfo &message, const std::string &fileName,
                             const td::td_api::file &file, const std::string &origin, TdAccountData &account);
std::string getDownloadPath(const td::td_api::object_ptr<td::td_api::Object> &downloadResponse);

// Its size, or what it is expected to be if that is not known yet
int64_t  getFileSize64(const td::td_api::file &file);
// So, as libpurple's transfers take it
unsigned getFileSize(const td::td_api::file &file);
unsigned getFileSizeKb(const td::td_api::file &file);

template<typename DocumentType>
std::string makeDocumentDescription(const DocumentType *document)
{
    if (!document)
        // Unlikely error message not worth translating
        return "(faulty file)";
    return document->file_name_ + " [" + document->mime_type_ + "]";
}

template<typename DocumentType>
std::string getFileName(const DocumentType *document)
{
    return document->file_name_;
}

std::string getFileName(const td::td_api::voiceNote *document);
std::string getFileName(const td::td_api::videoNote *document);

std::string makeDocumentDescription(const td::td_api::voiceNote *document);
std::string makeDocumentDescription(const td::td_api::videoNote *document);
// Marked as the original where links to the other sizes Telegram has it in go with it
std::string makeDocumentDescription(const td::td_api::video *document, bool original);

#endif
