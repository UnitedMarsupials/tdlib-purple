#ifndef _PIDGIN_UI_H
#define _PIDGIN_UI_H

// Pidgin's conversation window, through its own headers, for their types only. The plugin links
// against neither Pidgin nor GTK, so that it still loads into other front-ends: their functions
// are looked up by name at run time (findFrontEndSymbol), and found only when the host is Pidgin.
// Built with NoPidgin, the types are opaque and what needs them does nothing.

#include "buildopt.h"
#include "identifiers.h"
#include "clipboard.h"
#include <purple.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#ifndef NoPidgin
#include <gtkimhtml.h>

using PidginIMHtml     = GtkIMHtml;
using PidginIMHtmlLink = GtkIMHtmlLink;
using PidginWidget     = GtkWidget;
using PidginTextMark   = GtkTextMark;
#else
using PidginIMHtml     = void;
using PidginIMHtmlLink = void;
using PidginWidget     = void;
using PidginTextMark   = void;
#endif

// Looks up what the rest needs, and follows what Pidgin writes into its conversations. Without
// Pidgin, everything below does nothing, and finds nothing.
void pidginUiLoad(PurplePlugin *plugin);
void pidginUiUnload();
// At Pidgin's quitting, before libpurple's stores of pictures and the rest are gone
void pidginUiQuitting();
// At each login: what could not be connected while libpurple was starting
void pidginUiLogin();
bool pidginUiFound();
// The height of a line of a conversation's text, in pixels, for pictures to be sized by; 0 without
// Pidgin
unsigned getTextLineHeight();

// A picture standing in for one still to come, of the size it will be shown in: the low-grade one
// given, as its data, scaled up to that, or a box, clear for a sticker and grey otherwise; put into
// the image store, its id there, or 0 without Pidgin
int makeStandInPicture(const std::string &lowGrade, int width, int height, bool clear);
// The picture, as its file's data, made no bigger than so many pixels either way; put into the
// image store, its id there, or 0 if it is no bigger already, without Pidgin, or if it cannot be read
int makeShrunkPicture(const std::string &data, int size);
// A JPEG of the picture, for a file sent, at most the size either way and as small as Telegram
// takes, into the file named; false, and nothing made, without Pidgin's GdkPixbuf
bool canMakeJpegThumbnail();
// Whether GdkPixbuf, which shows pictures in Pidgin, decodes this one with no error; true where it is not
// there to ask
bool decodesPicture(const std::string &content);
bool makeJpegThumbnail(const std::string &picture, unsigned size, const std::string &jpeg, int &width, int &height);
// The map in the file with a pin at its middle, put into the image store and written nowhere, as
// nothing would delete it with TDLib's; its id there, or 0 without Pidgin, or if it cannot be read
int makePinnedMap(const std::string &map);

// Each message shown is bracketed in its tab by two marks, found again by its id; those of a
// message shown again are moved. While an object of this class lives, what is written into a
// conversation belongs to the given message. With an edit note, the message is written over its
// earlier version, where that is shown, its header kept, and the note after its text; elsewhere it
// is written anew. A message written anew, all of it, takes its marks from an earlier showing;
// otherwise what is written extends what was, if any.
// Marking changes, the first part of an edited message shows how its text differs from before.
class MessageMarkScope {
public:
    explicit MessageMarkScope(MessageId messageId, const char *editNote = nullptr, bool anew = false,
                              bool markChanges = false);
    ~MessageMarkScope();
    MessageMarkScope(const MessageMarkScope &) = delete;
    MessageMarkScope &operator=(const MessageMarkScope &) = delete;
    // The message, written anew, was edited before, as one a tab is filled with: the note goes after
    // its text, if it is text the change from the version before, if its words are known, marked
    void setEdited(const std::string &editNote, bool isText, const std::string &wordsBefore);
#ifndef NoPidgin
private:
    bool m_active = false; // not if another scope is already in effect, or there is no Pidgin
#endif
};

struct MessageMarks {
    PidginTextMark *start = nullptr;
    PidginTextMark *end   = nullptr;
};

// A message edited in a conversation's input field, in Pidgin: its text, as markup, takes the place
// of what the field held, which comes back once the edit is sent or given up, and the field is tinted meanwhile.
// The notice, HTML, is a line at the end of the tab, not logged, that goes when the edit ends.
// False where that cannot be done.
struct EntryEdit {
    ChatId      chatId;
    MessageId   messageId;
    bool        isCaption = false;
    std::string original; // sent unchanged, it is no edit
    unsigned    media     = 0; // the number its picture, video or file goes by while edited, if any
};
// Esc in the field gives the edit up as well, calling back after.
bool beginEntryEdit(PurpleConversation *conv, const EntryEdit &edit, const std::string &text,
                    const std::string &notice, std::function<void()> cancelled);
