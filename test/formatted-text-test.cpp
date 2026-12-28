#include "fixture.h"
#include "receiving.h"
#include "client-utils.h"
#include "config.h"
#include "log-history.h"
#include "message-versions.h"
#include <glib/gstdio.h>
#ifndef _WIN32
#include <stdlib.h>
#include <unistd.h>
#endif

// Telegram's formatting, as markup Pidgin draws
TEST(FormattedText, Entities)
{
    auto format = [](const std::string &text, std::vector<object_ptr<textEntity>> entities) {
        return getMessageText(*make_object<formattedText>(text, std::move(entities)));
    };
    std::vector<object_ptr<textEntity>> list;

    // Nested, and ending together; markup characters escaped
    list.push_back(makeTextEntity(0, 8, make_object<textEntityTypeBold>()));
    list.push_back(makeTextEntity(5, 3, make_object<textEntityTypeItalic>()));
    ASSERT_EQ(std::string("<b>bold <i>&lt;it</i></b> plain"), format("bold <it plain", std::move(list)));

    // Offsets in UTF-16 units: the cat is two of them
    list.clear();
    list.push_back(makeTextEntity(3, 4, make_object<textEntityTypeStrikethrough>()));
    ASSERT_EQ(std::string("\U0001F63A <s>gone</s>"), format("\U0001F63A gone", std::move(list)));

    // A link with text of its own, code, a spoiler
    list.clear();
    list.push_back(makeTextEntity(0, 4, make_object<textEntityTypeTextUrl>("https://x.org/?a=<1>")));
    list.push_back(makeTextEntity(5, 2, make_object<textEntityTypeCode>()));
    list.push_back(makeTextEntity(8, 6, make_object<textEntityTypeSpoiler>()));
    ASSERT_EQ(std::string("<a href=\"https://x.org/?a=&lt;1&gt;\">site</a> <font face=\"monospace\">ls</font>"
                          " <font color=\"#808080\" back=\"#808080\">secret</font>"),
              format("site ls secret", std::move(list)));

    // A link to a file, or to a scheme of the plugin's own, is its text alone
    list.clear();
    list.push_back(makeTextEntity(0, 4, makeTextUrl("file:///etc/passwd")));
    list.push_back(makeTextEntity(5, 4, makeTextUrl("tdlib://x/1/2")));
    ASSERT_EQ(std::string("here link"), format("here link", std::move(list)));

    // A quote, each of its lines after a bar
    list.clear();
    list.push_back(makeTextEntity(5, 7, make_object<textEntityTypeBlockQuote>()));
    std::string bar = "<font color=\"#808080\">\xe2\x96\x8e</font> ";
    ASSERT_EQ("said\n" + bar + "one\n" + bar + "two\nend", format("said\none\ntwo\nend", std::move(list)));

    // Mentions and the like stay plain
    list.clear();
    list.push_back(makeTextEntity(0, 5, make_object<textEntityTypeMention>()));
    ASSERT_EQ(std::string("@user hi"), format("@user hi", std::move(list)));
}

// Pidgin's markup, as Telegram's formatting
TEST(FormattedText, FromMarkup)
{
    auto entities = [](const std::string &html) {
        object_ptr<formattedText> text = parseFormattedText(html);
        std::string result = text->text_;
        for (const auto &entity: text->entities_)
            result += " " + std::to_string(entity->offset_) + "+" + std::to_string(entity->length_) + ":" +
                      std::to_string(entity->type_->get_id());
        return result;
    };
    auto id = [](int32_t value) { return std::to_string(value); };

    // Nested and overlapping as Pidgin writes them; offsets in UTF-16 units, past the cat
    ASSERT_EQ("\U0001F63A bold italic 3+11:" + id(textEntityTypeBold::ID) + " 8+6:" + id(textEntityTypeItalic::ID),
              entities("\U0001F63A <b>bold <i>italic</i></b>"));
    // Line breaks, entities, styles of spans; font faces and colors dropped
    ASSERT_EQ("a < b\nc 6+1:" + id(textEntityTypeUnderline::ID) + " 6+1:" + id(textEntityTypeStrikethrough::ID),
              entities("<font color=\"#ff0000\">a &lt; b</font><br><span style=\"text-decoration: underline line-through;\">c</span>"));
    // A link with text of its own, and one that is its address
    object_ptr<formattedText> text = parseFormattedText("<a href=\"https://x.org/?a=1&amp;b=2\">site</a> "
                                                        "<a href=\"https://y.org\">https://y.org</a>");
    ASSERT_EQ("site https://y.org", text->text_);
    ASSERT_EQ(1u, text->entities_.size());
    ASSERT_EQ(textEntityTypeTextUrl::ID, text->entities_[0]->type_->get_id());
    ASSERT_EQ("https://x.org/?a=1&b=2", static_cast<const textEntityTypeTextUrl &>(*text->entities_[0]->type_).url_);

    // Pidgin writing it its own way is no change
    ASSERT_TRUE(isSameFormattedText(*parseFormattedText("<b>x</b> y"), *parseFormattedText("<B>x</B> y")));
    ASSERT_FALSE(isSameFormattedText(*parseFormattedText("<b>x</b> y"), *parseFormattedText("x y")));
}

