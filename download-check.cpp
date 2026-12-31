#include "download-check.h"
#include "buildopt.h"
#include "clipboard.h"
#include "config.h"
#include "format.h"
#include "translate.h"
#include <purple.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <algorithm>
#include <iterator>
#include <set>
#include <vector>
#if defined(__APPLE__) || (!defined(HAVE_EXTATTR_SET_FILE) && defined(HAVE_SETXATTR))
#include <sys/xattr.h>
#elif defined(HAVE_EXTATTR_SET_FILE)
#include <sys/types.h>
#include <sys/extattr.h>
#endif

// Shared-mime-info's types of programs, and of what starts one: a file of one of these, or of a kind
// of one, as scripts are kinds of executables
static const char *const PROGRAM_TYPES[] = {
    "application/x-executable", "application/x-sharedlib", "application/x-pie-executable",
    "application/x-desktop", "application/x-ms-shortcut", "application/x-msi",
    "application/vnd.android.package-archive", "application/x-java-archive",
};

static const char SCRIPT_TYPE[] = "application/x-shellscript";

// What publishes the files marked
static const char MARK_PUBLISHER[] = "tdlib-purple";

// A MIME type without its parameters, such as a charset, which say nothing of what the file is
static std::string getBaseType(const std::string &mimeType)
{
    std::string base = mimeType.substr(0, mimeType.find(';'));
    base.erase(0, base.find_first_not_of(" \t"));
    base.erase(base.find_last_not_of(" \t") + 1);
    std::transform(base.begin(), base.end(), base.begin(), [](char c) { return g_ascii_tolower(c); });
    return base;
}

// The MIME type as GIO's content type, if shared-mime-info knows it, aliases resolved; empty if it
// does not, or the type says nothing, as such cannot be compared
static std::string getKnownType(const std::string &mimeType)
{
    static std::set<std::string> registered;
    if (registered.empty()) {
        GList *types = g_content_types_get_registered();
        for (GList *item = types; item; item = item->next)
            registered.insert(static_cast<const char *>(item->data));
        g_list_free_full(types, g_free);
    }

    std::string base = getBaseType(mimeType);
    if (base.empty() || (base == "application/octet-stream"))
        return "";
    gchar      *type   = g_content_type_from_mime_type(base.c_str());
    std::string result = (type && registered.count(type)) ? type : "";
    g_free(type);
    return result;
}

static bool isProgram(const std::string &type)
{
    for (const char *program: PROGRAM_TYPES) {
        std::string known = getKnownType(program);
        if (!known.empty() && g_content_type_is_a(type.c_str(), known.c_str()))
            return true;
    }
    return false;
}

// A program by its first bytes, where GIO tells nothing of it, as on Windows, which guesses only by
// names: a Windows or DOS program, an ELF or Mach-O one, or a script; its MIME type, or empty
static std::string findProgramStart(const std::string &path)
{
    static const struct {
        const char *start;
        size_t      length;
        const char *type;
    } PROGRAM_STARTS[] = {
        {"MZ",               2, "application/x-msdownload"},
        {"\x7f" "ELF",       4, "application/x-executable"},
        {"\xfe\xed\xfa\xce", 4, "application/x-mach-binary"},
        {"\xfe\xed\xfa\xcf", 4, "application/x-mach-binary"},
        {"\xce\xfa\xed\xfe", 4, "application/x-mach-binary"},
        {"\xcf\xfa\xed\xfe", 4, "application/x-mach-binary"},
        {"#!",               2, SCRIPT_TYPE},
    };
    char  start[4] = {};
    FILE *file     = g_fopen(path.c_str(), "rb");
    if (!file)
        return "";
    size_t length = fread(start, 1, sizeof(start), file);
    fclose(file);
    for (const auto &program: PROGRAM_STARTS)
        if ((length >= program.length) && !memcmp(start, program.start, program.length))
            return program.type;
    return "";
}

// Said to be something other than a program. A type the system does not know, as most are on Windows,
// is so if not listed as a program's here, for a program itself; for a script, whose types are many, it
// is not known to be.
static bool isStatedOther(const std::string &statedType, bool isScript)
{
    std::string known = getKnownType(statedType);
    if (!known.empty())
        return !isProgram(known);
    static const char *const WINDOWS_PROGRAM_TYPES[] = {
        "application/x-msdownload", "application/x-ms-dos-executable", "application/x-dosexec",
        "application/x-msdos-program", "application/x-exe", "application/exe", "application/x-winexe",
        "application/vnd.microsoft.portable-executable", "application/x-mach-binary",
    };
    std::string base   = getBaseType(statedType);
    auto        isBase = [&base](const char *type) { return base == type; };
    return !isScript && !base.empty() && (base != "application/octet-stream") &&
           std::none_of(std::begin(PROGRAM_TYPES), std::end(PROGRAM_TYPES), isBase) &&
           std::none_of(std::begin(WINDOWS_PROGRAM_TYPES), std::end(WINDOWS_PROGRAM_TYPES), isBase);
}

