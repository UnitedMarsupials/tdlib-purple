# Changelog

## Unreleased

### Features

- **In Pidgin, "edited" after an edited message opens a window of all its versions: the message as sent, then each edit, with its date and time, the words added and removed marked, and its pictures, under each version of a caption.** Telegram keeps only a message's latest version, and libpurple knows nothing of edits; Pidgin's log has every version the plugin received, which the window is made of, and the log now marks where in an edit's notice the new version is. Edits made while Pidgin was not running were never received, and where the message as sent is not in the log, as with one first seen already edited, the window says so.
- **A notice Telegram's servers send to be shown at once, such as a warning about the account, comes up in a window of its own; and an account Telegram freezes, usually over complaints about it, says so: since when, and, as far as Telegram tells, when it would be deleted and the link to appeal; and again when it is unfrozen.** Both were dropped, unseen; a frozen account only failed to send, with a bare error. Telegram tells nobody of a complaint, nor of being blocked, as such. Being told of an account frozen needs TDLib 1.8.47 or later.

- **Pictures shown in a conversation are no longer copied beside Pidgin's log, unless the account, or the conversation, is set to keep them there ("Keep pictures in the log").** TDLib's cache has them already, and the conversation shows them from there; the log names each instead, as a comment, with its file in TDLib's cache. A picture sent from this computer is copied all the same: TDLib keeps no copy of its own, and the file it was sent from may be changed or deleted. Kept, they stay should Telegram's cache let go of them, or the message be deleted; left out, an edited message's versions show its pictures from TDLib's cache while it has them, and its text only after; an animated sticker, converted, only while Pidgin runs, as its own file is no picture. Deleting an account's downloaded pictures leaves its logs without the ones they do not keep, which the account's removal dialog says. Files and videos were never copied: they open from TDLib's cache.

- **In Pidgin, a poll is made in a window of its own, opened by "New poll…" in the menu of a group, a channel, a bot or Saved Messages, in the buddy list and on its tab: its question, a description, its answers, added and removed, a regular poll or a quiz with its correct answers and explanation, and all the ways Telegram lets it be voted in and closed.** Voting may be anonymous or not, for one answer or several, changeable or not; voters may add answers, the answers may be shown in an order of each voter's own, the results hidden till it closes, and a channel's poll may be kept to members of a day or more, or to people of some countries. It closes when stopped, after a time, or at a date and time. What Telegram would refuse, as a quiz with no correct answer, is said in the window, which stays open to put it right. Needs TDLib 1.8.65 or later.

- **A poll shows its question, description and answers, with their votes once they may be seen, as Telegram's apps show it; in Pidgin, it is voted in under its message: a radio button votes at once, check boxes by "Vote", which becomes "Change vote" or, all unticked, "Retract vote".** Its author can "Stop poll"; where the poll lets answers be added, one is typed under it and added, and answers added later can be removed by their author or the poll's. The counts change as votes come, those given while the tab was not shown once it is, and a line in the tab, not logged, says who voted for what, where the poll names its voters, or else how the counts changed, and when it is closed. A quiz marks its correct answers and shows its explanation once answered. Polls were shown as TDLib's description of a message it does not know, and could not be voted in; their votes or closing showed them again, as if edited. The log has the poll as text, its answers as they stood. Needs TDLib 1.8.65 or later.

- **A location, a place or a live location comes with a map of it, a red pin at the place, above its coordinates, as Telegram's apps show it, where the conversation can show pictures and the chat's media are downloaded automatically.** Telegram's servers draw it, as tall as other pictures are shown in Pidgin's tab, and a third wider; it is fetched as a photo is, its stand-in shown until it comes. The pin is drawn in Pidgin, as Telegram's servers leave the place, at the middle of the map, bare. The coordinates still open the desktop's map. A live location that moves is said to, with its new coordinates, once a minute at most, and is drawn again where it is in the tab, with a new map; a phone lying still, whose places differ by a few metres, is not said to move, nor charted so: only a move its map would show, and greater than the accuracy the phone gives. Each such point it is told to be at, those not shown included, is kept, and "route" in its notices charts it in the web browser, as a line on OpenStreetMap's map, the page following it as it moves. The page is served by the plugin, on 127.0.0.1 only, through libsoup (3 or 2.4); without it, the moves are told only by their coordinates. The route is kept as the conversation is: in its log where it is logged, each notice of a move having the points since the one before, hidden, in memory only where it is not; it goes with the log. Where the desktop has a program of its own for GPS tracks, such as GpsPrune, "in GpsPrune" after "route" opens the way so far in it, written as a GPX file as it is clicked.

- **A message deleted can be wiped from Pidgin's log too, as it is deleted from Telegram, where deleted messages are removed from the conversation, not kept there struck out: our own, unless "Wipe my deleted messages from the log" is turned off for the account, and others', if "Wipe others' deleted messages from the log" is turned on; a chat's or contact's menu can choose otherwise for it, and the dialog deleting a message, "Wipe it from the log too", for that one. Ours are wiped wherever they are deleted, or, with "Wipe mine also when deleted on another device" turned off, for the account or in the chat's menu, only if in Pidgin.** Pidgin kept everything ever written in its log, a message deleted for being a mistake, or private, as well. Its text, and the new versions in its edits' notices, are overwritten with blanks where they are, its pictures deleted, and a live location's route with it, so that the log is no shorter and can be wiped while Pidgin writes to it; when, and by whom, it was sent stays, and the tab, as it is filled anew, says "(deleted)" in its place, as the open tab does at once. Only Pidgin's HTML logs can be wiped; others are left as they are. An older message, not shown since Pidgin was started, as one deleted from the phone while its tab is closed, is wiped as well, but not as a whole history is cleared (more than a hundred messages at once), nor where a chat's messages delete themselves in time; only if Pidgin logged it, on October 28, 2026 or later, as before then, and in Finch, the log does not say which message is which. A picture left to TDLib's cache is no longer named in the log, but stays there while TDLib keeps it. Others' messages are kept by default, as one may want to keep what was said and taken back. Telegram does not say from where a message is deleted, nor, as it tells of it, by whom: one of ours deleted by a group's administrator counts as deleted on another device.

- **In Pidgin, a link to a file says, right after it, what becomes of it once clicked: "Downloading…", "Launching the viewer…", then, for a few seconds, "Handed to the viewer".** The same after the links to a contact's pictures, and in the windows of information. Only a download was told of, on a line at the end of the conversation, and in its log, which neither has any more; what the viewer took to come up, nobody was told. Whether it does is not said: the desktop's opener leaves the file to it and is done. A failure is told as before.

- **In Pidgin, what a contact's or chat's menu turns on and off, in the buddy list, in Conversation > More and on its tab, has a check box, and a tooltip saying what checking or unchecking it does.** An item said what picking it would do, changing its name, which left what was set to be guessed. Other front-ends have "[x]" or "[ ]" before the name.
- **In Pidgin, a tab is filled a few messages at a time as it is opened, and Pidgin answers meanwhile; "Fill a tab a few messages at a time, up to 200, not up to 60 at once", turned off for the account, or a chat's or contact's menu for it alone, has fewer messages written at once instead.** Up to 200 messages were written at once, which with many pictures took Pidgin some 8 seconds, answering nothing. Now the tab is scrolled to the first unread message, or to the one a link leads to, as soon as that is there, the later ones being added below; all of them take somewhat longer to come than before. At once, the tab is ready sooner, but Pidgin stands still for it, some 3 seconds with many pictures. Either way, what is left out is shown as the tab is scrolled down to its end.
- **A picture is shown in its original size, rather than in the next smaller one Telegram has, where that is at least 89% as big.** Of the sizes a photo, a video's cover or a rich message's picture comes in, the smallest tall enough for the conversation is taken; made smaller by so little, it was only blurred. An original past the limit on what is fetched unasked is still left alone.

### Fixes