// Which message a logged line is
TEST(LogMarker, RoundTrip)
{
    std::string html = "Meow" + makeLogMarker(MessageId::fromString("35577135104"));
    ASSERT_EQ(std::string("Meow<!--tdlib-message 35577135104-->"), html);
    MessageId id;
    ASSERT_TRUE(takeLogMarker(html, &id));
    ASSERT_EQ(std::string("Meow"), html);
    ASSERT_EQ(35577135104, id.value());
    ASSERT_FALSE(takeLogMarker(html, &id));

    // Saying when the message was sent
    html = "Meow" + makeLogMarker(MessageId::fromString("35577135104"), 1793000000);
    ASSERT_EQ(std::string("Meow<!--tdlib-message 35577135104 1793000000-->"), html);
    time_t sentAt = 0;
    ASSERT_TRUE(takeLogMarker(html, &id, &sentAt));
    ASSERT_EQ(std::string("Meow"), html);
    ASSERT_EQ(35577135104, id.value());
    ASSERT_EQ(1793000000, sentAt);

    html = "Meow" + makeLogMarker(MessageId::fromString("35577135104"));
    ASSERT_TRUE(takeLogMarker(html, &id, &sentAt));
    ASSERT_EQ(0, sentAt);

    // Ours, in a group, with the rest or without
    bool edited = true, own = true;
    html = "Meow" + makeLogMarker(MessageId::fromString("7"), 0, false, true);
    ASSERT_EQ(std::string("Meow<!--tdlib-message 7 own-->"), html);
    ASSERT_TRUE(takeLogMarker(html, &id, &sentAt, &edited, &own));
    ASSERT_EQ(7, id.value());
    ASSERT_EQ(0, sentAt);
    ASSERT_FALSE(edited);
    ASSERT_TRUE(own);
    html = "Meow" + makeLogMarker(MessageId::fromString("7"), 1793000000, true, true);
    ASSERT_EQ(std::string("Meow<!--tdlib-message 7 1793000000 own edited-->"), html);
    ASSERT_TRUE(takeLogMarker(html, &id, &sentAt, &edited, &own));
    ASSERT_EQ(1793000000, sentAt);
    ASSERT_TRUE(edited);
    ASSERT_TRUE(own);
    html = "Meow" + makeLogMarker(MessageId::fromString("7"), 0, true);
    ASSERT_TRUE(takeLogMarker(html, &id, &sentAt, &edited, &own));
    ASSERT_TRUE(edited);
    ASSERT_FALSE(own);
}

TEST(LogOnly, Taken)
{
    std::string html = makeLogOnly("Meow: <b>new</b>");
    ASSERT_EQ(std::string("<!--tdlib-log-only-->Meow: <b>new</b><!--/tdlib-log-only-->"), html);
    ASSERT_TRUE(takeLogOnly(html));
    ASSERT_EQ(std::string(), html);

    html = "Meow" + makeLogOnly(": new") + " and" + makeLogOnly(" more");
    ASSERT_TRUE(takeLogOnly(html));
    ASSERT_EQ(std::string("Meow and"), html);
    ASSERT_FALSE(takeLogOnly(html));

    // A sent poll, its answers log-only already: all of it taken
    html = makeLogOnly("Tea or coffee?" + makeLogOnly("\nTea\nCoffee") + "<!--tdlib-message 1 2-->");
    ASSERT_TRUE(takeLogOnly(html));
    ASSERT_EQ(std::string(), html);
}

TEST(LoggedLines, Parse)
{
    // As Pidgin's HTML logger writes them, after the line of the document's head, which reading
    // leaves out
    std::string content =
        "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(23:58:10)</span> <b>Ann:</b></span> Hi<!--tdlib-message 35577135104--><br>\n"
        "<span style=\"font-size: smaller\">(23:59:00)</span><b> <!--tdlib-log-only-->Ann edited the message from 23:58:10: Hello<!--/tdlib-log-only--></b><br>\n"
        "<span style=\"color: #16569E\"><span style=\"font-size: smaller\">(00:01:02)</span> <b>Me:</b></span> Bye<br>\n"
        "</p>\n"
        "</body>\n"
        "</html>\n";
    struct tm start = {};
    start.tm_year  = 2026 - 1900;
    start.tm_mon   = 9;
    start.tm_mday  = 28;
    start.tm_hour  = 23;
    start.tm_min   = 50;
    start.tm_isdst = -1;
    time_t logStart = mktime(&start);

    std::vector<LoggedLine> lines = parseLoggedLines(content, logStart);
    ASSERT_EQ(3u, lines.size());

    ASSERT_TRUE(lines[0].message);
    ASSERT_EQ(35577135104, lines[0].messageId.value());
    ASSERT_EQ(logStart + 8 * 60 + 10, lines[0].when);
    ASSERT_EQ(std::string("<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(23:58:10)</span> <b>Ann:</b></span> Hi"),
              lines[0].html);
    ASSERT_EQ(std::string("Hi"), lines[0].html.substr(lines[0].bodyStart));

    // A notice, which the tab did not show but the log keeps, all of it
    ASSERT_FALSE(lines[1].message);
    ASSERT_FALSE(lines[1].messageId.valid());
    ASSERT_EQ(std::string("<span style=\"font-size: smaller\">(23:59:00)</span><b> Ann edited the message from 23:58:10: Hello</b>"),
              lines[1].html);

    // Past midnight, on the next day
    ASSERT_TRUE(lines[2].message);
    ASSERT_EQ(logStart + 11 * 60 + 2, lines[2].when);
    ASSERT_EQ(std::string("Bye"), lines[2].html.substr(lines[2].bodyStart));

    // The last of a log Pidgin has closed, and that one only
    ASSERT_FALSE(lines[0].closing);
    ASSERT_FALSE(lines[1].closing);
    ASSERT_TRUE(lines[2].closing);
}

// A live location's points are the log's alone: Pidgin would show the comment they are in
TEST(LoggedLines, RoutePointsHidden)
{
    const std::string route = makeLoggedRoute(MessageId::fromString("1048576"),
                                              {{"50.450100", "30.523400", 1500000000}, {"50.450300", "30.523600", 1500000004}});
    ASSERT_FALSE(route.empty());
    std::vector<LoggedLine> lines = parseLoggedLines(
        "<span style=\"font-size: smaller\">(12:00:00)</span><b> It moved<!--tdlib-log-only-->" + route +
        "<!--/tdlib-log-only--></b><br>\n"
        "<span style=\"font-size: smaller\">(12:01:00)</span><b> <!--tdlib-log-only-->It is here" + route +
        "<!--/tdlib-log-only--></b><br>\n", 1500000000);
    ASSERT_EQ(2u, lines.size());
    EXPECT_EQ("<span style=\"font-size: smaller\">(12:00:00)</span><b> It moved</b>", lines[0].html);
    EXPECT_EQ("<span style=\"font-size: smaller\">(12:01:00)</span><b> It is here</b>", lines[1].html);
}