// One of the two is a kind of the other: a word processor's document is a ZIP archive, CSV is text
static bool isSameKind(const std::string &first, const std::string &second)
{
    return g_content_type_is_a(first.c_str(), second.c_str()) ||
           g_content_type_is_a(second.c_str(), first.c_str());
}

FileFinding inspectDownload(const std::string &path, const std::string &statedType, int64_t statedSize)
{
    FileFinding              result;
    std::vector<std::string> notes;
    result.path = path;

    GStatBuf status;
    if ((statedSize > 0) && (g_stat(path.c_str(), &status) == 0) && (status.st_size != statedSize))
        // TRANSLATOR: Note on a file downloaded, next to its link. Arguments are the sizes in bytes.
        notes.push_back(formatMessage(_("said to be {0} bytes, but {1}"),
                                      {std::to_string(statedSize), std::to_string(status.st_size)}));

    // By its first bytes alone, as shared-mime-info knows them
    std::string detectedMime = guessMimeType(path);
    std::string detected     = getKnownType(detectedMime);
    std::string stated       = getKnownType(statedType);
    bool        program      = !detected.empty() && isProgram(detected);
    std::string programMime  = findProgramStart(path);
    // Windows' GIO takes anything printable for text, a script too
    if (!program && !programMime.empty()) {
        detectedMime = programMime;
        program      = true;
    }
    if (program) {
        if (!isStatedOther(statedType, programMime == SCRIPT_TYPE))
            // TRANSLATOR: Note on a file downloaded, next to its link. Argument is a MIME type, such as application/x-executable.
            notes.push_back(formatMessage(_("a program ({}): do not open programs from strangers"), detectedMime));
        else {
            result.disguised = true;
            // TRANSLATOR: Note on a file downloaded, next to its link and the MIME type its sender gave. Argument is the MIME type found.
            notes.push_back(formatMessage(_("really a program ({})"), detectedMime));
        }
    } else if (!detected.empty() && !stated.empty() && !isSameKind(stated, detected))
        // TRANSLATOR: Note on a file downloaded, next to its link and the MIME type its sender gave. Argument is the MIME type found.
        notes.push_back(formatMessage(_("seems to be {}"), detectedMime));

    for (const std::string &note: notes)
        result.note += (result.note.empty() ? "" : "; ") + note;
    if (!result.note.empty())
        purple_debug_warning(config::pluginId, "%s: %s\n", path.c_str(), result.note.c_str());
    return result;
}

// From marker to marker, over the length each part gives, or, of what is encoded, to the next marker in
// it, up to the end's
static bool isWholeJpeg(const std::string &content)
{
    enum { START = 0xD8, END = 0xD9, SCAN = 0xDA, TEMPORARY = 0x01, FIRST_RESTART = 0xD0, LAST_RESTART = 0xD7 };
    auto   byteAt = [&content](size_t at) { return static_cast<unsigned char>(content[at]); };
    size_t size   = content.size();
    bool   scan   = false; // had one
    if ((size < 3) || (byteAt(0) != 0xFF) || (byteAt(1) != START))
        return false;
    for (size_t at = 2; at + 1 < size;) {
        if (byteAt(at) != 0xFF)
            return false;
        unsigned char marker = byteAt(at + 1);
        // Any number of them may precede a marker
        if (marker == 0xFF) {
            at++;
            continue;
        }
        if (marker == END)
            return scan;
        at += 2;
        if ((marker == TEMPORARY) || ((marker >= FIRST_RESTART) && (marker <= LAST_RESTART)))
            continue;
        if (at + 2 > size)
            return false;
        size_t length = byteAt(at) * 256U + byteAt(at + 1);
        if (length < 2)
            return false;
        at += length;
        if (marker != SCAN)
            continue;
        scan = true;
        // One that is data, not a marker, is followed by a zero, and one that only precedes a marker by
        // another
        while ((at + 1 < size) && ((byteAt(at) != 0xFF) || (byteAt(at + 1) == 0) || (byteAt(at + 1) == 0xFF) ||
                                   ((byteAt(at + 1) >= FIRST_RESTART) && (byteAt(at + 1) <= LAST_RESTART))))
            at++;
    }
    return false;
}

// Each part's name, of four letters, and length, least significant byte first, then as many bytes, and
// one more if that is odd: "RIFF", having "WEBP" and the others, of which one has the picture
static bool isWholeWebp(const std::string &content)
{
    enum { NAME = 4, HEADER = 8 };
    auto getLength = [&content](size_t at) {
        uint64_t length = 0;
        for (size_t byte = at + HEADER; byte-- > at + NAME;)
            length = length * 256 + static_cast<unsigned char>(content[byte]);
        return length;
    };
    if ((content.size() < HEADER + NAME) || content.compare(0, NAME, "RIFF") ||
        content.compare(HEADER, NAME, "WEBP"))
        return false;
    uint64_t end     = HEADER + getLength(0);
    bool     picture = false;
    if (end > content.size())
        return false;
    uint64_t at = HEADER + NAME;
    while (at + HEADER <= end) {
        std::string name   = content.substr(at, NAME);
        uint64_t    length = getLength(at);
        // Encoded with loss, without, or animated
        if (length && ((name == "VP8 ") || (name == "VP8L") || (name == "ANMF")))
            picture = true;
        at += HEADER + length + length % 2;
    }
    return picture && (at == end);
}