// Ends the edit in progress, if any, telling which it was
bool endEntryEdit(PurpleConversation *conv, EntryEdit *edit);
// A line at the end of the tab, not logged, saying how an edit ended, until the next one begins
void showEditOutcome(PurpleConversation *conv, const std::string &html);
// Whether that message is being edited in the conversation's input field
bool isEntryEditing(PurpleConversation *conv, MessageId messageId);

// The message a conversation's next one replies to, in Pidgin: a bar over the input field names its
// sender and its text's first line, with a button that gives the reply up, as Escape in the field
// does. The id, a string, is kept with the conversation as "pidgin-ui-reply-to", as
// purple-gowhatsapp keeps it. False where it cannot be shown.
bool setReplyTarget(PurpleConversation *conv, const std::string &id, const std::string &sender,
                    const std::string &text);
// The id of the message the next one sent replies to, if any, the bar taken away
std::string takeReplyTarget(PurpleConversation *conv);
// The reply given up
void clearReplyTarget(PurpleConversation *conv);

// The files copied to the clipboard, or else its picture, as PNG; false if the clipboard cannot be
// looked at, which only Pidgin's conversation can do
bool readPidginClipboard(PurpleConversation *conv, ClipboardContent &content);

// A placeholder of something pasted, written into the input field, with a thumbnail of its file before
// it, which is not sent
struct PastedPlaceholder {
    std::string    placeholder;
    std::string    path;
    AttachmentKind kind;
};
// Told of files or a picture pasted or dropped into a conversation, in Pidgin, the picture's
// reference in the image store its to let go: the input field gets the placeholders it gives,
// rather than the files' URIs, or the picture itself
using PastedHandler = std::vector<PastedPlaceholder> (*)(PurpleConversation *conv, const ClipboardContent &content);
void setPastedHandler(PastedHandler handler);
// Once the main loop is idle, the placeholders go into the conversation's input field at the cursor,
// as thumbnails that stand for them, where their files have one. Those written in the text the field
// is given, such as of a message edited there, become thumbnails too.
void pasteIntoEntryLater(PurpleConversation *conv, const std::vector<PastedPlaceholder> &placeholders);

// Writes the HTML into the tab as a line of its own, at its end, not logged; a link to the message
// it is, if any, scrolls to it
void appendTabLine(PurpleConversation *conv, const std::string &html, MessageId messageId = MessageId());

// Whether Pidgin shows the conversation, so that it can be emptied and filled anew
bool canRedrawConversation(PurpleConversation *conv);
// The conversation brought to the front, its tab chosen in its window
void presentConversation(PurpleConversation *conv);
// The turning character after what is under way, at that turn
const char *getSpinnerFrame(unsigned step);
// A line at the end of the tab, or at its top, saying what is under way, with a turning character
// after it, until stopped; in Pidgin only
void startProgress(PurpleConversation *conv, const std::string &html, bool atTop = false);
void stopProgress(PurpleConversation *conv);
// What the line says, the turning character after it as it was
void updateProgress(PurpleConversation *conv, const std::string &html);
// Once GTK has drawn what was changed, as before writing much into a tab, which nothing is drawn
// during: a line saying it is under way shows meanwhile. At once without Pidgin.
void runAfterDrawing(std::function<void()> then);

// Whether the message's text is in the conversation's tab, to be written over
bool canReplaceMessage(PurpleConversation *conv, MessageId messageId);

// The line under a message that lists its reactions, replacing what it said before; none if
// empty. In Pidgin's tab only, where the message is. Each is HTML, and a key that its tooltip is
// asked for by, if any; it may begin a line of its own.
struct ShownReaction {
    std::string html;
    std::string key;
    bool        newLine = false;
};
void showMessageReactions(PurpleConversation *conv, MessageId messageId, const std::vector<ShownReaction> &reactions);
// Likewise the lines of the message's buttons, between it and its reactions. Their keys go to the
// same handlers.
void showMessageButtons(PurpleConversation *conv, MessageId messageId, const std::vector<ShownReaction> &buttons);
// Likewise GTK widgets, as a poll's, each on a line of its own, between the message and its buttons,
// in place of those shown before; the tab's, they go with it, and are not logged. False, and the
// widgets let go of, if the message is not in the tab, or there is no GTK to show them with.
bool canShowMessageWidgets();
bool showMessageWidgets(PurpleConversation *conv, MessageId messageId, const std::vector<void *> &widgets);
// A line under a message, after its buttons and reactions, telling of something in it, such as an
// invitation: written as Pidgin writes its own lines, with the message's time, once for each key,
// and not logged. False where the tab does not show the message, or there is no tab of Pidgin's.
bool showMessageNotice(PurpleConversation *conv, MessageId messageId, time_t timestamp, const std::string &key,
                       const std::string &html);