TEST(LoggedLines, SentLater)
{
    // Our message, logged as it was sent, long after it was written and after the line below; then
    // the next line, still on the same day
    struct tm start = {};
    start.tm_year  = 2026 - 1900;
    start.tm_mon   = 9;
    start.tm_mday  = 28;
    start.tm_hour  = 10;
    start.tm_isdst = -1;
    time_t      logStart = mktime(&start);
    time_t      written  = logStart - 3600;
    std::string content =
        "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(10:05:00)</span> <b>Ann:</b></span> Hi<!--tdlib-message 1048576--><br>\n"
        "<span style=\"color: #16569E\"><span style=\"font-size: smaller\">(09:00:00)</span> <b>Me:</b></span> <!--tdlib-log-only-->Bye" +
        makeLogMarker(MessageId::fromString("2097152"), written) + "<!--/tdlib-log-only--><br>\n"
        "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(10:06:00)</span> <b>Ann:</b></span> Hm<br>\n";
    std::vector<LoggedLine> lines = parseLoggedLines(content, logStart);
    ASSERT_EQ(3u, lines.size());

    ASSERT_TRUE(lines[1].message);
    ASSERT_EQ(2097152, lines[1].messageId.value());
    ASSERT_EQ(written, lines[1].when);
    ASSERT_EQ(std::string("Bye"), lines[1].html.substr(lines[1].bodyStart));
    ASSERT_EQ(logStart + 6 * 60, lines[2].when);
}

TEST(LoggedLines, SeveralLinesLong)
{
    // A message of several lines, its picture on the second and its marker at the end of the last;
    // then the document's end, which is no part of it
    struct tm start = {};
    start.tm_year  = 2026 - 1900;
    start.tm_mon   = 11;
    start.tm_mday  = 16;
    start.tm_hour  = 11;
    start.tm_isdst = -1;
    time_t      logStart = mktime(&start);
    std::string content =
        "<html><head><meta http-equiv=\"content-type\" content=\"text/html; charset=UTF-8\"></head><body>\n"
        "<span style=\"color: #16569E\"><span style=\"font-size: smaller\">(11:39:49)</span> <b>Me:</b></span> Forwarded:\n"
        "<img src='picture.jpg' alt='' />\n"
        "A caption<!--tdlib-message 36252418048--><br>\n"
        "<span style=\"font-size: smaller\">(11:40:39)</span><b> The message was deleted</b><br>\n"
        "</p>\n"
        "</body>\n"
        "</html>\n";
    std::vector<LoggedLine> lines = parseLoggedLines(content, logStart);
    ASSERT_EQ(2u, lines.size());

    ASSERT_TRUE(lines[0].message);
    ASSERT_EQ(36252418048, lines[0].messageId.value());
    ASSERT_EQ(std::string("Forwarded:\n<img src='picture.jpg' alt='' />\nA caption"),
              lines[0].html.substr(lines[0].bodyStart));
    ASSERT_EQ(std::string("<span style=\"font-size: smaller\">(11:40:39)</span><b> The message was deleted</b>"),
              lines[1].html);
    ASSERT_TRUE(lines[1].closing);
}

// A message's versions in the log: as sent; edited, as logged before the new version was marked; a
// reaction to it and another message, which are none; edited, marked; then edited past its text, the
// message logged again after the notice
TEST(MessageVersions, FromLog)
{
    struct tm start = {};
    start.tm_year  = 2026 - 1900;
    start.tm_mon   = 11;
    start.tm_mday  = 16;
    start.tm_hour  = 11;
    start.tm_isdst = -1;
    time_t      logStart = mktime(&start);
    std::string link     = "tdlib-message://%2B1/5/1048576";
    std::string content =
        "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(11:39:12)</span> <b>Ann:</b></span> Hi there<!--tdlib-message 1048576--><br>\n"
        "<span style=\"font-size: smaller\">(11:39:14)</span><b> <!--tdlib-log-only-->Ann edited the message from <a href=\"" + link + "\">11:39:12</a>: Hello there<!--/tdlib-log-only--></b><br>\n"
        "<span style=\"font-size: smaller\">(11:39:20)</span><b> Bob reacted to the message from <a href=\"" + link + "\">11:39:12</a></b><br>\n"
        "<span style=\"color: #16569E\"><span style=\"font-size: smaller\">(11:39:30)</span> <b>Bob:</b></span> Hi<!--tdlib-message 2097152--><br>\n"
        "<span style=\"font-size: smaller\">(11:40:00)</span><b> <!--tdlib-log-only-->Ann edited the message from <a href=\"" + link + "\">11:39:12</a>: <!--tdlib-edit-->Hello, <b>all</b><!--/tdlib-edit--><!--/tdlib-log-only--></b><br>\n"
        "<span style=\"font-size: smaller\">(11:41:00)</span><b> Ann edited the message from <a href=\"" + link + "\">11:39:12</a>:<!--tdlib-edit-follows--></b><br>\n"
        "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(11:41:00)</span> <b>Ann:</b></span> Hello, all\n"
        "<img src='picture.jpg' alt='' /><!--tdlib-message 1048576 edited--><br>\n"
        "<span style=\"font-size: smaller\">(11:42:00)</span><b> Ann edited the message from <a href=\"" + link + "\">11:39:12</a>: <!--tdlib-edit caption-->Bye<!--/tdlib-edit--></b><br>\n"
        "<span style=\"font-size: smaller\">(11:43:00)</span><b> Ann removed the caption of the message from <a href=\"" + link + "\">11:39:12</a><!--tdlib-edit caption--><!--/tdlib-edit--></b><br>\n";
    MessageId messageId = MessageId::fromString("1048576");
    std::vector<MessageVersion> versions = pickMessageVersions(parseLoggedLines(content, logStart),
        [messageId, &link](const LoggedLine &line) { return findMessageVersion(line, messageId, link); });
    ASSERT_EQ(6u, versions.size());
    EXPECT_EQ("Hi there", versions[0].html);
    EXPECT_FALSE(versions[0].edit);
    EXPECT_EQ(logStart + 39 * 60 + 12, versions[0].when);
    EXPECT_EQ("Hello there", versions[1].html);
    EXPECT_TRUE(versions[1].edit);
    EXPECT_EQ("Hello, <b>all</b>", versions[2].html);
    EXPECT_TRUE(versions[2].edit);
    EXPECT_EQ(logStart + 40 * 60, versions[2].when);
    EXPECT_EQ("Hello, all\n<img src='picture.jpg' alt='' />", versions[3].html);
    EXPECT_TRUE(versions[3].edit);
    // A new caption, then none, under the picture
    EXPECT_EQ("<img src='picture.jpg' alt='' />\nBye", versions[4].html);
    EXPECT_TRUE(versions[4].edit);
    EXPECT_EQ("<img src='picture.jpg' alt='' />\n", versions[5].html);
    EXPECT_TRUE(versions[5].edit);
}