- **What is chosen for a group or channel in its menu, such as whether to keep its deleted messages, or to download its media, stays chosen, as does the group of the buddy list its entry was moved to.** Each time the account connected, the entry was removed from the buddy list and added anew, bare: Telegram's library tells of a chat first, and only then of its place in the chat list, and a chat with no place was taken for one left. Contacts were not affected.
- **A contact's or a group's picture is checked before it is given to Pidgin: that it is a picture, JPEG as Telegram's are, WebP or PNG, that all of it is there, and, in Pidgin, that it can be decoded.** Whatever the file held was passed on, and kept in Pidgin's own folder of icons. One that fails the check is not used, the picture shown before staying, and the debug log says so; the others are passed on as they came, not converted.
- **In Pidgin, the menu of a message, or of a link to one, opened near the bottom of the screen shows all of its items.** It opens before Telegram has said what may be done to the message, and was left where there had been room for it until then: the items added were cut off, "Forward…" and the like reached only by scrolling the menu.
- **A tab opened again with nothing unread in it is no longer marked as having something new.** Where a message replied to an older one that had to be fetched, those after it were shown a moment later than the rest, after the tab's mark had been cleared, and Pidgin took them for new.
- **In Pidgin, the menu of the tabs opened from the keyboard, by Shift+F10 or the Menu key, has the items of the conversation in front.** It had those of the tab last right-clicked, and picking one, leaving a group included, acted on that conversation.
- **Our own message in a group, deleted on another device, is wiped from Pidgin's log as set, also if it was sent before Pidgin was started.** Its text stayed there: libpurple logs our messages in a group in the colour of those received, and they were taken for someone else's. The log says now which are ours; those already there are told by our name, unless someone else known has the same.
- **Pidgin no longer stops for seconds as a tab is filled again, as when going back to an older message, in a chat logged with many pictures.** All the pictures in its log since the earliest message shown were read, hundreds in a busy channel, to show only those of messages Telegram no longer has: only these are read now.
- **In Pidgin, a button under a message no longer opens whatever address the bot gave it.** It opens the kinds of links opened from a message's text: to the web, to Telegram, to write or to call. One to a file here, say, went to the desktop to open; now the tab says that it is not safe to open. Neither a button nor a link in the text opens an address with invisible characters that make it read as another.
- **In Pidgin, a vote in a poll given while the account is disconnected is said not to be given, and the polls in a private chat's tab left open are brought up to date once it is connected again.** Nothing was said, and the answer stayed chosen, as if voted for, and could not be clicked again; nor did a poll shown there before the disconnection change with the votes after it, as a group's does, whose tab is filled again.
- **In Pidgin, a poll deleted can no longer be voted in.** Its answers stayed under it, to be chosen, also where its text was wiped, and a later vote for a copy of it elsewhere drew them anew. Struck out, it has them greyed out; wiped, none, as a bot's message wiped has no buttons.
- **"Get Info" from our own name in a chat shows our information.** It said "User not found": our messages are under our name as the account has it, which was looked for among usernames only.
- **The window of an edited message's versions comes up in front at the first click on "edited", and the message's menu has "View revision history" to open it too.** The window manager took the window for one stealing the focus and put it behind the others, so that it seemed to open only at a second click, which brought it up.
- **In Pidgin, an answer typed into a poll's field goes there whole.** Only its first letter did, the rest into the input field below: Pidgin's tab, which the field is in, took the release of a key for one to be typed into the input field, and moved the focus there.
- **Our own vote in a poll is no longer told of under the polls.** Voting, or taking the vote back, added a line "Votes in the poll from …: 0 → 1", as if someone else had voted.
- **The local database is not opened while an SQLite without encryption is loaded before SQLCipher, which TDLib would take it for a bad one with, and destroy.** The connection fails instead, naming the library in the way. libsoup, charting live locations' routes, brings such an SQLite, so the plugin is linked with SQLCipher first.
- **A blocked sender's messages, such as a spammer's before they were blocked, are shown when their chat is opened, pictures and stickers included.** Pidgin drops whatever comes from someone on the account's block list, which the plugin's messages went through: Telegram sends nothing of theirs once blocked, so all that comes is from before, and was dropped too. An animated sticker among them stayed an empty space, and was logged so.
- **Clicking an animated sticker opens its picture, as dragging it drops it.** Its own file, Telegram's gzipped Lottie animation, was opened, which nothing on the desktop opens: `xdg-open` failed with exit code 4.
- **A message of several lines, such as one with a picture or a forwarded one, comes back whole when a tab is filled from the log, deleted ones struck out with their pictures.** Pidgin logs such a message on several lines, only the first of them with its time, and the plugin's marker saying which message it is on the last; the lines after the first were taken for the document's own and dropped, so only the first line came back, not known as any message.
- **The information of someone who is not a buddy shows their picture, as a buddy's does.** Only a picture already downloaded was shown, and a stranger's never is, as it is not a buddy's icon: the window had "Full size" under no picture. It is downloaded now, small, while their earlier pictures are asked for.
- **In Pidgin, an invitation is told of under its own message, with that message's time, also when the tab is filled again from the history.** The notice was written once Telegram said what the link was, at the end of the tab: for a message from the history, under the newest message, as if it had come with it.
- **In Pidgin, a message edited earlier is shown as edited also in a tab filled again, as after a restart: with its "edited", and the words its latest edit added and removed marked.** It came back as its latest version alone, and the notice of the edit, which only the log was to have, under it, as if the edit had been written after the message. The version before is taken from Pidgin's log; where that does not have it, as of a message first seen edited, or it had words hidden as a spoiler, the message has its "edited" only.
- **An edited message's versions can be seen after it is deleted: the notice of its deletion ends with "edited", as does the message where it comes back struck out from the log.** The message gone from the tab, or back without its "edited", there was nothing to open its versions from, though the log has them.
- **The window of an edited reply's versions no longer shows the message it replies to as removed.** The notice of an edit gives the new text without it.
- **In Pidgin, a message whose caption was edited keeps its "edited" after its picture is fetched again.** An edit of a picture's caption may give it a new file, which the message is shown again with once fetched, over itself; that was taken for a message only now getting its picture, and lost its "edited", now the way to its versions too.
- **A message that cannot be sent because of complaints about the account, or because it is frozen, says so in words, and where to turn: "Telegram limits this account's messages to people who do not have it in their contacts, usually after complaints of spam. Its @SpamBot says why, and until when.", or "This account is frozen: Telegram lets it read, but not send. Telegram's @SpamBot takes appeals."** Only Telegram's code for it, `PEER_FLOOD` or `FROZEN_METHOD_INVALID`, was shown.
- **A message refused by Telegram after its buddy was deleted is said to have failed, in a notice, as "Failed to send message: …".** Its chat was gone by then, so the refusal had nowhere to be shown, and was dropped.
- **A file that is really a program, sent as something else, is never opened from its link even where the system does not know the type it is said to be, as is usual on Windows.** It was only warned about then, and a second click opened it.
- **The transfer of a file bigger than 2 GB shows its size and progress as they are.** They were kept in 32 bits, so past 2 GB they came out wrong; Telegram takes files of up to 4 GB.
- **A file moved or deleted since it was sent or downloaded is downloaded again when its link is clicked.** The desktop's opener was given a path with nothing there.
- **"and N more" under the names of those who gave a reaction counts everyone not named above it.** Someone whose name is not known here was neither named nor counted.
- **In Pidgin, a message being sent is no longer mixed up with one being sent at the same time in another chat.** Until Telegram gives them their own numbers, messages in two chats can have the same one: when the first was sent, the other was renumbered with it, and its reactions, edits and votes no longer found it.
- **In Pidgin, a word of an edited message with formatting in a part of it is no longer marked as removed and added where nothing changed in it.** It was taken for two words, and compared with the one it was.
- **In Pidgin, words hidden as a spoiler stay hidden when their message is edited.** Edited out, or in, while the conversation was open, they were marked as removed or added, for all to read; so they were in the window of the message's versions.
- **A message deleted, coming back struck out from an old log, has its "edited" there too.** Only edits logged as they have been since versions of messages can be seen were looked for.

## 0.9.8 (2026-12-14)

### Features