// Asked for the tooltip of a message's reaction under the pointer, plain text; false if none
using ReactionTipHandler = bool (*)(PurpleConversation *conv, MessageId messageId, const std::string &key,
                                    std::string &tip);
void setReactionTipHandler(ReactionTipHandler handler);
// A reaction on a message's line clicked, by the key its tooltip is asked for by
using ReactionClickHandler = void (*)(PurpleConversation *conv, MessageId messageId, const std::string &key);
void setReactionClickHandler(ReactionClickHandler handler);
// Asks again for the tooltip shown, if any, as what it said has changed
void refreshReactionTip(PurpleConversation *conv);

// Whether the tab shows an edited message whose change can be marked, and whether it is
bool canMarkChanges(PurpleConversation *conv, MessageId messageId, bool &marked);
// Writes the message's latest version anew, with or without the change from the one before marked
void setChangesMarked(PurpleConversation *conv, MessageId messageId, bool marked);

// Strikes out a deleted message's text, where the tab shows it
void strikeOutMessage(PurpleConversation *conv, MessageId messageId);
// The background colors a change of an edited message is marked with in the conversation's tab:
// of words removed, and of those added
void getChangeColors(PurpleConversation *conv, std::string &removedColor, std::string &addedColor);
// Takes a deleted message out of the tab, its header and reactions with it
void removeMessage(PurpleConversation *conv, MessageId messageId);
// The message's text, all of its parts, gives way to the markup, its header and reactions staying
void blankMessage(PurpleConversation *conv, MessageId messageId, const char *html);
// The dialog of request fields just opened has Cancel for its default button, where it can
bool canDefaultToCancel();
void defaultToCancel();

// Where the message is in the conversation's tab, if it is there
MessageMarks findMessageMarks(PurpleConversation *conv, MessageId messageId);

// A message being sent gets a new id once it is: its marks in the conversation's tab are renamed with it
void renameMessageMarks(PurpleConversation *conv, MessageId oldId, MessageId newId);

// Scrolls the tab's text to the message and selects it; false if it is not there
bool scrollToMessage(PidginIMHtml *imhtml, MessageId messageId);
// The earliest message the tab shows, if any
MessageId findFirstMessage(PurpleConversation *conv);
// Once Pidgin is done scrolling to the end as the tab is written, scrolls it back so that the
// message is at the top, if it is there; if the tab, shown, still has no more than fits, it is
// to be filled with earlier messages. Cut short, Pidgin's scrolling is not waited for, as where
// messages keep being written.
void scrollToMessageLater(PurpleConversation *conv, MessageId messageId, bool cutShort = false);
// Whether what is written at the tab's end scrolls it there, nothing being to scroll it elsewhere
bool followsEnd(PurpleConversation *conv);

// Told when a tab's text is scrolled to its top, for earlier messages to be shown, or when it is
// to be filled with them, having no more than fits: then, how many times its text's height the
// window's is, if known
using TopReachedHandler = void (*)(PurpleConversation *conv, double filling);
void setTopReachedHandler(TopReachedHandler handler);

// A tab may show part of its chat only, stopping short of the newest message: kept to so many
// lines, with whole messages taken out of it, as Pidgin, which trims by the line, would take them
// before they were seen. Its lines, as Pidgin counts them; none if they cannot be counted.
unsigned countTabLines(PurpleConversation *conv);
// The latest message the tab shows, if any
MessageId findLastMessage(PurpleConversation *conv);
// The message the tab shows right after the one given, if it shows both
MessageId findMessageAfter(PurpleConversation *conv, MessageId messageId);
// Takes whole messages out of the tab, from its top or from its end, until it has no more than so
// many lines, if it can, keeping the message given, if any. True if it took any out.
bool trimTab(PurpleConversation *conv, unsigned maxLines, bool fromTop, MessageId keep = MessageId());
// The newest message the tab shows, where it stops short of the chat's newest; none if it does
// not. Messages after it are not shown in it, written though they are, for the log and for Pidgin
// to tell of, if hidden before.
void setTabEnd(PurpleConversation *conv, MessageId messageId);
MessageId getTabEnd(PurpleConversation *conv);
void hideMessage(PurpleConversation *conv, MessageId messageId);
// Once Pidgin is done scrolling to the end as the tab is written, scrolls it back so that what is
// at its top now is there again
void keepViewLater(PurpleConversation *conv);
// Told when a tab that stops short of its chat's newest message is scrolled to its end, or has
// no more than fits, for later messages to be shown
using BottomReachedHandler = void (*)(PurpleConversation *conv);
void setBottomReachedHandler(BottomReachedHandler handler);