// A message logged as edited already, as when fetched after its edits: no version is the one sent
TEST(MessageVersions, LoggedEdited)
{
    std::string content =
        "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(11:39:12)</span> <b>Ann:</b></span> Hello<!--tdlib-message 1048576 edited--><br>\n";
    MessageId messageId = MessageId::fromString("1048576");
    std::vector<MessageVersion> versions = pickMessageVersions(parseLoggedLines(content, time(nullptr)),
        [messageId](const LoggedLine &line) { return findMessageVersion(line, messageId, "tdlib-message://x"); });
    ASSERT_EQ(1u, versions.size());
    EXPECT_TRUE(versions[0].edit);
    EXPECT_EQ(0u, formatMessageVersions(versions, "#r", "#a").find("<i>Earlier versions are not in the log.</i>"));
}

TEST(LoggedLines, Wiped)
{
    std::string link    = "tdlib-message://%2B1/5/1048576";
    std::string header  = "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(11:39:12)</span> <b>Ann:</b></span> ";
    std::string logged = "<!--tdlib-log-only-->\n<img src='picture.jpg' alt='' /><!--tdlib-img 7 file:///cache/hidden.jpg-->\nСлово &amp; діло<!--tdlib-message 1048576--><!--/tdlib-log-only--><br>\n";
    std::string edit    = "<span style=\"font-size: smaller\">(11:40:00)</span><b> Ann edited the message from <a href=\"" + link + "\">11:39:12</a>: <!--tdlib-edit caption-->Діло<!--/tdlib-edit--></b><br>\n";
    std::string older   = "<span style=\"font-size: smaller\">(11:41:00)</span><b> Ann edited the message from <a href=\"" + link + "\">11:39:12</a>: Ні</b><br>\n";
    std::string reply   = "<span style=\"color: #16569E\"><span style=\"font-size: smaller\">(11:42:00)</span> <b>Me:</b></span> <b>&gt; Ann wrote:</b>\n&gt; <a href=\"" + link + "\">Ні</a>: так<!--tdlib-message 2097152--><br>\n";
    std::string deleted = "<span style=\"font-size: smaller\">(11:43:00)</span><b> Ann deleted their message sent at <a href=\"" + link + "\">11:39:12</a></b><br>\n";
    std::string content = header + logged + edit + older + reply + deleted;
    std::string wiped   = content;
    std::vector<std::string> pictures;
    ASSERT_TRUE(blankLoggedMessage(wiped, MessageId::fromString("1048576"), link, pictures));
    // Nothing moved
    ASSERT_EQ(content.size(), wiped.size());
    ASSERT_EQ(std::vector<std::string>{"picture.jpg"}, pictures);
    std::string blank = logged;
    size_t      start = strlen("<!--tdlib-log-only-->");
    size_t      end   = logged.find("<!--tdlib-message");
    for (size_t i = start; i < end; i++)
        if (blank[i] != '\n')
            blank[i] = ' ';
    // The text gone, with the name of the picture left to TDLib's cache; the header, the markers and
    // the line breaks kept
    EXPECT_EQ(header + blank, wiped.substr(0, header.size() + logged.size()));
    std::string rest = wiped.substr(header.size() + logged.size());
    EXPECT_EQ(std::string::npos, rest.find("Діло"));
    // A blank for each byte, of the four letters' eight
    EXPECT_NE(std::string::npos, rest.find("<!--tdlib-edit caption-->" + std::string(8, ' ') + "<!--/tdlib-edit-->"));
    EXPECT_EQ(std::string::npos, rest.find(": Ні</b>"));
    // ...and the colons that brought them in
    EXPECT_NE(std::string::npos, rest.find("11:39:12</a>  <!--tdlib-edit caption-->"));
    EXPECT_NE(std::string::npos, rest.find("11:39:12</a>" + std::string(6, ' ') + "</b>"));
    // Others' messages quoting it, and the notices of it with nothing of its text, are left
    EXPECT_NE(std::string::npos, rest.find(reply));
    EXPECT_NE(std::string::npos, rest.find(deleted));

    // As other languages and channels have it, words between the time and the colon; and all of it,
    // the way to a live location's route too
    for (const std::string &words: {std::string("Ann hat die Nachricht von <a href=\"" + link + "\">11:39:12</a> bearbeitet: "),
                                    std::string("The post from <a href=\"" + link + "\">11:39:12</a> was edited: ")})
        for (const char *text: {"Діло", "<!--tdlib-edit-->Діло<!--/tdlib-edit--> (<a href=\"file:///route\">route</a>)"}) {
            std::string notice = "<span style=\"font-size: smaller\">(11:40:00)</span><b> " + words;
            std::string line   = notice + text + "</b><br>\n";
            size_t      size   = line.size();
            ASSERT_TRUE(blankLoggedMessage(line, MessageId::fromString("1048576"), link, pictures));
            EXPECT_EQ(size, line.size());
            EXPECT_EQ(0, line.compare(0, notice.size() - 2, notice, 0, notice.size() - 2));
            EXPECT_EQ(' ', line[notice.size() - 2]);
            EXPECT_EQ(std::string::npos, line.find("Діло"));
            EXPECT_EQ(std::string::npos, line.find("route"));
        }

    // A colon in brackets brings in no new version, as in a notice of the deletion in German
    std::string gone = "<span style=\"font-size: smaller\">(11:43:00)</span><b> Bob hat die Nachricht von <a href=\"" + link +
                       "\">11:39:12</a> (Absender: Ann) gelöscht</b><br>\n";
    std::string left = gone;
    EXPECT_FALSE(blankLoggedMessage(left, MessageId::fromString("1048576"), link, pictures));
    EXPECT_EQ(gone, left);

    // Shown from the log, a wiped message is said to be deleted, its versions gone
    std::vector<object_ptr<message>> none;
    std::vector<LoggedLine> lines = pickLoggedLines(parseLoggedLines(wiped, 1797400000), none, false, true,
                                                    MessageId(), 0);
    ASSERT_FALSE(lines.empty());
    EXPECT_EQ("<font size=\"2\"><i>(deleted)</i></font>", lines[0].html.substr(lines[0].bodyStart));
    EXPECT_FALSE(lines[0].edited);

    // One with nothing but a picture left to TDLib's cache was not wiped, whether that is there or not
    lines = parseLoggedLines(header + "<!--tdlib-img 7 file:///gone.jpg--><!--tdlib-message 1048576--><br>\n", 1797400000);
    ASSERT_EQ(1u, lines.size());
    EXPECT_FALSE(lines[0].wiped);

    // Nothing of another
    std::string other = content;
    ASSERT_FALSE(blankLoggedMessage(other, MessageId::fromString("3145728"), "tdlib-message://%2B1/5/3145728",
                                    pictures));
    ASSERT_EQ(content, other);
}