- **In Pidgin, a group's member can be muted, or only their mentions of the user: everywhere, for a contact, or in one group; from the member's menu in the list of members ("Mute"), or with `/mute [mentions] [member] [here]` and `/unmute`.** A muted member's messages make no sound and do not make the tray icon blink, but are shown as ever, all but a mention of the user, or a reply to them, which alerts as in a muted group; with their mentions muted too, that is a plain message. `/mute` alone lists who is muted in the group. As in purple-gowhatsapp.
- **In Pidgin, a group's or channel's sounds are off while it is muted in Telegram's apps, and its new messages make the tray icon blink, as a contact's do, while they are on.** Pidgin's own switch, Conversation > Options > Enable Sounds, follows the mute as the tab opens and as each message comes, unless it was turned in Pidgin, which then holds; the group's menu, in the buddy list and on its tab, has "Sounds", ticked or not, then "Sounds as on the phone" to follow the mute again. Pidgin's tray icon counted a group's messages only when they named the user, so a chat followed only in a group went unnoticed, while a muted channel still beeped for each message. A message mentioning the user, or replying to one of theirs, is taken for one naming the user, as Pidgin has it, and sounds and makes the tray icon blink even in a muted group, as the phone alerts of it, unless the group has notifications of mentions off in Telegram.
- **A group's "Invite..." finds whom to add as Telegram can: by phone number, among contacts and chats, or by @username; when several go by the name typed, or one who is not a contact saved by it, a list asks whom to add.** Only someone the account knew already, by that exact name, could be added; anyone else was "User not found".
- **A message with a link inviting to a group or channel is followed by what it invites to: "Name invites you to join Group (its description, N members). Accept", as Telegram's apps show such a link.** A click on the group's name shows it without joining, where Telegram lets it be seen first; "Accept" joins it, or "Ask to join" asks its admins. Such a link handed to Pidgin from elsewhere, as from a web browser, shows the group or asks "Join Group?". The link alone was all there was, which opened Telegram's web page. A link inviting to something else, a chat folder, a video chat, a live stream or a group call, is followed by "Name sent you an invitation to a chat folder; click to review it in the browser", the words its link. Which links invite, and to what, TDLib tells, by Telegram's rules as they change.
- **In Pidgin, a message is replied to by "Reply", the first item of its menu: a bar over the input field then says "Replying to <name>: " and the start of the message, and the next message sent replies to it, as the phone app's replies do.** Replies were shown, quoting the message replied to, but none could be sent. The bar goes once the reply is sent, or with its ✕, or Escape in the input field, before Pidgin's "close conversations with the Escape key" sees it. The first of the messages one sending becomes, as with pictures pasted in, is the reply. purple-gowhatsapp's replies look and work alike, for a library both are to share.
- **In Pidgin, a picture or video sent as a file, with "Send File..." or pasted and written by its file name, goes with a thumbnail, which Telegram's apps show it by, where the desktop has one: the one its file manager keeps, or its thumbnailer makes.** Telegram makes none of a document itself, so one sent without shows as a bare file icon. The thumbnail is a JPEG of at most 320 pixels either way and 200 KB, left out if it cannot be made so. A file sent with "Send File..." waits for it, up to the thumbnailer's ten seconds, if it is uploaded first; a pasted one has it made as it is pasted, and goes without if it is sent before it is ready.
- **In Pidgin, an animation in a conversation, such as an animated sticker, stops when clicked, and goes on when clicked again; its menu has "Pause animation" and "Play animation" too.** Pidgin plays every animation for as long as the conversation is open, with no way to stop one.
- **In Pidgin, a file opened from its link is first compared with what its message says it is: one of another type or size is not opened, but the conversation says what was found, and its link says so from then on; a second click opens it anyway.** Telegram checks nothing of a file but what its sender's app says of it, so a picture may be a program, and a PDF a script. What the file is, is told by its first bytes, as the desktop's shared-mime-info knows them, its name not looked at; a type that is a kind of the other, as a word processor's document is of a ZIP archive, is no mismatch. A program is not opened on one click either, and one said to be something else, such as a script sent as a PDF, not from its link at all: its link gives way to where the file is, for whoever still wants it. A document named unlike what it is said to be, such as a `.exe` said to be a PDF, says so next to its link before it is downloaded. Copied or dragged out of the conversation, a file is had all the same, what was found said next to its link.
- **A file downloaded is marked as come from elsewhere, as web browsers mark theirs: on the BSDs and Linux with freedesktop.org's `user.xdg.origin.url`, the sender's or channel's public `https://t.me/` link where there is one, and `user.xdg.publisher`; with the quarantine on macOS, which Gatekeeper asks about before a program is opened; with the Mark of the Web on Windows, which Explorer, SmartScreen and Office warn of.** So is a file opened, copied or dragged out from its link, and one saved through Pidgin's file transfer. Where it cannot be marked, as on a file system without such attributes, the conversation says so, once.
- **In Pidgin, a conversation's tab menu has all the plugin's items for that buddy or group, as its buddy list entry and Conversation > More have them: "Download media automatically", keeping deleted messages, "Media, files and links…", leaving or deleting a group, its invite link, a secret chat.** Only reporting, and going to the latest message, were there; the rest had to be found under More, or in the buddy list, where a channel not joined sits under a group of its own. The tab's menu is made from the entry's, so that what is added there appears in both.
- **Reporting a person, group or channel to Telegram is in the menu of its tab too, and says whom it reports, as "Report Name to Telegram…", wherever it is offered.** It was only "Report…", or "Report" and a name in a message's menu, and only in the conversation's "More" and the buddy list; the tab's menu, opened on its title, had nothing for it.
- **A contact's information shows their picture, with "Full size" under it opening it at its full size, and links to the pictures they had before, with their dates and sizes.** As in the phone app, where the picture is tapped and swiped through; Pidgin opens a link from its text only, so the picture itself, though in the link, does not open it yet. Each is downloaded only when clicked, and not again while TDLib keeps it; the small one is the buddy's icon Pidgin has already.
- **A window of tabs shows what is known of a contact or group, then its photos and videos, files, links, music, voice messages and GIFs, each with how many there are, as the phone app's profile does.** In Pidgin, which has the window, it is opened by "Media, files and links…" in the buddy list's menu of a contact or group, and by "Get Info" too; elsewhere "Get Info" lists what is known as before. Each tab asks Telegram for the newest 100 of its kind when first chosen; a file opens from its link as in the conversation. Photos, videos and GIFs show their pictures, small, over their lines: those already fetched at once, the rest as they come, where the conversation would fetch them. A document has one only once downloaded, while the file is still there: the thumbnail that came with it, or the desktop's, as file managers show it; nothing is fetched for it, as Telegram does not vouch for documents.
- **In the dialog asking where to forward a message to, each Telegram group shows some of its members under its name in Pidgin, as the phone app does, and is found by them too; channels and groups we cannot write in are left out, and this account's own buddies and chats no longer have its name after theirs, while other accounts' have their protocol's icon and name.** Two groups of the same name were told apart only by their numbers, appended to their names; a channel of others' was offered, for Telegram to refuse the forward. Other accounts' chats in the buddy list are offered closed too, and entered to be forwarded to; in Pidgin, a room of IRC or XMPP, where entering joins it before everyone, says so under its name. A room entered by hand meanwhile is not taken for the one asked for. Before, only those open were offered, and another Telegram account's closed chat failed as "no longer open".
- **In Pidgin, Up and Down in the search field of the dialog asking where to forward a message to move the one picked through the list, as narrowed down, while typing goes on in the field.** The first of what was left was picked, and getting to another took the mouse, or Tab to the list and back.
- **An account's "Open the folder of downloaded files" opens, in the desktop's file manager or whatever is set to open folders, the account's folder where TDLib keeps what it downloads: documents, pictures, videos, music and voice messages, each kind in a folder of its own.** A file opened from its link is downloaded there, not where files are saved otherwise, and was found only by knowing where to look.
- **Reporting to Telegram asks first, "Report <name> to Telegram?", Cancel being the default.** A report about someone not a contact went out on the menu item's click alone, as Telegram takes it as spam without asking why; it cannot be taken back, and a stray click, as a menu takes any button's release, had sent one.
- **A Telegram account deleted, its conversations stay open, saying "The account was deleted. The conversation's logs are kept.", and a dialog offers to delete what is kept of it on this computer, by kind, with how much there is of each: the chat logs; downloaded pictures, videos and voice messages; downloaded documents and other files; and Telegram's database of the account, with its messages, contacts and sign-in.** None is ticked, and only what is ticked is deleted. Libpurple closed the conversations, and left all the rest behind. The dialog also gives the full paths of the account's folder, deleting which wipes all but the chat logs out at once, and of its chat logs; and says this computer stays among the account's active sessions in Telegram until the session is ended there.

### Fixes