// A signature, then parts, each with its length, most significant byte first, its name, of four
// letters, as many bytes, and a checksum: the header first, the picture in one or more, the end last
static bool isWholePng(const std::string &content)
{
    enum { NAME = 4, HEADER = 8, CHECKSUM = 4 };
    static const char signature[] = "\x89PNG\r\n\x1A\n";
    const size_t      start       = sizeof(signature) - 1;
    if (content.compare(0, start, signature, start))
        return false;
    bool picture = false;
    for (uint64_t at = start; at + HEADER + CHECKSUM <= content.size();) {
        uint64_t length = 0;
        for (size_t byte = at; byte < at + NAME; byte++)
            length = length * 256 + static_cast<unsigned char>(content[byte]);
        std::string name = content.substr(at + NAME, NAME);
        if ((at == start) != (name == "IHDR"))
            return false;
        if (name == "IDAT")
            picture = picture || length;
        at += HEADER + length + CHECKSUM;
        if (name == "IEND")
            return picture && (at <= content.size());
    }
    return false;
}

bool isWholePicture(const std::string &content)
{
    return isWholeJpeg(content) || isWholeWebp(content) || isWholePng(content);
}

std::string checkFileName(const std::string &name, const std::string &statedType)
{
    std::string stated    = getKnownType(statedType);
    const char *extension = strrchr(name.c_str(), '.');
    if (stated.empty() || !extension)
        return "";

    // What the name says is all that is asked here, although GIO, without the content, may not be
    // sure of it: it is so for programs
    gchar      *guessed   = g_content_type_guess(name.c_str(), nullptr, 0, nullptr);
    gchar      *mime      = guessed ? g_content_type_get_mime_type(guessed) : nullptr;
    std::string named     = mime ? getKnownType(mime) : "";
    std::string namedMime = mime ? mime : "";
    g_free(mime);
    g_free(guessed);
    if (named.empty())
        return "";

    if (isProgram(named) && !isProgram(stated))
        // TRANSLATOR: Note on a file not yet downloaded, next to its link and the MIME type its sender gave. Argument is the end of its name, such as ".exe".
        return formatMessage(_("named {}, as programs are"), std::string(extension));
    if (!isSameKind(stated, named))
        // TRANSLATOR: Note on a file not yet downloaded, next to its link and the MIME type its sender gave. Arguments are the end of its name, such as ".zip", and the MIME type of files so named.
        return formatMessage(_("named {0}, as {1} is"), {extension, namedMime});
    return "";
}

#if !defined(_WIN32) && !defined(__APPLE__) && (defined(HAVE_EXTATTR_SET_FILE) || defined(HAVE_SETXATTR))
// One of freedesktop.org's common attributes, in the user's namespace
static bool setUserAttribute(const std::string &path, const char *name, const std::string &value)
{
#if defined(HAVE_EXTATTR_SET_FILE)
    return extattr_set_file(path.c_str(), EXTATTR_NAMESPACE_USER, name, value.data(), value.size()) >= 0;
#else
    std::string fullName = std::string("user.") + name;
    return setxattr(path.c_str(), fullName.c_str(), value.data(), value.size(), 0) == 0;
#endif
}
#endif

bool markDownload(const std::string &path, [[maybe_unused]] const std::string &origin, std::string &error)
{
    if (!g_file_test(path.c_str(), G_FILE_TEST_EXISTS))
        return true;
    bool marked = true;
#if defined(_WIN32)
    // The Mark of the Web, as browsers set it: a stream of the file's own, of the Internet zone, which
    // Explorer, SmartScreen and Office warn of
    std::string zone = "[ZoneTransfer]\r\nZoneId=3\r\n";
    if (!origin.empty())
        zone += "ReferrerUrl=" + origin + "\r\n";
    FILE *stream = g_fopen((path + ":Zone.Identifier").c_str(), "wb");
    marked = stream && (fwrite(zone.data(), 1, zone.size(), stream) == zone.size());
    if (stream && (fclose(stream) != 0))
        marked = false;
#elif defined(__APPLE__)
    // The quarantine, as browsers and Mail set it, which Gatekeeper asks about before a program is
    // opened: downloaded, when, and by what
    char value[64];
    snprintf(value, sizeof(value), "0081;%08lx;%s;", static_cast<unsigned long>(time(nullptr)), MARK_PUBLISHER);
    marked = setxattr(path.c_str(), "com.apple.quarantine", value, strlen(value), 0, 0) == 0;
#elif defined(HAVE_EXTATTR_SET_FILE) || defined(HAVE_SETXATTR)
    // Nothing heeds them yet, but they are where a file's origin is looked for
    marked = (origin.empty() || setUserAttribute(path, "xdg.origin.url", origin)) &&
             setUserAttribute(path, "xdg.publisher", MARK_PUBLISHER);
#endif
    if (!marked) {
        error = g_strerror(errno);
        purple_debug_warning(config::pluginId, "Could not mark %s as downloaded: %s\n", path.c_str(),
                             error.c_str());
    }
    return marked;
}