TEST(LoggedLines, Senders)
{
    auto logged = [](const std::string &color, const std::string &marker) {
        return "<span style=\"color: " + color + "\"><span style=\"font-size: smaller\">(11:39:12)</span> <b>Ann:</b>"
               "</span> Text" + marker + "<br>\n";
    };
    const std::string content = logged("#16569E", "<!--tdlib-message 5-->") + logged("#A82F2F", "<!--tdlib-message 7-->");
    std::map<int64_t, bool> senders;
    time_t                  earliest = 0;
    // An older log may have the one not here, but not one later than all here
    std::set<int64_t> ids{4, 5, 7};
    EXPECT_TRUE(findLoggedSenders(content, 1000, ids, senders, earliest));
    EXPECT_EQ((std::map<int64_t, bool>{{5, true}, {7, false}}), senders);
    EXPECT_EQ((std::set<int64_t>{4}), ids);
    EXPECT_EQ(1000, earliest);
    senders.clear();
    ids = {8};
    EXPECT_FALSE(findLoggedSenders(content, 1000, ids, senders, earliest));
    EXPECT_TRUE(senders.empty());
    // One logged late, sent before its log was begun, tells nothing of what older logs have
    const std::string late = logged("#A82F2F", "<!--tdlib-message 5 900-->");
    EXPECT_TRUE(findLoggedSenders(late, 1000, ids, senders, earliest));
    EXPECT_FALSE(findLoggedSenders(late, 800, ids, senders, earliest));
    ids = {4, 5};
    EXPECT_TRUE(findLoggedSenders(late, 1000, ids, senders, earliest));
    EXPECT_EQ((std::map<int64_t, bool>{{5, false}}), senders);
    EXPECT_EQ(900, earliest);
    // Nor one logged again as edited, itself still looked for as it was
    const std::string edited = logged("#A82F2F", "<!--tdlib-message 5 edited-->");
    ids = {5, 8};
    EXPECT_TRUE(findLoggedSenders(edited, 1000, ids, senders, earliest));
    EXPECT_EQ((std::set<int64_t>{5, 8}), ids);
    EXPECT_FALSE(findLoggedSenders(logged("#A82F2F", "<!--tdlib-message 4-->"), 1000, ids, senders, earliest));
    EXPECT_FALSE(findLoggedSenders(logged("#A82F2F", "<!--tdlib-message 5-->"), 700, ids, senders, earliest));
    EXPECT_EQ((std::set<int64_t>{8}), ids);
    EXPECT_EQ(700, earliest);
    // Nor does one without ids, of notices alone, or of messages another front-end has logged
    EXPECT_TRUE(findLoggedSenders(logged("#A82F2F", ""), 1000, ids, senders, earliest));
    EXPECT_TRUE(findLoggedSenders("<span style=\"font-size: smaller\">(11:43:00)</span><b> Ann left</b><br>\n", 1000, ids,
                                  senders, earliest));
}

TEST(MessageVersions, PictureFirst)
{
    std::string link    = "tdlib-message://%2B1/5/1048576";
    std::string content =
        "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(11:39:12)</span> <b>Ann:</b></span> <!--tdlib-log-only-->\n"
        "<img src='picture.jpg' alt='' />\n"
        "Caption<!--tdlib-message 1048576 1797475735--><!--/tdlib-log-only--><br>\n";
    MessageId messageId = MessageId::fromString("1048576");
    std::vector<MessageVersion> versions = pickMessageVersions(parseLoggedLines(content, 1797400000),
        [messageId, &link](const LoggedLine &line) { return findMessageVersion(line, messageId, link); });
    ASSERT_EQ(1u, versions.size());
    // Not on a line of its own, under the version's header, as it is under the sender's name
    EXPECT_EQ("<img src='picture.jpg' alt='' />\nCaption", versions[0].html);
    EXPECT_EQ(1797475735, versions[0].when);
}

TEST(MessageVersions, Formatted)
{
    MessageVersion sent, edited;
    sent.when   = 10001;
    sent.html   = "Hi there";
    edited.when = 10100;
    edited.html = "Hello there";
    edited.edit = true;
    std::string marked = markChanges("Hi there", "Hello there", "#r", "#a");
    auto timeOf = [](time_t when) {
        struct tm local;
        localtime_r(&when, &local);
        return std::string(purple_date_format_long(&local));
    };
    EXPECT_EQ("<font size=\"2\">(" + timeOf(10001) + ")</font> <b>Sent</b><br>Hi there<br><br>"
              "<font size=\"2\">(" + timeOf(10100) + ")</font> <b>Edited</b><br>" + marked + "<br><br>",
              formatMessageVersions({sent, edited}, "#r", "#a"));

    // The message as sent not logged: said so, before the edit, which is marked against nothing
    EXPECT_EQ("<i>Earlier versions are not in the log.</i><br><br>"
              "<font size=\"2\">(" + timeOf(10100) + ")</font> <b>Edited</b><br>Hello there<br><br>",
              formatMessageVersions({edited}, "#r", "#a"));
}