- **Adding someone to a group says so only when it fails, and why, in words: "they take invitations to groups only from their contacts", "they are in the group already" and the like.** Telegram tells of those it could not add in its answer, which the plugin took for a failure, saying "Cannot add user to group" for everyone added.
- **In Pidgin, an edit of a message ending in an emoji, or another smiley shown as a picture, marks only what was changed.** The text an edit is compared with, as the tab showed it, left the smiley's picture out, so that the smiley was marked as added. As in purple-gowhatsapp.
- **In Pidgin, a message edited a second time no longer shows the address of a link in it as removed.** The version before was compared with the addresses of its links put after their texts, as a reply's link to the message it quotes has one. As in purple-gowhatsapp.
- **One's own animated stickers, sent from here or from another device, are animated too.** They were left as their still thumbnails, as only the stickers others sent were converted.
- **A message with a file, forwarded to another account's group chat, takes its file along, where that protocol can send files into chats, as WhatsApp's can; where the file cannot go, neither does the text.** Only buddies were sent files: a video forwarded to a WhatsApp group arrived as its caption alone, with a note in the Telegram chat that the file could not be sent there. Now the file is fetched first, and the text goes only once it is there, followed at once by the file; if the file cannot go there, cannot be fetched, or the chat is left meanwhile, nothing goes, and the Telegram chat says why. Once handed to the other protocol, the file is sent by it: a failure of its own then leaves the text without the file.
- **In Pidgin, a file that the desktop cannot open, clicked in a conversation, says so there, with the opener's exit code and what it wrote: "Could not open video.mp4: xdg-open failed with exit code 3: …".** Pidgin starts `xdg-open` and never looks at how it ends: on a desktop with no video player, clicking a video's link did nothing at all, as if the plugin were broken. Now the plugin runs `xdg-open` itself, for the files it opens: a message's, a contact's picture, and the folder of downloaded files, whose failures go to an error dialog. Elsewhere than Pidgin on Unix, the file goes to the front-end as before.
- **A file sent with "Send File..." is done once its message is sent, and fails if the message does; cancelled meanwhile, the message is deleted, which stops its sending.** The transfer was done as soon as the file was uploaded, before the message carrying it was even made: a message Telegram then refused left the transfer saying it was done. Now it stays at its full size until Telegram says the message is sent; if the account goes offline meanwhile, it is done then, as TDLib sends the message once connected again.
- **A closed Telegram tab is no longer taken for shown.** Libpurple registers the conversations' signals only after the protocols are loaded, so the plugin's watch for a conversation's closing was never connected when it was loaded at startup: a closed tab stayed among those shown, its checks of what is in view still running. It is connected at the first login now.
- **Everyone written with who is not a contact is under "Telegram: not in contacts", also those an earlier version saved as buddies.** Up to 0.9.5, anyone written with was saved in the buddy list as a contact is, in an ordinary group, and 0.9.6 left such buddies there; only those written with since went under "Telegram: not in contacts". Now, at each login, a saved buddy whom Telegram says is not a contact goes there too, no longer saved: one whose chat is in the chat list is there again after every start, as one written with since 0.9.6 is; one whose chat is not leaves the buddy list as Pidgin quits, their messages and log kept. A buddy merged by hand into one contact with other buddies stays as it is, and so do ourselves, as Saved Messages, and deleted accounts.

### Translations

- **Czech, German, Polish, Albanian and Ukrainian are complete again, with the strings 0.9.8 adds: deleting an account's data, muting a member and a group's sounds, replying, inviting to a group and the invitations in messages, a chat's window of information, reporting, and the notes on a downloaded file.** The command syntax in `/mute`'s and `/unmute`'s help stays in English, as the commands take it.

## 0.9.7 (2026-11-28)

### Features

- **Whether pictures are downloaded as they come is chosen for the account, "Download media automatically", and for each conversation, from its menu or its contact's or chat's in the buddy list.** Where they are not, a picture stays as its stand-in, the blurred low-grade picture the message carries, with its size links, or one to fetch it, below it. Nor are videos and documents fetched beforehand, to open at once when clicked. Turned on in a conversation, its pictures on screen are fetched at once, and the others as they come into view. A stranger's, and a channel's or group's not joined, under "Telegram: not in contacts" and "Telegram: not joined", are not downloaded unless turned on for it, which lasts while the program runs. A picture that failed to download is tried again, quietly, as its message comes into view.
- **In Pidgin, a message with a photo, a sticker, a video's cover or a rich message's pictures is shown at once, each picture as a stand-in of its size, written over once the picture is here.** A stand-in is the blurred low-grade picture the message carries, or a grey box, a clear one for a sticker, so that nothing below it moves as the picture comes. Such a message waited for its pictures, holding back those after it, for a second or longer; a picture later still came at the tab's end as a line of its own, and a video's cover not at all; a sticker said "Converting sticker". The log gets the message once its pictures are in, or have failed, or as the account goes. A picture past the limit on what is fetched unasked stays as its stand-in, its sizes' links fetching it, rather than a dialog asking or a notice saying it is ignored. An animated sticker is converted once for every message showing it. A photo comes in the size a video's cover or a rich message's picture does, by one rule: the smallest at least 23 lines of the tab's text tall, or else the tallest, of the sizes within the limit on what is fetched unasked; it was the biggest within that limit, often several times as big as shown. Covers and rich messages' pictures, which were 20 lines tall, keep within the limit now too. A picture opened from its link, a rich message's or a photo's, is fetched in its biggest size, whatever the limit. Elsewhere than Pidgin, a message still waits for its pictures, a photo the biggest within the limit.
- **A rich message, laid out in blocks as an instant view page is, as a shop's channel may post, is shown as text: its headings, paragraphs, lists, quotes and tables, with its links and formatting.** It was shown as TDLib's description of it, cut short. Its pictures are shown in it, as a photo is, in the size a video's cover is chosen in, within the limit on what is fetched unasked; each links to its file, opening it when clicked. Its other media, and a picture past the limit, are placeholders with their captions, linked so too. With TDLib 1.8.65 or newer, which brought such messages.
- **In Pidgin, the buttons a bot or a channel puts under a message are shown, row by row, between the message and its reactions, and work when clicked.** A link's button opens it, its address in the tooltip, and is marked with an arrow; a bot's button asks the bot, whose answer is told in the tab, or in a dialog if it says so; a button copying text puts it on the clipboard; one naming a user opens the chat with them. A button coloured as a warning, or as success, is in red or green. Those that only Telegram's apps can follow, as for payments or web apps, say so. When the bot changes the buttons, the lines change with them.
- **In Pidgin, the menu of a message in a public group or channel has "Copy the message's link", which puts its https://t.me/ link on the clipboard**, for anyone to open, in Telegram or a web browser. Telegram gives such links only for the messages of public chats; if the chat stops being public while the menu is open, the conversation says so instead of copying a link only its members could open.
- **The local database of an account can be encrypted with the account's password, which Pidgin asks for at every connection unless told to remember it.** "Encrypt the local database with the password", in the account's settings, turns it on; the account's password is now optional, for it. Until now the database was encrypted with a key built into TDLib, which anyone with the files could open. An existing database is encrypted once the password is typed again to confirm it, and goes back to the built-in key when the option is turned off; "Change the database password..." encrypts it anew. Each rewrites the whole database, which takes long for a big one, and the dialogs say so. The password goes through PBKDF2 with 600,000 iterations before TDLib gets it, as TDLib takes its key for a strong one. Where TDLib is built with plain SQLite rather than SQLCipher, which leaves the messages unencrypted, a warning says so.
- **A message can be forwarded to several buddies and chats at once, ticked in the dialog that asks where to.** In Pidgin's dialog, the ticks stay as what is typed narrows the list down, so that one can be found, ticked, and the next one looked for; with none ticked, the one picked is forwarded to, as before. Other front-ends' dialogs let several be chosen. A destination that cannot take the message is told of, and the others still get it.
- **In Pidgin, clicking a reaction on the line under a message gives it as ours too, or takes ours back, in one click, as the phone app does.** Until now a reaction could only be given from the message's menu. Whether we gave it is asked of Telegram as it is clicked, so a line not yet up to date does not mislead it; the paid reaction asks how many stars, as from the menu.
- **A group member can be reported to Telegram's moderators, by themselves, from the menu of any message of theirs: "Report" and their name.** Until then only the message could be, or the group as a whole. Telegram takes a report about a user by the private chat with them, which is made for it if need be; how it went is told in the group.
- **A Telegram link, such as `tg://resolve?domain=channel&post=12`, handed to libpurple over D-Bus, as a web browser's handler for such links can, opens its chat at that post.** TDLib tells what the link leads to: a chat, or a message in it, which the chat's conversation is opened at, filled from it if it does not show it; a channel or group not joined is shown too. Another kind of link, or one that leads nowhere, is told in a dialog. The first Telegram account connected follows it, or the one its `account` parameter names. `tdlib-purple-tg-link`, installed with the plugin, hands a link over, with `gdbus` only, telling what went wrong as a notification or with `xmessage`; `tdlib-purple-tg-link.desktop`, made the handler of `tg:` links, has a web browser start it, as README.md says.

### Fixes