// The conversation shows no messages as unseen any more, as when its tab is looked at: its tab,
// and Pidgin's counts of unread messages, in the buddy list's menu and the tray. False if it showed none.
bool clearUnseen(PurpleConversation *conv);

// Whether the conversation is shown: the tab chosen in its window, which is not minimized. Without
// Pidgin's window to tell, every conversation there is is taken to be.
bool tracksShownConversations();
bool isConversationShown(PurpleConversation *conv);
// Told when a tab comes to be shown, or no longer is: another tab chosen in its window, the window
// minimized or restored, the tab closed
using ShownHandler = void (*)(PurpleConversation *conv, bool shown);
void setShownHandler(ShownHandler handler);

// Told which messages are on screen in a shown tab, once it has not scrolled for a while: after it
// comes to be shown, is scrolled or is written to, or its window is given the focus. Only while its
// window has the focus and the screen is not locked, as a screen locker tells over D-Bus, nor
// blanked by the X server, nor its monitor asleep, and where viewsMessages() is true.
bool viewsMessages(PurpleConversation *conv);
using ViewedHandler = void (*)(PurpleConversation *conv, const std::vector<MessageId> &messageIds);
void setViewedHandler(ViewedHandler handler);
// The tab's messages on screen are told again, if it is shown, once it has not scrolled for a while
void checkViewedLater(PurpleConversation *conv);

// An item of a menu: a submenu, if it has items, otherwise disabled if it has no action. The
// submenu's items are laid out in rows of the given number, if any, rather than in one column.
struct MenuItem {
    std::string            label;
    bool                   checkable = false;
    bool                   checked   = false;
    bool                   dimmed    = false;  // Looks disabled, but can be picked
    std::string            tooltip;
    unsigned               columns   = 0;
    std::function<void()>  action;
    std::vector<MenuItem>  submenu;
    bool                   copiesFile = false; // the message's, which a link to it has on top already
};

// Whether Pidgin's own menus show plugins' items given such data as check items, with a tooltip; they
// have no such items by themselves
struct CheckItem {
    bool        checked;
    std::string tooltip;
};
bool             showsCheckItems();
const CheckItem *getCheckItem(bool checked, const char *tooltip);
const CheckItem *findCheckItem(gconstpointer data);

// Asked for the items of ours in the menu of a window's tabs, as it opens on the conversation's tab
using TabMenuHandler = std::vector<MenuItem> (*)(PurpleConversation *conv);
void setTabMenuHandler(TabMenuHandler handler);
// Ours of the tab's menu, as it would be opened on the conversation's tab; none without Pidgin
std::vector<MenuItem> getTabMenuItems(PurpleConversation *conv);

// The menu GTK opens on a tab's text, right-clicked within a message: a placeholder at its end
// waits for the message's items, which are added only if the menu is still there by then
struct OpenMenu;
using OpenMenuRef = std::shared_ptr<OpenMenu>;
// Told which message the menu is opened on; false if it has nothing to add
using MessagePopupHandler = bool (*)(PurpleConversation *conv, MessageId messageId, const OpenMenuRef &menu);
void setMessagePopupHandler(MessagePopupHandler handler);

// Whether the buddy list shows the contact's name after the mark, which is plain text
using BuddyMarkHandler = bool (*)(PurpleBuddy *buddy);
void setBuddyMarkHandler(BuddyMarkHandler handler, const char *mark);
// A placeholder of something pasted, right-clicked in the input field, or its thumbnail: its other
// form, if any, to send it the other way, as a file or not, and the menu's labels for that and for
// taking it out; and its file, where it is here, for a thumbnail
struct PastedForms {
    std::string    other;
    std::string    otherLabel;
    std::string    removeLabel;
    std::string    path;
    AttachmentKind kind = AttachmentKind::Document;
};
// False if the text is no placeholder
using PlaceholderHandler = bool (*)(PurpleConversation *conv, const std::string &placeholder, PastedForms &forms);
void setPlaceholderHandler(PlaceholderHandler handler);