// A reply is logged with the quote of what it replies to, its bold as Pidgin's log writes it, but the
// notice of its edit is without: the quote is no change
TEST(MessageVersions, Reply)
{
    const std::string quote = "<span style='font-weight: bold;'>&gt; Bob wrote:</span>\n&gt; <a href=\"x\">Hi all</a>\n";
    EXPECT_EQ(quote.size(), findOwnText(quote + "Hello"));
    EXPECT_EQ(strlen("<b>&gt; Bob wrote:</b>\n&gt; Hi\n"), findOwnText("<b>&gt; Bob wrote:</b>\n&gt; Hi\nHello"));
    EXPECT_EQ(0u, findOwnText("Hello\n&gt; all\n"));
    EXPECT_EQ(0u, findOwnText("&gt; Hello\nall\n"));
    EXPECT_EQ(0u, findOwnText("<b>&gt; Hello</b>"));
    EXPECT_EQ(0u, findOwnText("<b"));
    // Quoted by hand
    EXPECT_EQ(0u, findOwnText("&gt; Hello\n&gt; all\nHi"));
    EXPECT_EQ(0u, findOwnText(""));

    MessageVersion sent, edited;
    sent.html   = quote + "Hi there";
    edited.html = "Hello there";
    edited.edit = true;
    std::string page = formatMessageVersions({sent, edited}, "#r", "#a");
    EXPECT_NE(std::string::npos, page.find("</b><br>" + markChanges("Hi there", "Hello there", "#r", "#a") + "<br><br>"));
    // Shown with it, the quote is among the words before too
    EXPECT_EQ("> Bob wrote: > Hi all Hi there", getWordsBefore(quote + "Hello there", "Hi there"));
    EXPECT_EQ("Hi there", getWordsBefore("Hello there", "Hi there"));
}

// What the latest edit changed, for a message a tab is filled with
TEST(MessageVersions, LatestEdit)
{
    const time_t date = 1700000000;
    // Edited while here: from the version before it, the quote of a reply aside
    LatestEdit edit = findLatestEdit({{"<b>&gt; Bob wrote:</b>\n&gt; Hi\nOne"}, {"One two", date}}, "One two", date);
    EXPECT_EQ("One", edit.wordsBefore);
    EXPECT_FALSE(edit.formattingOnly);
    // ...or since the last version logged, as with the account offline
    EXPECT_EQ("One two", findLatestEdit({{"One"}, {"One two", date}}, "One two three", date + 60).wordsBefore);
    // ...logged again as it was, for its reactions
    EXPECT_EQ("One", findLatestEdit({{"One"}, {"One two", date}, {"One two"}}, "One two", date).wordsBefore);
    // Only its formatting
    edit = findLatestEdit({{"One two"}, {"One <b>two</b>", date}}, "One <b>two</b>", date);
    EXPECT_EQ("One two", edit.wordsBefore);
    EXPECT_TRUE(edit.formattingOnly);
    // First seen edited already, or not logged: not known
    EXPECT_EQ("", findLatestEdit({{"One two"}}, "One two", date).wordsBefore);
    EXPECT_EQ("", findLatestEdit({}, "One two", date).wordsBefore);
    EXPECT_FALSE(findLatestEdit({}, "One two", date).formattingOnly);
}

// An edit that was not logged, as with the account offline, and kept the words of the last one that
// was: what that one changed is not the latest edit
TEST(MessageVersions, LatestEditNotLogged)
{
    const time_t date = 1700000000;
    LatestEdit   edit = findLatestEdit({{"One"}, {"One two", date}}, "One <b>two</b>", date + 60);
    EXPECT_EQ("", edit.wordsBefore);
    EXPECT_FALSE(edit.formattingOnly);
    // The log's times of day are right, but the day may not be
    EXPECT_EQ("One", findLatestEdit({{"One"}, {"One two", date - 2 * 86400}}, "One two", date).wordsBefore);
}

// Words that were hidden are not shown as removed
TEST(MessageVersions, LatestEditOfSpoiler)
{
    const time_t date = 1700000000;
    for (const char *tag: {"<font color=\"#808080\" back=\"#808080\">",
                           "<span style='color: #808080; background: #808080;'>"}) {
        std::string hidden = std::string("It was ") + tag + "Bob</";
        EXPECT_EQ("", findLatestEdit({{hidden}, {"It was me", date}}, "It was me", date).wordsBefore);
        // Hidden from within lines taken for a reply's quote on
        hidden = std::string("<b>&gt; Who</b>\n&gt; ") + tag + "was\nit? Bob</";
        EXPECT_EQ("", findLatestEdit({{hidden}, {"Me", date}}, "Me", date).wordsBefore);
    }
    EXPECT_EQ("It was Bob", findLatestEdit({{"It was <font color=\"#808080\">Bob</font>"}, {"It was me", date}},
                                           "It was me", date).wordsBefore);
}

TEST(MessageVersions, SpoilerNotMarkedRemoved)
{
    MessageVersion sent, edited;
    sent.html   = "<font color=\"#808080\" back=\"#808080\">secret</font>old";
    edited.html = "<font color=\"#808080\" back=\"#808080\">secret</font>new";
    edited.edit = true;
    std::string page = formatMessageVersions({sent, edited}, "#r", "#a");
    EXPECT_NE(std::string::npos, page.find("</b><br>" + sent.html + "<br>"));
    EXPECT_NE(std::string::npos, page.find("</b><br>" + edited.html + "<br>"));
}