- **A channel or group not joined, its tab open, gets its new posts as they come.** They were dropped, the account showing no messages of chats it is not a member of, so a channel being read showed only what its tab was filled with. Where the tab is scrolled so far back that a new post would not fit, it waits for the tab's end to be scrolled to, as in any chat. With the tab closed, they are dropped as before.
- **In Pidgin, switching to a tab with unread messages scrolls it to the first unread one without blanking it, when the tab holds that message already.** The tab was filled anew all the same: the message showed, the tab went blank a moment, and the message came back.
- **In Pidgin, a channel only looked at, never joined, comes back to the buddy list after a restart.** What a tab is filled with is not logged, the log having it already; so a chat whose messages were all fetched so, as a channel opened from a link or a search, had no log at all, and nothing brought it back. A chat with no log now logs what its tab is filled with.
- **Every chat with messages in Pidgin's log can be opened from the buddy list again, after a restart: a channel or group not joined, or left, under "Telegram: not joined", someone not a contact under "Telegram: not in contacts".** TDLib does not list a chat not joined, so one opened from a link, or left, could not be found again once Pidgin quit; a chat's log now brings back its entry, for as long as the program runs. Opening such an entry shows the chat, to be read, rather than saying we are no longer a member.
- **"Delete group" leaves nothing of the chat: its messages, for us, as on our other devices, its files and Pidgin's log of it on this computer, its tab, its entry and its settings all go.** Ours, with other members, it asks whether to delete it for everyone or only for us, leaving it to them; Telegram deletes a group or channel for everyone only for its owner, so one someone else owns is left, and one not joined is only taken out of the buddy list, no longer an error. A basic group someone else made can be deleted so too, where it used to be refused. So for a buddy removed with Pidgin's "Remove", which also takes a contact off the contacts as before, and for a stranger, of whom only the entry used to go; the chat stays on Telegram for the other side. "Leave group" only leaves: what we saw of the chat stays, its history for us included, which it used to delete.
- **"Delete group" deletes a supergroup or channel again.** TDLib was asked to delete the chat by the supergroup's id rather than the chat's, a remnant of the request it replaced.
- **A stranger who writes first, whom Telegram offers to report as spam, can be reported: "Report…" in the buddy's menu, and "Report" and their name in the menu of their message.** That offer, the bar the phone app shows above such a chat, is the only report Telegram takes about a person, and it was offered nowhere. Such a stranger's chat is under "Telegram: not in contacts" as soon as Telegram tells of it, at login too: until now it was only when they wrote, so after a restart the chat could not be found to be opened.
- **Someone not a contact stays under "Telegram: not in contacts", answered or reported, until moved into another group, which adds them to contacts, or deleted; a channel or group under "Telegram: not joined", moved so, is joined.** Answering someone, or reporting them, used to make them a lasting buddy in the default group, unasked, as Telegram's offer to report them went. An entry moved out of either group by hand was not kept where it was put, but came back at the next start, and Telegram was not told. Moved so, a person is added under the name they gave themselves, without our phone number shared with them (whether they see it still depends on our phone number's privacy setting); either entry, once the person is a contact or the chat joined, stays where it was put, and if that fails, it is said so, and the entry goes back where it was. A buddy kept already for someone not a contact stays where it is.
- **Renaming a contact in the buddy list no longer shares our phone number with them.** A rename goes to Telegram as adding the contact again, which asked each time for our number to be shared, as when adding someone by hand.
- **Joining a channel or group no longer says it failed when it worked, and says when it is a request that its administrators have to approve.** Since TDLib 1.8.65 a join is answered by how it went, which was taken for an error: "Unexpected response". A join that a bot has to approve, or that it declined, is told as such.
- **In Pidgin, a buddy's tab is filled, and the buddy can be reported, even if they are neither a contact nor in the chat list, as one blocked whose chat was deleted.** TDLib did not tell of such a buddy at login, so the tab stayed empty with nothing said, and the buddy's menu had no "Report…". The chat is now asked of TDLib as the tab opens; if Telegram does not know them any more, the tab says so.
- **In Pidgin, the menu of an edited message's text has the message's items, also after reactions to it were taken back.** The new text went in after the end of the line of reactions, at the old text's end, which was then taken for the message's own.
- **In Pidgin, a link to a message deleted since, struck out as it comes back from the conversation's log, scrolls to it**, rather than saying it is not shown. And the menu of a link to a message, in a quote or a notice, has the message's items, or says that it has been deleted, rather than nothing.
- **In Pidgin, the menu of a file's link, such as a video's under its cover, has the message's own items too, as its text's and its picture's menus do**, rather than "Copy the file" alone. As in those, the menu's own item, the link's "Copy the file", is on top, and the message's follow after a separator, in the same order everywhere, without a second "Copy the file" of the same file. A picture's "Copy the picture" is now "Copy the image", as Pidgin's own "Save Image..." names it.
- **In Pidgin, a chat's tab opened at a message far back, such as the first of many unread, shows that message and some 200 after it, and the rest as it is scrolled down to its end, fifty at a time; it is quick to fill, and a line where it is scrolled, at its top or its end, says what is fetched and shown, and how many.** The tab was filled with every message from there to the newest, at once: Pidgin takes the longer to write a message the more the tab holds, so that 3000 channel posts took a quarter of an hour, and then it trimmed the tab, by the line, to its "scrollback_lines", taking away the very message the tab was opened at. A tab is now kept to half of that, whole messages taken from its other end as more are shown; where Pidgin keeps all lines, it is not trimmed, but still filled 200 at a time, and one opened at the chat's first message is not filled anew as it is scrolled up (only where a tab's lines cannot be counted, as outside Pidgin or with a GTK lacking the function, is the whole history shown as before). A message that comes while the tab stops short of the newest is logged and told of, but shown when the tab gets there; sending from such a tab fills it with the newest first, as "Go to the latest message" does, in the menu of a message in it and in that of its tab's title.
- **In Pidgin, switching to a chat's tab that was open but not shown while messages came takes the user to the first unread one, as opening the tab anew does, rather than to the end.** Pidgin keeps a tab at its end as messages are written to it, whether or not anyone looks; a tab coming into view with messages unread is now filled anew from the first unread, with read ones before it.
- **A conversation with someone not in the buddy list goes by their id, as any other, and they are in the buddy list, in "Telegram: not in contacts", until the program quits; their messages are marked read as they are seen, and adding them as a contact keeps the conversation's tab.** The conversation went by their display name, which anyone may choose: so a message could be sent to whoever had taken that name, or, for a display name such as `id0`, to whatever the plugin itself goes by. A name typed in to write to is taken as an id, a phone number or a @username, but no longer as a display name; a group's members, in its member list and in kicking, inviting and creating a group, are still found by their names. Removing such a buddy from the list removes nothing on Telegram.
- **"Add Buddy..." on a group's member adds them as a contact**, rather than looking for a public chat by their id and finding none.
- **A name beginning with "se", as a group member's display name may, is no longer read past its end** when it is checked for a secret chat's.
- **Where a front-end has no dialogs to ask for the login code, the two-step verification password or the display name, as webOS Messaging, the answer typed into the "Telegram" chat is taken as it is meant.** The chat was told by its name, "Telegram", regardless of case, which a front-end may change and anyone may call themselves; it goes by `id0` now, an id no Telegram user has, shown as "Telegram", and is matched exactly. The chat's buddy is removed once logged in, or as a login is given up, and is never saved in the buddy list. By **Herrie82**.
- **In Pidgin, a reaction picked from the menu of a message's picture is given, rather than the menu closing with nothing done.** Pidgin opens that menu as the right button is let go, which left GTK taking that button for the one to pick a submenu's item with, and handing a click of the left one on to the menu instead.
- **In Pidgin, a chat's tab in a focused window is known to be shown again, so that its messages are read as they come into view and its reactions are kept up to date.** 0.9.6 followed the focus by a hook that GLib refuses, on GObject's "notify", so that no tab was ever taken to be shown.
- **The reaction counts of every post on screen in a channel are kept up to date, not only those of the latest.** Telegram polls the reactions of the last messages it was told were viewed, which went newest first, so that the oldest on screen were the ones kept.
- **In Pidgin, a chat's tab no longer shows Pidgin's notice that the account has disconnected again after every start, nor turns red as having new messages when filled with those already read.** Quitting, Pidgin tells every chat the account has disconnected, and logged it, so that it came back with the rest of the log.
- **An animated sticker's or custom emoji's GIF no longer stays behind in the temporary directory when its account or chat is gone by the time it is converted**, as when Pidgin quits or the account disconnects meanwhile.
- **A message of ours, edited and then deleted from here, is said to be deleted by us as our own**, rather than named as one we sent like another member's. An edit forgot that the message was ours.
- **In Pidgin, our own messages deleted since are struck out, or left out, when a chat's tab is filled again, like everyone else's.** Ours were logged as they were written, before Telegram gave them the ids they keep, so that the log could not say which they were. Now each is logged once sent, under its lasting id; one never sent is not logged at all, though TDLib still shows it.
- **A group's or channel's picture shows on its buddy-list entry as soon as it is downloaded.** The entry was looked for by a user, which a group's picture has none of, so the picture showed only once something else about the chat changed.
- **A buddy's "Last online" is written as the rest of Pidgin writes dates, on one line.** It was C's `ctime`, in English and ending in a line break.
- **A video note that cannot be shown says it is a faulty video note, not a voice note.**
- **A file over 2 GiB is asked about before it is downloaded, as any file over the auto-download limit is, and shows its size.** Its size was cut to 32 bits, came out negative, and was taken for 0: within any limit, so it was fetched unasked.
- **In Pidgin, a tab scrolled back reaches its chat's earlier messages again after the account reconnects, and with two accounts in one chat, each goes back on its own.** What filling tabs anew had found -- which chats had shown their first message, which messages were too far back -- was kept by chat id alone, for as long as the program ran: shared by the accounts, and kept from one session to the next; so was which message a link had led to, which then filled a tab opened after a reconnect from it.

### Translations

- **Czech, German, Polish, Albanian and Ukrainian are complete again**, with the strings 0.9.6 added: forwarding, copying a message's file or picture, a group's news, and who deleted a message; and those 0.9.7 adds: downloading media automatically, asking to join a chat, why a secret chat was not created.
- **The same languages have the strings added since: the local database's password, forwarding to several chats at once, the buddy-list group of those not in the contacts, and reporting a group's member.** Some had been matched by msgmerge to older strings they resembled, and said, for instance, "New password" for "Database password" or "Enable secret chats" for encrypting the database.
- **The notices of a secret file received, and the "Send read receipts" option, are translated**: they were marked for translators but not looked up. All five languages have them.
- **"User not found", and the error for a name that several users go by, which then names it, are translated wherever a user is looked up by name**: sending, calling, adding to a group, kicking, creating a secret chat. They were in English but in two places, in four wordings, and the secret chat's error began in English too.

## 0.9.6 (2026-11-14)

### Features

- **A message's menu forwards it: to a buddy or a chat of this account, or of another, chosen in a dialog whose field searches the list as you type.** Within the account, Telegram forwards the message, so that what it carries goes without being uploaded again, marked as forwarded, as the phone app has it. To another account's buddy, or to a chat of its that is open, the message's text is sent through that account, headed by whom it came from; its file goes by file transfer, where that protocol sends files to the buddy, and is otherwise said to be left out. Elsewhere than Pidgin, the dialog is libpurple's list.
- **An account option sends a file sent by file transfer ("Send File...") as what its content is, as a pasted one goes: a picture as a photo, a video as a video, an Opus recording as a voice message, with its length, anything else as a file.** Off, as by default, every file goes as a file, as before. It is for front-ends that send everything they attach as a file transfer, having no placeholders to choose by. By **Herrie82**.
- **In Pidgin, a chat's reactions are kept up to date while its tab is shown, as the phone app does for the chat on its screen, and its messages are read as they come into view.** A tab is shown while it is the one chosen in its window and the window is not minimized: Telegram tells the reactions in channels and big groups only to those looking at them. A message is in view once its tab has not scrolled for a second, while its window has the focus and the screen is not locked, as the desktop's screen locker tells over D-Bus, nor blanked by the X server, nor its monitor asleep; as Telegram has it, reading it reads those before it too. A tab not shown, or left in a window without the focus, leaves its messages unread. Elsewhere, a chat is kept up to date while its conversation is open. While libpurple takes the user to be idle, by Pidgin's setting, the chats are closed, and nothing is read; otherwise Telegram is told the user is online, as it needs to keep the reactions of messages seen up to date: contacts may see that, and the phone gives no notifications meanwhile.
- **A group's own news is told in words: "X created Physics", "X added A, B", "X joined", "X joined by an invite link", "X left", "X removed Y", "X pinned a message", rather than "Unsupported message type".** Members are named as TDLib has given their names, and "Unknown user" where it has not yet; an anonymous channel post names nobody. By **Herrie82**.
- **A message or a call can be addressed to a phone number, such as +15555550100, or a Telegram @username, as well as to a buddy's id or display name.** A display name still comes first; a username matches without regard to case, with or without its @. By **Herrie82**.
- **Where the front-end has no dialogs to ask in, signing in asks for the code, the password or a new account's name in a conversation with a buddy called "Telegram"**, whose answers are taken as the input, rather than giving up or waiting forever. By **Herrie82**.

### Fixes

- **In Pidgin, a message's own items are in the menu of its picture too, after "Save Image...", and in the menu opened beside its last line.** Pidgin's picture menu is its own, which GTK's of the text was never part of; and to the right of a message's last line, or over the right half of its last character, the message was taken to have ended already.
- **A message forwarded to a chat whose tab was not open has its menu, rather than "The message has been deleted."** The tab, opened and filled from Telegram meanwhile, showed the message by the temporary id it had while being sent.
- **A forwarded picture, or one replying to a message, is no longer preceded by an empty line.** The picture begins a line of its own already.
- **The notice of a message deleted from its menu here names us as who deleted it, and every deletion notice names who sent the message, in a private chat too, and our own messages as well.** Telegram does not say who deletes a message; the log of a supergroup's events tells only its administrators. Only a channel's post signed by nobody has no one to name. Naming the sender in a group, as the start of it, is by **Herrie82**.
- **The account option "Keep inline downloads" works again**, setting TDLib's use_storage_optimizer, which took the place of the parameter it used to set. By **Herrie82**.
- **A call to a user whose id is beyond 2³¹, as many now are, goes to that user**, the id no longer truncated on its way. By **Herrie82**.
- **Logging in with many contacts is faster: the chats missing for them are asked for 16 at a time, not one by one.** By **Herrie82**.
- **A group or channel in the buddy list that TDLib has not told of opens all the same, if it can be found, rather than nothing happening.** TDLib is asked for it by its id, from what it has stored, and then Telegram by its public name, which the buddy list now keeps for a public group or channel; only a chat with the same id counts, a name being free to go to another. If neither finds it, a dialog says so.
- **A chat read to its end on another device no longer shows as having unread messages, in Pidgin's tab and the counts of the tray and the buddy list's menu, once Telegram tells that.** It tells every session, connected but offline too; a chat read only in part keeps Pidgin's mark, which counts what came since its tab was looked at.

## 0.9.5 (2026-11-01)

### Features

- **In Pidgin, a message's reactions are listed in a line under it, kept up to date as they change.** Each with its count if more than one, our own in bold; a custom emoji as its picture, unless the account shows custom emoji as ordinary ones. The notices of reactions stay, and the line is not logged.
- **In Pidgin, a reaction under a message, pointed at, lists who gave it in its tooltip.** Those Telegram names with it at first, the latest few in a group, then all of them, up to a hundred, once fetched; channels name nobody.
- **In Pidgin, a conversation opened is filled with its messages from Telegram from the first unread one, scrolled to it, with 50 read ones before it, and more if they still fit the window, as the phone app does, and with what Pidgin's log of it has that Telegram does not.** From the log come the notices, such as of edits and reactions, and messages since deleted, struck out or left out as set for the chat; a message the log does not name goes in only if Telegram has none at much the same time. Only logs in HTML are read.
- **In Pidgin, scrolling a conversation to its top, or turning the mouse wheel up there, fills it anew from 50 more messages before the earliest it showed, which stays at the top, and more if they still fit.** Until the chat's first message is shown, or the conversation holds as many lines as Pidgin keeps.
- **In Pidgin, a reaction to one of our messages that the conversation does not show fills the conversation anew, from that message to the latest, as the phone app does.** Up to as many messages as Pidgin's scrollback setting keeps; the messages are taken from TDLib, which has them stored, and are not logged again, nor are big files offered for download again.
- **In Pidgin, an edited message is written over its earlier version, which keeps its header, and a deleted one is taken out of the conversation, or struck out where it stands, as set for the account or the chat.** The notice of the edit or deletion still follows at the end of the conversation, linking to the message, and the log is as before. Messages shown before this version are told of by the notice only.
- **In Pidgin, a reply's quote and the notices of an edit, a deletion or a reaction link to their message, scrolling the conversation to it.**
- **Formatted text is shown as such, and sent so: bold, italic, underline and strikethrough, both ways, typed with Pidgin's formatting toolbar.** Received, code is in a monospace font, a pre-formatted block kept as it is, a link with text of its own a link, a spoiler grey on grey until selected, and each line of a quote after a bar, as the phone app has it; messages, captions and the new text of an edit's notice alike. Sent, a link with text of its own goes as such too; fonts and colours, which the toolbar offers all the same, are dropped. A message edited in the input field comes there with its formatting, which the edit keeps, and an edit of its formatting alone counts, its notice saying "formatting edited". Until now the formatting of messages received was dropped, but for custom emoji, and what was sent was stripped of it.
- **In Pidgin, right-clicking a message adds its own items to the menu of the conversation's text: a reaction can be added or taken back, and the message edited or deleted, as Telegram allows.** An edit is made in the conversation's input field, tinted meanwhile, where the next message sent replaces the one edited; Esc, /cancel, the menu or sending it unchanged gives the edit up, and what the field held before comes back. Elsewhere, a dialog, in plain text. Reactions that need Telegram Premium are offered dimmed, to be tried; the paid ⭐ asks how many Telegram Stars to spend; custom-emoji ones are not offered. A reaction that cannot be set is reported in the conversation.
- **A chat with reactions to our messages not seen yet is marked with ❤️ before its conversation's title and, in Pidgin, its contact's name in the buddy list, as the phone app marks it.** The reactions count as seen once the conversation is, and the mark goes.
- **Blocking someone in Pidgin blocks them on Telegram, and unblocking unblocks them; Pidgin's list of blocked users follows Telegram's.** A message's menu offers to block or unblock its sender, contact or not. Pidgin's privacy setting for the account becomes "block only the users below", as Telegram has it.
- **A message can be reported to Telegram's moderators from its menu, and a chat that Telegram takes reports about from the contact list and the conversation's More menu.** The reason is picked in as many steps as Telegram asks for, then details given, if it wants them.
- **What is pasted into a message, files copied to the clipboard or its picture, is sent with the message, written in its text as a numbered placeholder: [Image#1] or [Video#2] sends a picture or video as such, [name#N] sends thing N as a file under that name, its own, as [report.pdf#3], or any other.** The text after one is its caption, and several in a row go as an album, up to ten. A file gone by the time the message is sent keeps it from being sent. In Pidgin, the input field shows a placeholder as a thumbnail of its file, as tall as five lines of its font, the placeholder in its tooltip: the picture itself, the one file managers keep, or one the thumbnailer registered for the file's type makes. Editing a message with a picture, video or file shows it by a placeholder too, before the caption: put another in its place, or write it as a file or under another name, and it is replaced, as far as Telegram allows, fetched first if it is not here. In Pidgin, a placeholder's menu in the input field, or its thumbnail's, switches it between the two, or takes it out; pasting into the input field puts the placeholders there, of the files or the picture, as does dropping files onto the conversation, group chats too, or a picture from a browser, which is fetched; /paste does the same, and elsewhere, as in Finch, says the placeholders, the clipboard read with xclip, if installed; if xclip fails, what it says is the command's error.
- **In Pidgin, a message's file can be copied to the clipboard from the message's menu, "Copy the file", or "Copy the picture" for a photo or a still sticker, and from the menu of its link.** Downloaded first, if need be. It is offered as the file, for a file manager to paste a copy, or another conversation to send it, as its path, for text, and, being a picture, as the picture itself, for a program that takes one.
- **In Pidgin, a file can be dragged out of a conversation, by its link or by its picture, and dropped into another program, a file manager or another conversation, which sends it.** A photo or a still sticker drops as a picture too, and a video's cover as the video. The file is fetched as the drag begins, downloaded if need be, and the drop waits up to five seconds for it.
- **In Pidgin, a video's cover is shown in the size of it at least twenty lines of the conversation's text tall, so that it grows with the font.** Rather than one as wide as a thumbnail, 320 pixels, which was small; a video without a cover still shows its thumbnail, the only picture of it Telegram sends.

### Fixes

- **In Pidgin, "Save Image..." suggests the picture's own file name, a photo's, a sticker's, a custom emoji's or a video cover's, rather than none.**
- **Messages that came while the account was offline are all shown once it connects, not only the latest 80 of a chat.** Fetching them stops at the last message seen before, or the first older one if it has been deleted since, which is what the limit guarded against. Like those filling a conversation, they make no sound, nor any notification, which only messages coming now do.
- **In Pidgin, "Last Said" on our own entry in a group chat's member list goes to our latest message there, rather than being disabled.** Pidgin finds it by the name a message is written under, which for ours is not the one the list has us by.
- **Our own entry in a group chat's member list shows our information, as anyone else's does, rather than "User not found".** Group chats list us by the account's name, our phone number, which the lookup took for a display name.
- **A photo whose file cannot be read is shown as the link to its file, rather than as a picture Pidgin never loads.** Pidgin shows only pictures put in its image store, never those of `<img src=...>`.
- **A link to the file of a message we sent, clicked, opens it rather than saying the message is not found.** The link named the id the message went by while being sent, which Telegram replaces once it is.

### Build

- **Pidgin's headers are needed to build, for features of its conversation window, and `-DNoPidgin=True` builds without them.**
- **GIO is linked, for the types of the files pasted, told by their content, never their names, as shared-mime-info's magic has them.** It comes with GLib; without shared-mime-info's database installed, every file goes as a document.
- **TDLib 1.8.44 or newer is required, as is checked, rather than the 1.8.0 still declared, which the code had long outgrown.** Video covers came with 1.8.44; later changes to TDLib's API are followed whichever release is found.

## 0.9.4 (2026-10-27)

### Fixes

- **A video's file link gives its file size and, where it has other sizes, is marked as the original, which is no longer listed among them.**
- **A conversation with someone new stays in its tab when they join the buddy list, instead of moving to another.**
- **A stranger who writes to you is no longer added to the buddy list while Telegram offers to report them as spam.**
- **A deleted account's buddy keeps its name, marked "(deleted)", and moves to the group "Deleted Accounts (Telegram)", instead of losing its name.**

## 0.9.3 (2026-10-19)

### Features

- **Edits and deletions of messages already shown are reported in the conversation.**
- **Locations, venues and live locations are shown as `geo:` links.**
- **An account option shows messages from channels and groups you have not joined.**
- **Reactions are shown, custom emoji among them, as messages from whoever reacted.**
- **In Pidgin, a file is linked to its message and fetched when clicked, so the message is shown whole at once.**
- **Custom emoji are shown as pictures in Pidgin, in messages as in reactions.**
- **In Pidgin, each size of a photo or video has a link of its own, and an account option chooses which video to prefetch.**

### Fixes

- **TDLib's log goes to the debug window instead of stderr.**
- **File links work in front-ends other than Pidgin.**
- **Channels you are not a member of no longer open conversations.**
- **Front-ends that show no pictures, such as BitlBee, get links to photos and stickers instead.**
- **Notices in channels no longer name "Channel post" as though it were someone.**
- **The tab of a channel you have not joined keeps its title.**
- **Photos and quotes in messages fetched to catch up with a chat no longer arrive out of order.**
- **A quote of a channel's post names the channel, not "Unknown user".**
- **"Show invite link" shows a public chat's t.me address.**
- **A photo is shown in a size within the auto-download limit, where it has one, rather than asked about.**
- **A video's file link gives its picture size, and the original among its sizes is marked as such.**
- **A video's preview is the cover its sender chose, where there is one, rather than its first frame.**
- **Animated stickers and custom emoji are transparent around the picture, instead of on a white square.**
- **Temporary files of images sent and of downloads are no longer left behind.**
- **Animated stickers no longer write one element past the end of a palette array, and the
  colours of a part of the picture that has no pixels are no longer left unset.**
- **A download of a standard file no longer copies unset message fields.**

### Translations

- **Czech, German, Polish and Albanian are complete again.**

### Build

- **libwebp and libpng are no longer needed: stickers are decoded by the front-end's GdkPixbuf.**

### Tests

- **CI runs the tests under Valgrind** (Alpine x86_64, x86 and aarch64; FreeBSD), **and built with
  AddressSanitizer and UBSan** (Alpine x86_64 and aarch64, and FreeBSD; Alpine has no sanitizer
  runtime for 32-bit x86).

## 0.9.2 (2026-10-11)

### Behaviour

- **Self-destructing messages are shown by default.** The `show-self-destruct` account
  option can still turn them off.

### Fixes

- **A front-end that supplies no UI information no longer triggers GLib warnings.**
- **A plugin built against one TDLib release no longer crashes when run with another.** TDLib's
  C++ libraries carry no version in their sonames, so nothing stopped the mismatch, and the
  first update holding a class whose layout had changed brought the front-end down. The plugin
  now compares the running TDLib's version with the one it was built against and, if they
  differ, logs a GLib CRITICAL and declines to load.

## 0.9.1 (2026-10-04)

### Fixes

- **A group chat you administer is no longer missing from the buddy list.** The same gap
  dropped every administrator from the member list of every group chat.
- **Joining a public group by its link now shows the group.**
- **Translations are found wherever the plugin is installed, and display correctly in
  locales that are not UTF-8.**

### Translations

- **Ukrainian**, complete.
- **Translations are maintained in this repository now**; upstream's Transifex project is
  not used.

### Build

- **CMake 4 can configure the build**, which it refused while the build asked for CMake 3.2.
- **Improved portability.**

### Tests

- **The test suite compiles and passes again**, against TDLib 1.8 — 128 tests, all green.
  It had not built since 1.7.9, and the two fixes above are bugs it found as soon as it ran.

## 0.9.0 (2026-09-27)

This is the first release from this fork. The upstream project,
[ars3niy/tdlib-purple](https://github.com/ars3niy/tdlib-purple), published 0.8.1 on
2021-12-17 and has not had a commit since; several good pull requests have been sitting
open there since 2022.

An enormous thank-you is owed to **Ben Wiederhake**, whose
[fork](https://github.com/BenWiederhake/tdlib-purple) kept this plugin alive through the
entire dormancy. Ben did not merely patch it — he acted as the project's de facto
maintainer, gathering, reviewing and carrying other people's work long after upstream
stopped answering. A large fraction of what is listed below reached us through his branch,
and where an item originated with someone else, Ben is the reason it survived at all.
This release would not exist without him.

### TDLib compatibility

Upstream 0.8.1 required *exactly* TDLib 1.7.9. This release tracks the modern API and
builds against 1.8.x, tested against **1.8.48**.

- Initial port to the TDLib 1.8 API. Written by **ludo** (upstream PR #154, which is still
  open and unanswered), and picked up and preserved by **Ben Wiederhake** on his branch,
  which is how it reached us.
- Adaptation to TDLib 1.8.48: message origin types, authorization state handling,
  `tdlibParameters`, reply-to field access, and error handling in
  `updateMessageSendFailed`.
- Outgoing file transfers migrated to the current API (`preliminaryUploadFile` and
  `cancelPreliminaryUploadFile`, replacing the removed `uploadFile` and
  `cancelUploadFile`). The implementation is **667bdrm**'s, from the TDLib 1.8.34 port —
  again carried and curated on **Ben Wiederhake**'s branch, and taken from there
  verbatim so that our two trees stay easy to reconcile. Hats off to both.

### Features

- **Self-destructing messages can now be displayed anyway**, controlled by the
  `show-self-destruct` account option (off by default). Authored by the ever-generous
  **Ben Wiederhake** — this is his own work, offered upstream as PR #159 in May 2022 and
  never merged there. Our thanks for both the feature and the patience.
- **Videos are shown with their thumbnail**, the preview image the sender's client attaches
  to a video, animation or round video message. The picture leads the message, with the
  link to the video directly beneath it and the caption below that; where there is no link
  yet, the notice about the download follows instead. That includes videos over the
  auto-download limit, which can now be recognised before deciding whether to download
  them. Each message waits briefly for its thumbnail, in the same queue that keeps messages
  in order, so a preview never lands below messages that arrived after it; a thumbnail that
  takes too long is skipped. Thumbnails in MPEG4 format, which some animations carry, are
  not shown. The picture is marked up as part of the link, but Pidgin 2.14 activates a
  link only from its text — an inline image is a widget of its own there — so for now the
  link beneath the picture is the thing to click.
- **Group chats you are not a member of are no longer added** to the buddy list, with a
  corresponding correction to the member-status check. Authored by **Björn Bidar**
  (upstream PR #163, likewise still open), and delivered to us — with our gratitude —
  by way of **Ben Wiederhake**'s branch.
- **Messages of unsupported types now show what they contain.** Below the usual
  "Unsupported message type" notice comes TDLib's own description of the message — a
  poll's question and options, a venue's address, a service action's text — shown
  verbatim in a monospace font, with empty fields and file-cache details left out and
  long descriptions cut short. It covers every type TDLib can deliver, including ones
  added after this release, without the plugin having to know them.

### Behaviour

- **History backlog fetching is capped at 80 messages** (was 10000). This stops an
  endless history-fetch when the plugin loses its position in a chat because the stored
  last-message id refers to a deleted message, and makes start-up markedly less spammy.
  Authored by **Mike Kazantsev**, and — once more, and with feeling — brought to us
  through **Ben Wiederhake**'s branch. Note this affects only the catch-up path; a first
  fetch of an unread chat remains capped at 100 messages, as it always was.

### Fixes

- **Files whose names contain spaces, non-ASCII letters or other characters a URI cannot
  carry literally can now be opened from the conversation window.** Such a file was saved
  correctly, but clicking its link produced *Failed to open URI* and a path full of
  `%25D0%25A1…%2520…`. The cause is on Pidgin's side: its `file://` link handler strips
  the scheme and passes the remainder to `purple_notify_uri()` as though it were a plain
  filesystem path, which is then percent-encoded a second time and handed to `xdg-open`,
  which — finding no scheme — encodes it once more. Neither encoding the path nor leaving
  it bare survives that. The link target is now a complete, correctly encoded `file:` URI
  behind a second `file://` prefix, so that Pidgin strips one and is left holding the URI
  intact; every opener it may invoke (`xdg-open`, `gnome-open`, `kfmclient`) accepts a URI
  as readily as a path. Encoding also makes the old refusal to show a file whose path
  contains a double quote unnecessary, so that has been dropped.
- **Captions of files received as standard file transfers are no longer lost.** With
  file downloads set to "Standard file transfers" (the default outside Pidgin), a file in a
  private chat arrives as a transfer request, which puts nothing in the conversation, and
  its caption was dropped, along with the reply or "forwarded from" header that goes with
  it. A caption now appears in the conversation, headers included, as it does for a file
  shown inline. This bug predates the fork; it is present in 0.8.1 unchanged.
- **Names containing markup characters are shown correctly.** Values chosen by a remote
  party — a file name, a contact's display name, a group title, the caption of a photo or
  file, the text of a quoted message — reach the conversation window, which libpurple
  renders as HTML, but were inserted without escaping. A name containing `&`, `<` or `>`
  was mangled, and one containing a tag was swallowed outright. Such values are now
  escaped wherever they enter conversation markup: the file hyperlink, the four download
  notices and the two for self-destructing files, the sender prefix shared by every in-chat
  notice, captions (which are now treated exactly like the text of an ordinary message),
  the quoted-reply header and its quoted text, the "forwarded from" header, and the
  group-title-change notice. Text bound for
  `purple_request_*` dialogs is deliberately left alone, as Pidgin escapes that itself.
  This bug predates the fork; it is present in 0.8.1 unchanged.

### Build

- **The bundled third-party libraries have been dropped.** The vendored copies of `fmt`
  and `rlottie` — some 74,000 lines of foreign source carried in-tree — are gone, and both
  are now located as system packages via `pkg-config`. Distribution packagers no longer
  need to unbundle them, and security fixes in either library arrive through the system
  rather than waiting on this repository to re-vendor them.
- **Builds cleanly when the Telegram VoIP library (`tgvoip`) is absent**, disabling voice
  call support automatically rather than failing. Can also be forced with the `NoVoip`
  CMake option.
- `build_and_install.sh`, a single script that performs the whole build, courtesy of
  **Ben Wiederhake**.

### Known issues

- **Voice calls are untested, and are absent from any build made without `tgvoip`.** When
  that library is not found, call support is compiled out entirely (`NoVoip`), which is
  the case on the machine where this release was prepared and exercised. The call code has
  therefore not been run at all against the 1.8 API, and should be treated as unverified
  rather than as working.

---

Earlier history is that of the upstream project; see
<https://github.com/ars3niy/tdlib-purple> for releases up to and including 0.8.1.