// The items take the placeholder's place, after a separator; with none, the separator goes too
void fillOpenMenu(const OpenMenuRef &menu, const std::vector<MenuItem> &items);
// The items go into the menu Pidgin opens on a link, after its own, if any
void addLinkMenuItems(PidginWidget *menu, const std::vector<MenuItem> &items);
// And, after a separator, those of the message, in a tab, that the link is in, as its own menu has them,
// but for copying its file if the link's own item does; false if none can be
bool addLinkMessageMenu(PidginIMHtml *imhtml, PidginWidget *menu, MessageId messageId, bool fileGiven);
// The conversation whose tab shows the text, if any
PurpleConversation *getTabConversation(PidginIMHtml *imhtml);

// The file goes on the clipboard: its URI, for a file manager to paste a copy, or a conversation to
// attach it; its path, as text; and, if it is a picture, the picture itself, for a program that
// takes one. False if there is no clipboard, without Pidgin.
bool copyFileToClipboard(const std::string &path, bool picture);
// The text goes on the clipboard, as text; false where there is none to be had
bool copyTextToClipboard(const std::string &text);

// A file dragged out of a tab, in Pidgin, to another program or another conversation: that of a link
// to a message's file, or the file of the message whose picture it is. Told where the file is once it
// is here, or with no path, if it cannot be had.
using DraggedFileFound   = std::function<void(const std::string &path)>;
using DraggedFileHandler = void (*)(PurpleConversation *conv, MessageId messageId, const std::string &link,
                                    DraggedFileFound found);
void setDraggedFileHandler(DraggedFileHandler handler);

// An item of such a dialog: its label; details, shown under it and searched too; and the account it
// is of, whose protocol's icon is shown before it
struct ListItem {
    std::string    label;
    std::string    details;
    PurpleAccount *account = nullptr;
};
// A dialog choosing items, which what is typed into its field narrows down: the indices of those
// ticked are told, or of the one picked if none is, nothing if the dialog is given up. False if
// there is no such dialog, without Pidgin, for a libpurple one to be used instead.
bool chooseFromList(const std::string &title, const std::string &prompt, const std::vector<ListItem> &items,
                    std::function<void(const std::vector<int> &indices)> chosen);

// A window of tabs about a conversation, in Pidgin: what is known of it first, then its messages of
// each kind. A tab is filled when first chosen, the first at once; the window is one per key, and
// opened again, it is brought up instead, and null is given.
struct InfoWindow;
using InfoWindowRef = std::shared_ptr<InfoWindow>;
using InfoTabChosen = std::function<void(const InfoWindowRef &window, size_t tab)>;
bool          canShowInfoWindows();
// iconPath: a picture of the person or group, for the window's icon, if any
InfoWindowRef openInfoWindow(const std::string &key, const std::string &title, const std::vector<std::string> &tabs,
                             InfoTabChosen chosen, const std::string &iconPath = std::string());
// Not once the user closed it, which may be before Telegram answers
bool          isInfoWindowOpen(const InfoWindowRef &window);
void          setInfoTabTitle(const InfoWindowRef &window, size_t tab, const std::string &title);
// Text while Telegram is asked keeps the tab waiting for its answer
void          setInfoTabText(const InfoWindowRef &window, size_t tab, const std::string &html, bool asking = false);
// Chosen again, the tab asks again, as when Telegram's answer failed
void          setInfoTabUnfilled(const InfoWindowRef &window, size_t tab);
// The tabs still waiting, of the windows whose keys begin so, told the html given and left to ask
// again, as when the account they ask through is gone
void          abandonInfoTabs(const std::string &keyPrefix, const std::string &html);
// What the tab was last given to show
std::string   getInfoTabText(const InfoWindowRef &window, size_t tab);
// Which of the tab's fillings it is at, counting each time it asks, or is left to ask again; what
// comes for an earlier is too late
unsigned      getInfoTabRequest(const InfoWindowRef &window, size_t tab);
// The window open of the key, if any
InfoWindowRef findInfoWindow(const std::string &key);
// For tests, which have no GTK: windows kept unseen, their tabs read and chosen, and closed, as the
// user would
void          setInfoWindowsUnseen(bool unseen);
void          chooseInfoTab(const InfoWindowRef &window, size_t tab);
std::string   getInfoTabTitle(const InfoWindowRef &window, size_t tab);
void          closeInfoWindow(const std::string &key);

#endif