// A tab filled again shows edited messages as edited where they stand, so the log's notices of the
// edits, for the log only, do not go in; those of messages it does not show, and other notices, do
TEST(LoggedLines, EditsOfMessagesShown)
{
    const std::string prefix = "tdlib-message://%2B1/5/";
    auto notice = [&prefix](const std::string &before, int64_t id, const std::string &after) {
        return "<span style=\"font-size: smaller\">(11:50:00)</span><b> " + before + " <a href=\"" + prefix +
               std::to_string(id) + "\">11:39:12</a>" + after + "</b><br>\n";
    };
    auto said = [](int64_t id, const std::string &text) {
        return "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(11:39:12)</span> <b>Ann:</b></span> " +
               text + "<!--tdlib-message " + std::to_string(id) + "--><br>\n";
    };
    const int64_t text = 1048576, photo = 2097152, location = 3145728, gone = 4194304, inTab = 5242880,
                  unedited = 6291456, bare = 7340032;
    std::string content =
        said(text, "Hi there") + said(photo, "[photo]") + said(gone, "Bye") + said(unedited, "Hello") +
        notice("<!--tdlib-log-only-->Ann edited the message from", text,
               ": <!--tdlib-edit-->Hello\nthere<!--/tdlib-edit--><!--/tdlib-log-only-->") +
        // As logged before the new version was marked
        notice("Ann edited the message from", text, ": Hello there, Bob") +
        notice("Ann edited the message from", photo, ": <!--tdlib-edit caption-->A cat<!--/tdlib-edit-->") +
        notice("Ann edited the message from", photo, ":<!--tdlib-edit-follows-->") +
        notice("Ann edited the message from", bare, ": <!--tdlib-edit caption-->A file<!--/tdlib-edit-->") +
        notice("Ann removed the caption of the message from", bare, "<!--tdlib-edit caption--><!--/tdlib-edit-->") +
        notice("Ann edited the message from", inTab, ": <!--tdlib-edit-->Before<!--/tdlib-edit-->") +
        notice("Bob reacted to the message from", text, "") +
        notice("Ann moved the live location from", location, ": 1, 2") +
        notice("Votes in the poll from", inTab, ": Yes") +
        notice("Ann edited the message from", gone, ": <!--tdlib-edit-->Bye bye<!--/tdlib-edit-->");

    std::vector<object_ptr<message>> messages;
    messages.push_back(makeMessage(unedited, 1, 5, false, 10000, makeTextMessage("Hello")));
    messages.push_back(makeMessage(location, 1, 5, false, 10000,
                                   makeMessageLocation(1, 2, 0, 60, 60)));
    auto captioned = make_object<messagePhoto>();
    captioned->caption_ = makeFormattedText("A cat");
    messages.push_back(makeMessage(photo, 1, 5, false, 10000, std::move(captioned)));
    // A file sent as a transfer has no line of its own, so that its caption went is said by the notice
    messages.push_back(makeMessage(bare, 1, 5, false, 10000, make_object<messageDocument>()));
    messages.push_back(makeMessage(text, 1, 5, false, 10000, makeTextMessage("Hello there, Bob")));
    std::vector<LoggedLine> lines = parseLoggedLines(content, time(nullptr));
    // As the notices have it
    for (size_t i = 1; i < messages.size(); i++)
        messages[i]->edit_date_ = lines.back().when;
    std::map<int64_t, LatestEdit> edits = takeEdits(lines, messages, prefix, [](MessageId id) {
        return id.value() == inTab;
    });
    std::vector<std::string> notices;
    for (const LoggedLine &line: lines)
        if (!line.message)
            notices.push_back(line.html);
    EXPECT_EQ(4u, lines.size() - notices.size());
    ASSERT_EQ(5u, notices.size());
    EXPECT_NE(std::string::npos, notices[0].find("removed the caption"));
    EXPECT_NE(std::string::npos, notices[1].find("Bob reacted"));
    EXPECT_NE(std::string::npos, notices[2].find("moved the live location"));
    EXPECT_NE(std::string::npos, notices[3].find("Votes in the poll"));
    EXPECT_NE(std::string::npos, notices[4].find("Bye bye"));
    // Only a text's change is marked
    ASSERT_EQ(1u, edits.size());
    EXPECT_EQ("Hello there", edits[text].wordsBefore);
}

TEST(LoggedLines, StillOpen)
{
    // A log still written to, which Pidgin has not ended
    std::string content =
        "<span style=\"font-size: smaller\">(10:00:00)</span><b> Ann left</b><br>\n";
    std::vector<LoggedLine> lines = parseLoggedLines(content, time(nullptr));
    ASSERT_EQ(1u, lines.size());
    ASSERT_FALSE(lines[0].closing);
}

TEST(LoggedLines, PastTabEnd)
{
    // The tab ends at Ann's message at 21:00:00; past it, ours, deleted for everyone, its notices,
    // then Ann's next message and a notice past that. Ann's message is deleted too in the first case,
    // which fetches nothing, and still on Telegram in the second
    struct tm start = {};
    start.tm_year  = 2026 - 1900;
    start.tm_mon   = 10;
    start.tm_mday  = 27;
    start.tm_hour  = 20;
    start.tm_isdst = -1;
    time_t      logStart = mktime(&start);
    time_t      endDate  = logStart + 3600;
    std::string content =
        "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(20:59:00)</span> <b>Ann:</b></span> Before<!--tdlib-message 524288--><br>\n"
        "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(21:00:00)</span> <b>Ann:</b></span> Last<!--tdlib-message 1048576--><br>\n"
        "<span style=\"font-size: smaller\">(21:00:00)</span><b> Ann reacts</b><br>\n"
        "<span style=\"color: #16569E\"><span style=\"font-size: smaller\">(21:52:20)</span> <b>Me:</b></span> Verse<!--tdlib-message 2097152--><br>\n"
        "<span style=\"font-size: smaller\">(21:53:17)</span><b> Me reacts</b><br>\n"
        "<span style=\"font-size: smaller\">(21:55:41)</span><b> Me deletes</b><br>\n"
        "<span style=\"color: #A82F2F\"><span style=\"font-size: smaller\">(22:00:00)</span> <b>Ann:</b></span> Next<!--tdlib-message 3145728--><br>\n"
        "<span style=\"font-size: smaller\">(22:05:00)</span><b> Ann edits <a href=\"tdlib-message://%2B1/5/3145728\">22:00:00</a>: <!--tdlib-edit-->Next!<!--/tdlib-edit--></b><br>\n";

    // Nothing later fetched, the only later message deleted: all past the tab's end, from the log
    std::vector<object_ptr<message>> none;
    ASSERT_EQ(0, getLoggedLinesSince(none, 0));
    ASSERT_EQ(endDate, getLoggedLinesSince(none, endDate));
    std::vector<LoggedLine> lines = pickLoggedLines(parseLoggedLines(content, logStart), none, false, true,
                                                    MessageId::fromString("1048576"), endDate);
    ASSERT_EQ(5u, lines.size());
    ASSERT_EQ(std::string("<s>Verse</s>"), lines[0].html.substr(lines[0].bodyStart));
    ASSERT_NE(std::string::npos, lines[1].html.find("Me reacts"));
    ASSERT_NE(std::string::npos, lines[2].html.find("Me deletes"));
    ASSERT_EQ(std::string("<s>Next</s>"), lines[3].html.substr(lines[3].bodyStart));
    ASSERT_NE(std::string::npos, lines[4].html.find("Ann edits"));
    // Edited, as the notice of its edit says, to link to its versions
    ASSERT_FALSE(lines[0].edited);
    ASSERT_TRUE(lines[3].edited);

    // As its notice says also where logged before edits were marked; a reaction's notice does not
    std::string old  = content;
    std::string mark = "<!--tdlib-edit-->";
    std::string end  = "<!--/tdlib-edit-->";
    old.erase(old.find(mark), mark.size());
    old.erase(old.find(end), end.size());
    old += "<span style=\"font-size: smaller\">(22:06:00)</span><b> Me reacts to <a href=\"tdlib-message://%2B1/5/2097152\">Verse</a></b><br>\n";
    lines = pickLoggedLines(parseLoggedLines(old, logStart), none, false, true, MessageId::fromString("1048576"), endDate);
    ASSERT_EQ(6u, lines.size());
    ASSERT_FALSE(lines[0].edited);
    ASSERT_TRUE(lines[3].edited);

    // Ann's next message fetched, the tab to stop short at it: what came between it and the tab's
    // end too, not what follows it
    std::vector<object_ptr<message>> later;
    later.push_back(makeMessage(3145728, 1, 1, false, endDate + 3600, makeTextMessage("Next")));
    lines = pickLoggedLines(parseLoggedLines(content, logStart), later, true, true,
                            MessageId::fromString("1048576"), endDate);
    ASSERT_EQ(3u, lines.size());
    ASSERT_EQ(std::string("<s>Verse</s>"), lines[0].html.substr(lines[0].bodyStart));
    ASSERT_NE(std::string::npos, lines[1].html.find("Me reacts"));
    ASSERT_NE(std::string::npos, lines[2].html.find("Me deletes"));
}

TEST(LoggedImages, Hidden)
{
    // Not read from files, whatever earlier tests had under these ids
    forgetImageFile(12);
    forgetImageFile(3);
    std::string html   = "\n<img id=\"12\">\nCaption <a href=\"x\"><img id=\"3\" alt=\"\"></a>";
    std::string hidden = hideImagesFromLog(html);
    // Named, but no picture for Pidgin's log to save beside it
    EXPECT_EQ("\n<!--tdlib-img 12-->\nCaption <a href=\"x\"><!--tdlib-img 3--></a>", hidden);
    ASSERT_TRUE(showHiddenImages(hidden));
    EXPECT_EQ("\n<img id=\"12\">\nCaption <a href=\"x\"><img id=\"3\"></a>", hidden);
    std::string plain = "No pictures";
    EXPECT_FALSE(showHiddenImages(plain));
}

// A picture read from a file of TDLib's is named by it too, for the log read after the image store lets
// go of it
TEST(LoggedImages, HiddenWithFile)
{
    gchar      *current = g_get_current_dir();
    std::string file    = std::string(current) + "/" + purple_user_dir() + "/" + config::configSubdir +
                          "/+1234567/photos/file 7.jpg";
    g_free(current);
    rememberImageFile(41, file);
    std::string hidden = hideImagesFromLog("<img id=\"41\">\nCaption");
    gchar      *uri    = g_filename_to_uri(file.c_str(), nullptr, nullptr);
    EXPECT_EQ(std::string("<!--tdlib-img 41 ") + uri + "-->\nCaption", hidden);
    g_free(uri);

    size_t      start, end;
    std::string path;
    ASSERT_TRUE(findHiddenImage(hidden, 0, start, end, path));
    EXPECT_EQ(0u, start);
    EXPECT_EQ(hidden.find('\n'), end);
    EXPECT_EQ(file, path);
    EXPECT_FALSE(findHiddenImage(hidden, end, start, end, path));

    // As logged before files were named: no file
    ASSERT_TRUE(findHiddenImage("x<!--tdlib-img 3-->", 0, start, end, path));
    EXPECT_EQ(1u, start);
    EXPECT_TRUE(path.empty());

    std::string shown = hidden;
    ASSERT_TRUE(showHiddenImages(shown));
    EXPECT_EQ("<img id=\"41\">\nCaption", shown);
}

// One of a file of the user's, as a picture sent from it, is left for Pidgin's log to copy: the file
// may be changed or deleted later
TEST(LoggedImages, UsersFileKept)
{
    rememberImageFile(42, "/home/someone/Pictures/winter.jpg");
    EXPECT_EQ("<img id=\"42\">\nCaption", hideImagesFromLog("<img id=\"42\">\nCaption"));
    forgetImageFile(42);
}

#ifndef _WIN32
// TDLib names its files from its folder with links resolved: one there is TDLib's, by either name
TEST(LoggedImages, HiddenThroughLink)
{
    gchar *current = g_get_current_dir();
    gchar *top     = g_build_filename(current, purple_user_dir(), nullptr);
    gchar *real    = g_build_filename(top, "tdlib-real", nullptr);
    gchar *link    = g_build_filename(top, config::configSubdir, nullptr);
    bool   madeTop = !g_file_test(top, G_FILE_TEST_IS_DIR);
    bool   existed = g_file_test(link, G_FILE_TEST_IS_DIR);
    // TDLib's folder, as other tests leave it, moved under the link and back
    ASSERT_FALSE(g_file_test(real, G_FILE_TEST_EXISTS));
    if (existed)
        ASSERT_EQ(0, g_rename(link, real));
    else
        g_mkdir_with_parents(real, 0700);
    ASSERT_EQ(0, symlink("tdlib-real", link));
    char       *resolved = realpath(real, nullptr);
    std::string file     = std::string(resolved) + "/+1234567/photos/file 8.jpg";
    free(resolved);

    rememberImageFile(43, file);
    std::string hidden = hideImagesFromLog("<img id=\"43\">");
    forgetImageFile(43);
    g_remove(link);
    if (existed)
        g_rename(real, link);
    else
        g_rmdir(real);
    if (madeTop)
        g_rmdir(top);
    g_free(link);
    g_free(real);
    g_free(top);
    g_free(current);
    EXPECT_EQ(0u, hidden.find("<!--tdlib-img 43 "));
}
#endif
