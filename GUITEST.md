# Testing in the GUI

The automated tests drive the plugin through a mock of libpurple and TDLib. They cannot see
what GTK, Pidgin and a real Telegram server do: whether a hook is accepted, a menu closes, a tab
turns red, or TDLib polls the right messages. This list is what a person checks in a real Pidgin,
against a real account, before a release and after changing the parts each test names.

Each test says what to do, what should be seen, and where the debug log can confirm it. The
"Since" line names the release or the bug that the test was written for: a test is added
whenever a failure is found that only the GUI showed.

## Setting up

* Pidgin with the plugin installed, started with its debug output kept, in a file only you can
  read, in a directory only you can write to, such as your home:
  `cd && rm -f pidgin-debug.log && (umask 077; pidgin -d > pidgin-debug.log 2>&1)`, the file removed
  first, as one already there keeps its permissions. TDLib's own log goes there too, at the
  verbosity of Pidgin's debug window; its verbose mode gives TDLib's requests and updates. The
  log holds messages, names, phone numbers and, while signing in, the login code: take out what
  is private before showing any of it to others.
* A group of your own to test in, named however you like, with at least one other member who
  knows it is for testing: messages can then be sent, reacted to and deleted freely, and
  someone there can confirm what reached them. Do not test in others' groups.
* Telegram's phone or desktop app on the same account, to see what the server has.
* A busy channel, with posts that keep getting reactions, for the reaction counts.

In the log, the plugin's own lines start with `telegram-tdlib:`, TDLib's with `tdlib:`. A
request the plugin makes appears as TDLib's `Receive request N: <name> {`.

Without Telegram Premium, an account gives one reaction to a message: a test's reaction takes
the place of the one given before.

## Driving Pidgin with synthetic input

The tests can be done by a script or an agent, with input made up by a tool, on the tester's
own display. Such input is not a hand on the mouse, and whatever tool is used, look out for:

* A click that lets the button go at once, before the menu it opens is up. GTK's menu then
  still takes the right button for the one that picks, from the menu and its submenus, and a
  left click in a submenu closes it with nothing picked: pick with the right button too.
* A screenshot that grabs the pointer or the display, which closes any open menu.
* Input going to whatever is under the pointer and has the focus: the tester should not be
  using the display meanwhile.

With X11's `xdotool`, for example, `click 3` is such a click; `xwd -root` takes screenshots
without a grab, where ImageMagick's `import` grabs; and `xdotool search --onlyvisible --pid`
finds a menu, as one of Pidgin's windows.

## Starting and quitting

### S1. Start with conversations open

Quit Pidgin with a tab or two of Telegram chats open, and start it again.

* No warning `Cannot tell which tabs are shown` in the log, and no GLib warning about emission
  hooks.
* Each tab is filled with its messages once it is shown: `Redrawing chat <id> ... N messages`.
  Note how long it took from `Opening chat <id>`, which is logged as the tab is shown: at once
  for the chosen tab of each window, and for one behind it when it is switched to.
* A tab of a chat with nothing unread is not marked as having new messages.

Since: 0.9.6, whose focus hook GLib refused, so that no tab was known to be shown.

Have one of them, all read, with a reply among its last fifty messages to a message much older, its
tab not the one in front.

* Its tab's title stays in its usual colour, not marked as having something new.

Since: the messages after such a reply, shown a moment later while the older one was fetched, marked
the tab.

### S2. No disconnect notice after a restart

Quit Pidgin with a group's tab open, start it, and open the tab.

* The tab does not show "The account has disconnected and you are no longer in this chat",
  which Pidgin writes into its chats as it quits.

Since: the notice was logged at every quit and shown again when the tab was filled.

### S3. Signing in

With a fresh Pidgin profile (`pidgin -c <directory>`) or an account not yet signed in, add the
account and enter the login code Telegram sends, and the two-step verification password if the
account has one.

* Pidgin's dialogs ask for each, take what is entered, and the account connects.

### S4. Messages missed while offline

Quit Pidgin, have someone send several messages to a private chat and a group, start Pidgin.

* All of them are shown, in order, not only the latest.

### S5. Encrypting the local database

On a copy of the profile, or with an account whose database can be lost, turn on "Encrypt the
local database with the password" in the account's settings, with a password not remembered, and
connect.

* Pidgin asks for the password; then the plugin asks for it again, warning how long rewriting the
  database takes, and a notice not to quit stays up until it says the database is encrypted.
* The debug log names the database directory as encrypted ("using database directory ..., encrypted").
* Connecting again asks for the password, and a wrong one is refused, the account staying
  disconnected; the right one connects.
* "Change the database password..." with two different passwords asks again; with the same one,
  the database is encrypted anew and the new password opens it next time.
* Turning the option off asks for the password at the next connection, and goes back to TDLib's
  built-in key.

### S6. Deleting an account

Never with a real account: in a fresh Pidgin profile (`pidgin -c <directory>`), add an account of
a made-up number, with "Encrypt the local database with the password" on and no password, so that
it stops at the dialog asking for it before TDLib goes online. Put a file or two in its folder,
`<directory>/tdlib/<number>/photos/`, and in `<directory>/logs/telegram/<number>/`. Open two
conversations of it, as over D-Bus with `PurpleConversationNew`, then delete the account in
"Accounts".

* Pidgin stays up as the account goes, and as the kept tabs are switched between, their menus
  shown: they have a stand-in account, as Pidgin takes a tab's account for there.
* Both tabs say "The account was deleted. The conversation's logs are kept.", and so do their logs.
* A dialog offers the chat logs, pictures, documents and database, each with its size, none ticked,
  and gives the full paths of the account's folder and its logs. "Keep" deletes nothing; a box
  ticked and "Delete" deletes only that, and a dialog says how much was freed.
* Closing the last kept tab leaves no warning in the debug log.

Since: libpurple closed a deleted account's tabs, and a tab kept with no account crashed Pidgin.

### S7. A group's settings after reconnecting

In the test group's menu, change what becomes of its deleted messages, and move its entry to another
group of the buddy list. Disable the account and enable it again; then restart Pidgin.

* After each, the menu has the choice as it was left, and the entry is where it was moved to.
* A group left on the phone goes from the buddy list.

## Reading and the tabs shown

### T1. Read as seen

With a chat that has unread messages, open its tab in a focused window, and scroll slowly.

* The phone app shows the messages as read as they come into view, not all at once.
* Log: `viewMessages` requests listing the messages on screen, oldest first.

### T2. Not read unseen

Leave the window unfocused, minimized, or the screen blanked, while messages arrive.

* They stay unread in the phone app until the window is focused and they are on screen.

Since: 0.9.6.

### T3. Read elsewhere

Read a chat in the phone app while its tab is open in Pidgin, not focused.

* The tab, the tray and the buddy list's menu stop counting it as unread.

## Reactions

### R1. Reaction to a text message

Right-click a text message, pick a reaction from the menu.

* The reaction appears under the message, in Pidgin and the phone app.
* Log: `Reaction <emoji> to message <id> picked`, then `addMessageReaction`.

Click a reaction someone else gave, on the line under a message; then click it again.

* The first click gives it as ours too, in bold, its count one more; the second takes it back.
* Log: `Reaction e<emoji> to message <id> clicked: giving it`, then `taking it back`.
* Pressing on a reaction and dragging off it before letting go does nothing; clicking the paid
  one (⭐) asks how many stars, as the menu does.

### R2. Reaction to a picture

Right-click the picture of a photo sent without text, and pick a reaction from the message's
items after "Save Image...". Do the same with a video's preview picture.

* The reaction is given, as in R1; the menu does not just close with nothing done.

Since: the menu of a picture opened on the button's release dropped picks made in its submenus.

### R3. Taking a reaction back

Pick the reaction already given, from the same menu.

* It is removed in Pidgin and in the phone app.

### R4. Counts kept up to date

Open a busy channel's tab in a focused window, with several posts on screen, and watch it for a
few minutes beside the phone app.

* The counts under every post on screen follow the phone app's, not only those of the latest.
* Log: TDLib's `messages.getMessagesReactions` queries, every 15 seconds or so, list the posts on
  screen.

Since: 0.9.6, whose read receipts went newest first, so that TDLib polled the oldest of them.

### R5. Who reacted

Point at a reaction under a group's message.

* The tooltip lists who gave it.

### R6. Reactions to our messages

Have someone react to a message of ours, with its chat's tab closed.

* The chat is marked with ❤️ before its title and its buddy's name, until the tab is opened.

### R7. A reaction to an older message of ours

With the chat's tab open, have someone react to a message of ours older than the earliest the tab
shows.

* The tab is filled anew from that message to the latest, the reaction under it, if they fit in
  the lines Pidgin is set to keep of a conversation (its "scrollback_lines" preference).
* For one further back than that, the tab stays as it is, and the debug log says the message is
  further back than the tab holds.

## A message's menu

### M1. Edit and delete

Give a message of ours a reaction and take it back, then edit it from its menu, and right-click
its edited text.

* The edit is written over the message in Pidgin and the other members see it.
* The menu of its edited text has the message's items, as on its sender's name.

Edit a word in the middle of another message of ours, never edited before, that ends with an emoji,
or another smiley Pidgin's theme shows as a picture.

* Only the word is marked as changed; the smiley at the end is not marked as added.

Edit a word of a reply of ours twice.

* Each time only that word is marked as changed: the address of the link to the message replied to
  is not shown, as removed, over the text.

Put the window at the bottom of the screen, and right-click the last message of the tab, then the time
in the notice of an edit.

* Each menu has all of its items in sight, without the arrows that scroll it, going up from the pointer
  if there is no room below it.

Then delete it.

* The deletion takes it out, and the notice names us, as having deleted our own message: in
  English, "deleted their message".

Since: an edit forgot that the message was ours, so that deleting it named us as its sender like
anyone else's; and the text of an edited message whose reactions had been taken back got no
items of its own in its menu; and a smiley shown as a picture was left out of the text an edit
was compared with, so that it was marked as added.

### M2. Forward

Forward a message from its menu, to a buddy of this account and to a chat of another account,
picking each in the dialog by typing part of its name.

* It arrives at both, as a forward where the destination is Telegram.

Forward one again, ticking two destinations: type part of one's name, tick it, type part of the
other's, tick that too, and press OK.

* The first one stays ticked while the list shows only the second.
* It arrives at both; with none ticked, Enter forwards it to the one picked, as before.

Forward one more, typing a few letters that leave several in the list, then pressing Down and Up
in the field, past both ends too.

* The one picked moves down and up the list, scrolled to; the text typed and the cursor stay in
  the field, and at either end the pick stays put. Enter forwards to the one picked.

Open the dialog once more and look through the list.

* This account's buddies and chats are named alone; other accounts' have their protocol and
  account after theirs, as "(WhatsApp: +1555…)", and each entry has its protocol's icon.
* Under each Telegram group, in grey and smaller, are some of its members, five at most, "You"
  last, and how many more there are; typing a member's name finds the groups they are in.
* Channels we only read, and groups where we may not write, are not in the list.
* Another account's chats are there even when closed: an IRC or XMPP room says "Not joined:
  forwarding joins the room" under it. Forward to a closed WhatsApp group: its window opens and the
  message arrives there.

Forward a video with a caption to a WhatsApp group, open and closed, and to an IRC room.

* In the WhatsApp group the caption arrives, then the video, as a file sent there. Log: `Sending
  <path> to <group> of <account>`.
* To IRC, which sends no files into rooms, neither goes: the Telegram chat says "The message was not
  forwarded to …: files cannot be sent there".

### M3. Files of a message

On a photo: "Copy the image", paste into another program; "Save Image...", check the name it
suggests. Drag a file's link out of the conversation into a file manager.

* Each gives the message's own file, under its own name.

Right-click a video's link, under its cover, and a link to another size of a
video or picture, where it has one.

* The link's own "Copy the file" is on top, then a separator, then the
  message's items in the order its text's menu and its picture's have them:
  reactions, "Forward…", "Report the message to Telegram…" and the rest, with no second
  "Copy the file" of the same file. A photo's keeps its "Copy the image".

Start Pidgin with a `PATH` whose first `xdg-open` is a script that writes a line to its standard
error and ends with `exit 3`, as `xdg-open` does where nothing opens the file. Click a file's
link in the test group, then choose the account's "Open the folder of downloaded files".

* The conversation says "Could not open <file>: xdg-open failed with exit code 3: …", with what
  `xdg-open` wrote; clicking again tries again. For the folder, an error dialog says "Cannot open
  the folder of downloaded files", above "xdg-open failed with exit code 3: …".
  Log: `Opener xdg-open: …`.

Then restart Pidgin with its usual `PATH`, so that the tests after this one open files.

### M4. Giving up an edit

Type a message without sending it, then start editing one of ours from its menu, and press
Escape. Do it again, and send the edit this time.

* Escape leaves the message as it was; either way, the text typed before comes back into the
  input field.

### M5. Reporting a sender

Right-click a member's message in a group, then one in a private chat and a channel's post.

* In the group, the menu has "Report <the member's name> to Telegram…", besides "Report the
  message to Telegram…" where Telegram takes reports of its messages (not in a small group of
  our own);
  in the channel it does not, nor in a private chat with a contact, as Telegram takes no report
  about them; a stranger's chat that offers to report them has it (below).

* Chosen, any of them first asks "Report <name> to Telegram?", or "Report the message to
  Telegram?", with Cancel the default: Cancel, or Enter, sends nothing.

Choose it only for someone who deserves it, and confirm: it does report them. Then:

* Telegram's reasons are asked for, as for a message, and how it went is told in the group,
  without a private chat with them opened; or that Telegram takes no report about them.

When a stranger writes first, as spammers do, right-click their message, and their buddy, under
"Telegram: not in contacts".

* The message's menu, the buddy's, the conversation's "More" and its tab's (right-click the tab's
  title) all have "Report <their name> to Telegram…", the name their tab shows, never their
  "id…" or nothing; so does the question asked then. Another account's tab has nothing of ours.
  The tab's menu has it whether the tab is right-clicked on its name, its icon or beside them,
  with several tabs in the window, and on a tab other than the one shown.
* Every tab's menu, of a contact, a group or a channel not joined, also has all the items its
  buddy list entry's menu has, once each: "Download media automatically" picked there ticks the
  same setting as in the entry's menu, and pictures on screen are fetched at once. They come right after the list of
  tabs, ahead of Pidgin's "Close other tabs" and the rest, on the first right-click as on later
  ones. A window of one group alone has no tabs, but a bar with its name: right-clicked, it has
  them too (a contact's bar has the contact's own menu).
* What is turned on and off there has a check box, ticked while it is on, under the same name either
  way: in the buddy list's menu, in Conversation > More and in the tab's, in the same place in all
  three. Picked, it is the other way in each, More opened a second time included. A group has
  "Sounds" among them.
* The pointer resting on such an item, a tooltip says what picking it would do as it is now: "Uncheck
  to…" on a ticked one, "Check to…" on another.
* With that menu closed, click another conversation's tab, and press Shift+F10: the menu has the
  items of the tab in front now, not those of the one right-clicked before; on the tab of another
  protocol's conversation, none of ours.
* Chosen and confirmed, it asks nothing more: the tab says "Reported to Telegram's moderators.", and the buddy
  stays under "Telegram: not in contacts", also after a restart, and after we answer them.
* Before reporting, restart Pidgin: the buddy is under "Telegram: not in contacts" again, and
  opens their chat with its history.

With someone not a contact, whom you want as one, drag their buddy from "Telegram: not in
contacts" into a group of yours.

* They are a contact now, in the phone app too, under the name they gave themselves, and our
  phone number is not shared with them (unless our privacy setting shows it to every contact);
  the buddy stays in that group after a restart.

### M6. A message's link

Right-click a post in a public channel, and a message in a private chat or group.

* The post's menu has "Copy the message's link"; the others' do not.
* Picked, it puts the post's https://t.me/ link on the clipboard, as text: pasted into a web
  browser, it opens the post.

### M7. A message's buttons

Find a bot's or a channel's message with buttons, such as a post with links under it, or a bot's
answer with choices, and reactions too, if one has both.

* Each row of buttons is a line under the message, before the line of reactions; a link's button
  has an arrow, and its tooltip is its address. A warning's is red.
* A link's button clicked opens the address in the web browser; a bot's, the bot's answer is told
  in the tab, or the message is changed by it, its buttons too, the reactions staying under them.
* Right-clicking the buttons' lines gives the message's menu.
* A reaction given meanwhile, or taken back, leaves the buttons as they were.

### M8. Replying

Type a message without sending it. Right-click a message of the test group's other member, then
one of ours, then a picture without a caption; then a message in a private chat.

* "Reply" is the menu's first item, above "Reactions". Picked, a bar over the input field and its
  toolbar says "Replying to", their name in bold, and the message's first line, cut after 60
  characters with "…" (a picture's "[photo]"), with ✕ at its end; "yourself" for one's own. The text
  typed stays, and the input field has the focus.
* Sent, the message is a reply to that one, in the tab ("> name wrote:" over it, its text linking
  to the original) and in the phone app; the bar goes, and the message after it is no reply.
* Picking "Reply" on another message changes the bar. Escape in the input field takes the bar
  away, and the tab stays open, even with Pidgin's "close conversations with the Escape key" on;
  so does ✕, its tooltip "Don't reply". An edit begun with the bar up is given up first by
  Escape, the bar staying; "Reply" picked while a message is being edited gives the edit up.
* With two buddies of one contact in one tab, "Reply" in one, then "Send To" the other and
  "Reply" there: one bar only. "Send To" the first one again: no bar, and what is sent is no
  reply. Close the tab with a bar up: Pidgin goes on.
* Drag the tab, with the bar up, into a window of its own: Escape there still takes it away.
* Edit the reply sent, changing one word: the "> name wrote:" lines over it, and their link, are
  left as they were, and only that word is marked as changed.

### M9. An edited message's versions

Edit a message of ours twice, then edit a picture's caption of ours and remove it, or have the
other account do so. Click "edited" after each, once, with the conversation's window not the active
one; then choose "View revision history" in the message's menu.

* A window opens at the first click, in front of the others, with the message's versions, oldest
  first: "Sent", then each "Edited", each with
  its date and time, and the words added and removed marked as in the tab. The picture is shown
  with each version of its caption, right under the version's header, and once the caption is
  removed, with the caption after it, marked as removed.

Leave the window open, edit the message once more, and click "edited" again.

* The same window comes up, with the new version too.

Since: a picture fetched again after its caption was edited was shown over the message without its
"edited", so there was nothing to click; a removed caption was put before the picture. The window
opened behind the others, so that it seemed to open only at a second click, which brought it up;
the message's menu had no way to it.

### M10. Edited before the tab was filled

In a logged group, edit a word of a message of ours, of a reply of ours, and of a picture's caption
of ours; have the other account edit one of theirs. Close the tab and open it again; then restart
Pidgin and open it once more.

* Each message is where it was, once, with "edited" after it; the word changed in each text is
  marked, removed and added, as it was when the edit came, the lines quoting the message replied
  to not. No line "… edited the message from …" stands under them.
* The menu of the text has "Show the latest version", which leaves its new text and "edited"
  alone, and then "Show the latest edit".
* "edited" opens the window of its versions; the reply's has nothing of the quote marked.

Edit the first message again.

* Only the word changed now is marked, "edited" after the text once.

With Pidgin not running, edit another message of ours on the phone; start Pidgin and open the tab.

* It has its "edited", and its change marked, against the version the log has.

The same, but only making a word bold, of a message with an edit in the log already.

* It has its "edited", and no words marked.

Edit a word out of a message of ours that has it as a spoiler, and open the tab again.

* The message has its "edited"; the hidden word is not shown.
* Nor is it when the word is edited out while the tab is open.

In a private chat with standard file transfers, remove the caption of a document of ours; open the
tab again.

* The line saying that its caption was removed is there, as before.

Since: the message came back as its latest version, unmarked and without "edited", with the notice
of the edit, meant for the log only, on a line of its own under it.

Have the other account delete a message of theirs it edited, with the chat set to keep deleted
messages, then another with it set not to; close the tab and open it again.

* The notice of each deletion ends with "edited", which opens the message's versions. The first
  message comes back struck out, with an "edited" of its own that opens them too.

Since: a deleted message, gone from the tab or back from the log, left nothing to open its
versions from.

### M11. Deleted messages wiped from the log

With the chat logged in HTML, untick "Remove deleted messages" in its menu, send a message, and delete
it from the phone.

* It is struck out, its text still there, in the tab and in the log. The chat's menu has nothing of
  wiping while that is unticked.

Tick it again, and see that "Wipe my deleted messages from the log" is ticked under it, as it is
unless changed. Send another message, edit it, and delete it from its menu.

* The dialog asking to delete it has "Wipe it from the log too" ticked, and Cancel is its default:
  Enter deletes nothing.

Delete it. Then have the other account delete one of its own, with "Wipe others' deleted
messages from the log" ticked for the chat, in its menu, and another with it unticked.

* All three are gone from the tab. For ours, and the other account's first, the log has blanks where their text and their edits' new versions were, the
  header and the time still there, and the pictures they had are gone from the log's folder.
* The other account's second is still in the log.

Send another, and delete it with "Wipe it from the log too" unticked.

* It is still in the log.

Share a live location for a few minutes, stop it, and delete its message.

* Its place and route are gone from the log, "route" in the notices included, and no empty lines
  stand for them once the tab is filled again.

With "Wipe mine also when deleted on another device" on, as it is unless changed, send two more,
restart Pidgin, and, with the chat's tab closed, delete the first from the phone; then
untick "Wipe mine also when deleted on another device" in the chat's menu, and delete the second so.

* The first is blank in the log, the second still there; in a group as in a private chat.

Untick "Wipe my deleted messages from the log" there, and open the menu again.

* It no longer has "Wipe mine also when deleted on another device". Tick the first to have it back.

Untick "Remove deleted messages". Close the tab and open it again.

* The wiped messages say "(deleted)", with no "edited" after them; the other is struck out. The
  notice of the wiped message's edit ends at the link to it, with no colon introducing nothing.

## History

### H1. Opening a chat

Open a chat with unread messages.

* It is scrolled to the first unread, with read ones before it.

Leave a chat's tab open, but not the one shown in its window, while more
than a screenful of messages comes to it. Then switch to it.

* It is scrolled to the first unread, as it was when opened, not left at its end: the message
  stays in view, the tab not blanked, as the tab holds it already. Where the tab does not hold it
  and the last read before it, it is filled anew instead: so too when more came than the tab's
  `scrollback_lines` keep, Pidgin trimming them both away.
* A tab with nothing unread is left as it was, scrolled where it was.

Since: the tab was filled anew whenever it had unread messages, the first unread one, shown already,
flashing, then the tab blank a moment, then the message again.

Open, from the buddy list, a buddy who is not a contact and whose chat is not
in the chat list, such as one blocked and the chat deleted.

* The tab is filled with whatever history Telegram still has, and the buddy's
  "Report…" is in its menu where Telegram takes a report about them.
* Where Telegram does not know them, the tab says so, rather than staying empty.

### H2. Going back

Scroll to the top of a conversation, or turn the mouse wheel up there.

* Fifty more messages are added before the earliest, which stays where it was.

In a chat short enough, go back to its first message. Then have the tab filled
anew from its first unread, as in H1, and go back again.

* The earlier messages come back, up to the first one again.

### H3. Links to messages

Click the time in a reply's quote, and in the notice of an edit or a reaction.

* The conversation scrolls to that message.
* So it does to a message deleted since, struck out as it comes back from the log, as in H4.

Right-click such a link.

* The menu has the linked message's items, as its own menu has them, with no separator above
  them; or, for one deleted, "The message has been deleted." A link in a quote of a message
  from another chat has no items of a message of this one.

### H4. Our deleted messages, again

Send a message, delete it, then close the chat's tab and open it again, or quit Pidgin and start it.

* The message is struck out, as anyone else's deleted message is, or left out if the chat is set
  not to keep deleted messages.

Since: ours were logged before Telegram gave them their lasting ids, so the log could not tell
which they were, and they came back as if never deleted.

Do the same with a picture with a caption, or a forwarded message.

* It comes back whole, struck out: its header, picture and caption, not only its first line.

Since: only the first line of a message logged on several lines came back, not known as deleted.

### H5. A tab short of the newest

Open a chat, a channel best, with more than 200 messages unread and at least
50 read before them. Watch the line at the end while its messages are fetched.

* The line counts the messages fetched so far, then says how many are being
  shown, and stays until they are.
* The tab is scrolled to the first unread, with read ones before it, and holds
  at most 200 messages; the debug log says it is "short of the newest".
* It took seconds, not minutes, and Pidgin answered meanwhile: another tab can
  be gone to, and typed in, while messages are still being added below the
  first unread, which stays where it was scrolled to. The line at the end
  counts down those left, and is gone with the last.

Close the tab, open it again, and close it at once, while it is being filled;
then open it once more.

* Pidgin goes on running, and the tab is filled as at first, no message in it
  twice.

Do it once more, but disable the account while the tab is being filled, and
then with the tab closed first.

* The messages left are written, and no line says any longer that they are
  being shown; the tab closed does not open again.

Close it, and untick "Fill the tab a few messages at a time" in the chat's
menu in the buddy list. Open it again.

* It holds at most 60 messages, from those before the first unread on, all of
  them there at once, after a pause of some seconds if they have pictures; the
  debug log says it is "short of the newest".
* The menu has it unticked. Tick it again.
* In another chat, not chosen for, the tab is filled as the account's "Fill a
  tab a few messages at a time, up to 200, not up to 60 at once" says.

Scroll up to its top, as in H2.

* A line at the top says earlier messages are being fetched, then shown.
* Fifty earlier messages come, and the tab still ends where it did, not at
  the newest.

Scroll down to its end, or turn the mouse wheel down there.

* A line at the end says later messages are being fetched, then shown.
* Fifty more messages are added after the last, and what was in view stays
  there; earlier ones are taken from the top, so that the tab keeps to half of
  Pidgin's "scrollback_lines".
* Going on to the end, the newest messages come, and the debug log says "up
  to the newest".

Follow a link to one of a channel's first posts, as in H6, so that the tab
starts at the channel's first message. Scroll down for a batch or two, while
that message is still at the top, and then up to the top, past it. Then do it
again with "scrollback_lines" set to 0, in `prefs.xml` or with `purple-send
PurplePrefsSetInt string:/pidgin/conversations/scrollback_lines int32:0`.

* Nothing earlier is fetched, and the tab keeps what it had, rather than
  being filled anew with the 200 messages from the first; the debug log has no
  "Showing messages before".
* With "scrollback_lines" at 0 no more than the first 200 are written and
  the later ones fifty at a time, and nothing is taken from the top.

With "scrollback_lines" as it was, scroll down until batches take the first
message from the top, then up to the top again.

* Earlier messages are fetched again, back to the first.

Close the tab and open it again as at first, so that it stops short of the
newest again; then have a message come to the chat.

* It is not shown at the end, after the gap, but it is logged, and the tab
  turns red if not looked at.

While it stops short, right-click a message in it, and then its tab's title.

* Both menus have "Go to the latest message", which fills the tab anew with
  the newest messages; neither has it once the tab ends at the newest, nor in
  another account's tab.
* Filled anew, the tab has no lines of reactions at its top, of messages no
  longer in it, as their counts change; and a link to a message no longer in
  it fills it anew from that message.

Open it again as at first, then type a message into it and send it; and once
more, sending it while later messages are being fetched, as the wheel is
turned down at the end.

* The tab is filled anew with the newest messages, and the one sent comes
  after them, either way.

Since: the tab was filled with every message from the first unread to the
newest, which Pidgin took longer to write the more it held, and then trimmed,
by the line, from the top: a fill of 2938 channel posts took fifteen minutes,
and the first unread was trimmed away.

In the test group, with "scrollback_lines" set to 100, so that it stops
short: send a message, react to it, edit it, and delete it for everyone. Close
the tab and open it again; scroll up to the group's first message, then down
to the end.

* The deleted message comes back at the end, struck out, with the lines of
  its reaction, its edit and its deletion, as the log has them.

Since: scrolling down, the log was read only from the earliest message
fetched, so what it held between the tab's end and that message, a message
deleted since and the notices, was left out; with none fetched, as when the
only later message was deleted, all of it.

### H6. Telegram links

With Pidgin running, hand it a link to a post of a channel, joined or not,
with `tdlib-purple-tg-link`, as README.md shows; then one to a message of an open chat that
its tab still shows, and one that it no longer does.

* The chat's conversation comes up, its tab chosen in its window even while another was, at
  the post, filled from it.
* The tab still showing the message is scrolled to it; the other one is filled
  anew from the message.
* A link to something else, such as `tg://settings`, or to a channel that does
  not exist, gets a dialog saying it cannot be followed.
* With Pidgin not running, `tdlib-purple-tg-link` says so, as a desktop
  notification or with `xmessage`.
* Made the handler of `tg:` links (`xdg-mime default
  tdlib-purple-tg-link.desktop x-scheme-handler/tg`), a "View in Telegram"
  link on a channel's page in Firefox opens the post in Pidgin.
* A link to a post further back than Pidgin's "scrollback_lines" preference
  holds gets a dialog saying so; a tab opened for it shows the latest messages,
  from the first unread, and an open one is left as it was.
* Two links followed one right after the other, the first to a chat whose tab
  is just being opened, end up at the second.
* So do two to an open tab, the first to a message it does not show, which
  fills it anew, the second to one it shows: it ends at the second, not
  scrolled back to the first once filled.

## Files and pictures

### F1. Pasting

Copy a picture in an image viewer, and a few files in a file manager; paste each into a message,
add text after the placeholder, and send.

* The input field shows thumbnails; the message arrives with the picture as a photo, the files as
  files, the text as their caption.

### F2. Dropping

Drop a file from a file manager onto the input field, and another onto the conversation's text.
Drag a picture from a web browser, and a link to a page that is not a picture.

* Each file and the picture get their placeholders and thumbnails, and arrive when the message is
  sent; the link to the page stays text.
* Log: `Fetching <url>, dropped` for what is dragged from the browser, and
  `Dropped <url>, not a picture` for the page.

### F3. A pasted thing's menu

Paste a picture, right-click its thumbnail in the input field and pick "Send as a file"; paste
another, and remove it from the same menu.

* The first arrives as a file rather than a photo; the one removed is not sent.

### F4. Sending and receiving by file transfer

Send a large file with "Send File...", and have someone send you one; cancel another while it is
being received.

* The transfer dialog's progress advances and the file arrives whole; the one cancelled stops.
* The upload is "Completed" only once its message shows as sent, not at once when the bar is full.
* Log: `Started uploading`, `Finishing uploading`, then `send succeeded` for its message;
  `Cancelling download` for the one cancelled.

Send a picture and a video with "Send File...", the account's "Send a file as a picture, video or
voice message when it is one" off, so that they go as files; paste another picture, and send it by
its file name, `[name.png#N]`.

* In the phone app, each shows its thumbnail by the file's name, not a bare file icon; a picture
  sent as `[Image#N]` is still a photo.
* Log: `Thumbnail for sending` with a `.jpg` for each; `not made` for a file of a type the desktop
  has no thumbnailer for, sent then without one.

Open a document from its link in a conversation, then choose the account's "Open the folder of
downloaded files" from Pidgin's Accounts menu.

* The desktop's file manager, or whatever is set to open folders, opens the account's folder
  (`~/.purple/tdlib/+<phone>`); the document is in its `documents` folder.

### F5. Stickers and custom emoji

Have someone send an animated sticker, a video sticker and a message with custom emoji: the
plugin cannot send stickers.

* They are shown animated and transparent around the picture, not on a white square.
* An animated sticker sent from the phone of this account is animated here too, not left as its
  still thumbnail.
* Clicked, an animation stops on the frame shown; clicked again, it goes on. Its menu (right
  button) has "Pause animation", or "Play animation" once paused, which do the same. A drag of it
  still drags its file, and pauses nothing; a custom emoji of a reaction, clicked, still reacts.

### F6. Videos

Receive a video with a cover, and one without.

* The cover, where there is one, is shown rather than the first frame; the links list the
  video's other sizes, the original marked.

### F7. Rich messages

Find a channel's post laid out in blocks, as a shop's with a heading, a price and pictures (TDLib
calls it `messageRichMessage`), such as those of СУВЕНІРНА КЕРАМІКА.

* Its headings are bold and bigger, its paragraphs, lists and tables each on lines of their own,
  links clickable; its pictures are shown in it, a collage's side by side, about 20 lines of the
  tab's text tall, or the biggest there is, with their captions.
* With the network slow or cut (unplug it, or stop TDLib's traffic, as the message comes), the
  message shows the picture's stand-in; once the picture is here, the message is written again
  with it, not said to be edited, and logged once, with it.
* A picture clicked opens it; a placeholder, of a video or a picture past the account's limit on
  what is fetched unasked, downloads its file, "Downloading …" said in the tab, and opens it.
* Quoted in a reply, its first line of text stands for it.

Since: such a post was shown as TDLib's description of it, cut short.

### F8. Pictures as they come

With the network slowed (a slow proxy, or pulled out for a moment), open a channel whose recent
posts have photos, stickers, animated ones too, and videos with covers, not fetched on this
computer before; then have the test group sent a photo, and the same animated sticker twice. Pick
"Keep pictures in the log" in the channel's menu and the group's first, for the log to keep the
pictures (L1 checks them left out).

* Each message shows at once, in order with those around it, each picture as a stand-in of its
  size: blurred, as the phone shows it while loading, or a grey box; a sticker's clear.
* As each picture comes, it takes its stand-in's place; what is below it does not move.
* The log has each message once, with its picture's file beside it, also for one whose picture came
  after the tab was closed (then as its stand-in), or did not come before Pidgin quit. Pidgin's log
  viewer shows no pictures, even copied ones: look in the log's folder, or fill a tab from the log.
* A photo past the account's limit on what is fetched unasked stays as its stand-in, with no
  dialog or notice; its size links below fetch it.
* Both messages of the animated sticker sent twice show its animation, the second at once.

Since: a message waited for its pictures, holding back those after it, and a picture later still
came at the tab's end as a line of its own.

### F9. Pictures not downloaded

Open a channel not joined, with photos not fetched before.

* Its pictures stay as blurred stand-ins, each with its size links or a link to fetch it, and the
  debug log has no `Fetching picture` for them.
* Its menu (the tab's title, or Conversation > More) has "Download media automatically" unticked; ticked,
  the pictures on screen are fetched and written over their stand-ins, and the others as the tab
  is scrolled to them.
* With the account's "Download media automatically" unticked, a contact's photos stay as
  stand-ins too, until the contact's menu turns it on.

Since: every picture within the limit was downloaded, whoever sent it.

### F10. Files not what they are said to be

From the phone, in the test group, send as files (documents, not photos): a PNG renamed
`report.pdf`, a shell script renamed `invoice.pdf`, and a real PDF. Telegram's apps take the type
from the name, so all three are said to be PDFs. (A name unlike the type said, such as a `.exe`
said to be a PDF, cannot be sent so from Telegram's apps; the automated tests cover it.)

* Clicking `report.pdf` opens nothing; the tab says, in grey with no timestamp, and not in the
  log, "Not opening report.pdf [application/pdf]: seems to be image/png. Click its link again to
  open it anyway.", with the type said only once, and its link is followed by the same note.
  Clicked again, it opens.
* Clicking `invoice.pdf` never opens it; the tab says where it is, and its link gives way to "not
  linked; it is at …".
* The real PDF opens at once. Copying it, or dragging it out, works for all three.
* `getextattr user xdg.publisher <path>` (FreeBSD) or `getfattr -n user.xdg.publisher <path>`
  (Linux) on any of them says `tdlib-purple`; `xdg.origin.url` is the sender's `https://t.me/`
  link if they have a public username, and missing otherwise.
* With the files directory on a file system without extended attributes, opening a file says once
  in the tab that it could not be marked, and opens it.

Since: a file opened from its link went to the desktop's program for its name, whatever it was.

### F11. A contact's pictures

Open "Get Info" of a contact who has a picture, and has changed it at least once.

* The window shows their picture, small, as their buddy's icon; under it, "Full size" and its
  size, one link with the picture, as a video's cover and its link are in a conversation; then
  "Earlier pictures", a link for each, with its date and time and size.
* Clicking "Full size" opens the picture as large as the phone app does; each earlier one opens
  too. Opened again, it opens at once, not downloaded again. Clicking the picture itself does
  nothing yet: Pidgin 2.14 opens a link from its text only.
* Right-clicking any of these links offers "Copy the file", which copies the picture.
* A contact without a picture shows neither; one who hides earlier ones from us shows only the
  current.
* Someone who is not a buddy, such as a stranger who wrote first, shows their picture too, as
  the phone app does; it was not downloaded before.

Since: the window showed no picture at all.

### F12. A conversation's media, files and links

In the buddy list, right-click a contact, then the test group, and choose "Media, files and
links…"; then "Get Info" of the contact.

* A window opens, titled with the conversation's name, its picture the window's icon, with tabs:
  "Information", "Photos and videos", "Files", "Links", "Music", "Voice messages", "GIFs". Each
  but the first soon shows how many there are, as "Files (5)".
* "Information" of the contact is what F11 describes; of the group, its name, its members, its
  public link and description, if it has them.
* Choosing a tab says "Asking Telegram…", then lists the newest 100 of its kind, newest first,
  each with its date and sender; with more, it ends saying how many there are.
* A file's or a picture's link opens it as in the conversation, F10's checks and all; a link in
  "Links" opens in the browser.
* In "Photos and videos", "Voice messages" and "GIFs", each photo, video, video note and GIF has
  its picture over its line, no taller than six lines of text, never stretched. One already
  fetched for the conversation shows at once, even in a size smaller than that. The others show
  blurred or grey, and come a moment later where the conversation would fetch them unasked;
  where it would not, as with a stranger's or with automatic downloads off, they stay so.
  Clicking a picture opens it as its link does. A photo's line names its sizes, each a link with
  its picture's and its file's sizes, as "320×240, 16.8 KiB", as under it in the conversation;
  one in a single size has that in its link. A video's link has them as before, its other sizes
  following.
* In "Files", a document already downloaded, and still where it was saved, has a picture too: the
  thumbnail that came with it, or else the one the file manager keeps or the desktop's
  thumbnailers make, as for a PDF; none if no thumbnail is found. One not
  downloaded has none, and choosing the tab does not download it. Delete a downloaded file and
  choose the tab again in a new window: it has none.
* Disable the account while a tab's pictures are still coming: the tab says the account is not
  connected, and chosen again once it is, it is filled anew.
* With the window open, disable the account (Accounts, uncheck it) and choose a tab not chosen
  yet: it says the account is not connected. Enable the account, choose another tab and then that
  one again: it is asked for and filled.
* "Get Info" of the contact opens only this window: Pidgin's own, "Information: Retrieving...",
  does not stay open beside it. With the window open, it brings it up rather than opening another.
  Closing the window, and then choosing a tab's link in Pidgin's other windows, works as before.
* With the window open on the Information tab, showing the contact's picture, quit Pidgin from
  the buddy list's menu: it quits without crashing, and no core file is left.

Since: none of this was there; only the phone app had it.

### F13. A location's map

From the phone, share a location in the test group, then a place (a venue, as "Send selected
location" with a place picked), then a live location for a quarter of an hour, stopping it after a
minute or two. The group's conversations are logged, in HTML, for the way to be there after a restart.

* Each comes with a map of the place, a red pin at its middle, above its coordinates, as tall as a
  picture is shown in the tab, and again, pin and all, as the tab is filled after a restart: a grey stand-in at first, Telegram's map written over it as it comes. The place's map is
  closer than the location's.
* The coordinates still open the desktop's map, through the `file://geo:` link; the map itself is
  only a picture.
* Walk with the phone while the live location is shared: a notice says it moved, with the new
  coordinates, at most once a minute, and the message is written over in place with them and a
  new map, not logged again. Left lying, the phone brings no more notices, nor points
  in the log, but for one, a minute after the last, if it moved on within that minute. Stopping it says so in a notice, with its last coordinates, whenever
  it comes. A tab where the message has been trimmed away gets the notices only. Built with libsoup
  (the configure output does not say "will not be charted"), each notice ends with "(route)", which opens the web browser on the way so far, a line on a map ending in a dot,
  which moves on as the location does, the map fitted to it until it is moved by hand. After
  Pidgin is restarted, "(route)" still opens it, the way before the restart read from the log. The tab,
  filled from the log, has the notices without the points.
  Log: `Serving routes on 127.0.0.1:<port>`, and `<n> logged points of live location <id>` as
  it is read. The log's notices of moves have `<!--tdlib-route <id> lat,lon,time ...-->` in
  them, with every point since the notice before, the tab showing none of it. Share another live
  location, and quit Pidgin within the minute after a notice of it, moved since: the log ends
  with a line "Live location: ..." with the points since, before Pidgin's own that the chat was
  left, if any.
  With a GPX program as the desktop's handler of `application/gpx+xml` (`xdg-mime default
  gpsprune.desktop application/gpx+xml`), "in GpsPrune" follows "route", opening the way so far
  in it, from `live-locations/<chat>-<message>.gpx` in the account's folder, written as it is
  clicked; with a web browser as the handler, as GIO may fall back on for XML, nothing follows. Built
  without libsoup, the notices have the coordinates alone, with no "(route)".
* With "Download media automatically" off for the group, in its menu, another location comes with
  no map, and no `Asking for a map` in the log.
* Log: `Asking for a map for message <id>` for each.

Since: locations came as their coordinates only.

### F14. What becomes of a file clicked

In the test group, click the link to a video not downloaded yet, of some megabytes; then again once
it has been opened; then the links to two such videos, one right after the other.

* In grey, right after the link, not at the end of the tab, a character turning after it:
  "Downloading…", then "Launching the viewer…"; then "Handed to the viewer", which goes after three
  seconds, leaving the message as it was. Downloaded already, it starts with "Launching the viewer…".
* Two at once are each told of after their own link.
* The tab stays where it was scrolled to, at its end if it was there. No line "Downloading …" comes
  at the end of the tab, and the log has none of this.
* Edited from the phone while its video downloads, a caption has only its own words marked as
  changed.

Send a video from this computer, move it elsewhere, and click its link.

* It is downloaded, then opened, as one never downloaded here. No window of the desktop's comes up
  saying that there is no such file.

Since: the plugin took TDLib's word for the file being where it had been.
* In "Get Info", the same after the links to a contact's pictures, and to files and videos. Closing
  the tab, or that window, meanwhile does no harm.
* With the network cut while it downloads, it goes, and the tab says why the file could not be
  opened, once Telegram tells.

Since: a download was told of at the end of the tab only, and nothing said that the viewer was
starting.

## Groups

### G1. A group's news

Add someone to the test group, have them leave, pin a message.

* Each is told in words: "X added Y", "X left", "X pinned a message".

### G2. A member who is not a contact

In the test group, open a private conversation with a member who is not in the buddy list, from
the menu of their name in the member list, and send them a message (or have them write first).

* The conversation's tab shows their name; it goes by `id<their id>`, as the debug log shows.
* They are in the buddy list, in "Telegram: not in contacts", until Pidgin quits; `blist.xml`
  does not keep them.
* Their messages are marked read as they are seen, as a contact's are.
* Removing them from "Telegram: not in contacts" takes them out of the list and deletes the chat
  for us: its messages, on the phone too, and its files and log here. The chat stays on Telegram
  for them, and the next start does not bring them back.

With another member who is not a contact, written to in the same way:

* "Add Buddy..." from the menu of their name adds them as a contact, under their name, and the
  same tab stays open.

### G3. Chats known from the log

Open a public channel not joined, from a link to it, and quit Pidgin; start it again.

* The channel is under "Telegram: not joined" again, as is any group left or channel unsubscribed
  whose conversation was logged, and any person written with who is not a contact, under
  "Telegram: not in contacts".
* Opened, the channel's tab fills with its messages, as from the link, and nothing is sent to it.
* Dragged into a group of yours, the channel is joined (subscribed to, in the phone app too),
  without a tab opened for it, and stays in that group, also after a restart. No "Unexpected
  response" comes up. One that cannot be joined, as a channel that removed us, says why, and goes
  back under "Telegram: not joined" at once.
* Left open while the channel posts, its new posts show in the tab; scrolled far back, the post
  waits for the tab's end. Closed, nothing more of it comes.
* A channel never opened before gets a log as its tab is filled (a new directory under
  `~/.purple/logs/telegram/`), holding the posts the tab shows, so that it is listed again after
  the next start. Opened again, the tab filled anew, its log gets none of them a second time.
* With a channel whose newest post is a big photo, on a slow line, closing and opening its tab
  again before the photo is in: the photo is in the log once.
* For a group of ours with another member, "Delete group" asks "For everyone" or "For me only";
  the latter leaves it, and the other member still has it. (Make one for this, with the other
  test account.)
* "Delete group" from its menu, the dialog saying what goes: its tab closes and its entry goes,
  with no error; its directory under `~/.purple/logs/telegram/` is gone, and after the next start
  it is not in the buddy list.
* Likewise "Remove" on a buddy written with, under "Telegram: not in contacts": their log's
  directory is gone, and after the next start they are not back.

### G4. Buddies saved by an earlier version

0.9.5 and earlier saved anyone written with as a buddy, in an ordinary group of the buddy list.
With such buddies in `blist.xml` (a profile used with those versions has them), start Pidgin.

* Once the account is connected, each who is not a contact is under "Telegram: not in contacts",
  a "Moving id<their id>, not a contact" line in the debug log for each. Contacts stay where they
  were, as do deleted accounts, under their group of their own.
* A buddy merged by hand into one contact with another buddy stays in that contact.
* `blist.xml` keeps none of those moved once Pidgin quits; after the next start, those whose chat
  is still in the chat list are under "Telegram: not in contacts" again.

### G5. Sounds as muted on the phone

With a channel muted in the phone app and the test group not, open both tabs, and have a message
come into each while another tab is in front.

* The test group's tab is coloured as one naming the user, the tray icon blinks for it, and Pidgin
  plays its sound; the channel's tab is only marked unread, with no sound and no blinking.
* Conversation > Options > Enable Sounds is off in the channel's tab, on in the group's.

Unmute the channel on the phone, and wait for its next message; then turn its sounds off with the
switch in Pidgin, and unmute and mute it on the phone again.

* Once unmuted, its sounds are on, and the tray blinks for it.
* Turned off in Pidgin, they stay off whatever the phone says; the menu of its tab and of its
  buddy list entry has "Sounds" unticked, and "Sounds as on the phone", which follows the phone again.

Mute the test group on the phone, with its notifications of mentions left on, as they are by
default, and check that Enable Sounds is off in its tab. From the phone app of another member,
mention the user there, then reply there to one of the user's messages, another tab in front.

* Each sounds as a message naming the user does, the tab is coloured so, and the tray blinks,
  although the group's sounds are off; other messages there stay silent.

### G6. Inviting

In the test group, choose Conversation > Invite..., and type in turn: the phone number of someone
not yet known to the account; part of a contact's name that several contacts share; the name of
someone who is in the group already; and a @username.

* The one by phone number is added, or, if their privacy settings let only their contacts add
  them, the tab says so and suggests the invite link.
* For the shared name, a list titled "Add to <group>" offers those contacts, with their @username
  or number under each; those ticked, or the one double-clicked, are added.
* The member already in the group is not offered; with nobody else, the tab says that they are
  in the group already. Typed text matching no one, it says that no one was found, and what
  Telegram finds people by.

Type a contact's name in another case, or part of it, that only they go by.

* The list asks "No contact is saved as "<typed>" exactly: add this one?", with the one contact in
  it; nobody is added until it is picked. Their exact name, number or @username adds them at once.
* It asks the same of someone who is not a contact, typed by the very name they go by, or by their
  username without its @. Take one the account knows, as from a private chat with them, whose name
  nobody else has: a stranger is not found by name.

### G7. Invitations

From another account, send the user an invitation link to the test group (in the phone app,
the group's "Invite via link"), and one to a public group or channel.

* After each message, a notice: "<name> invites you to join <group> (<description>, N
  members). Accept", or "You are a member already." for the test group.
* A click on the public group's name opens its tab without joining it (under "Telegram: not
  joined"); "Accept" joins it, and its tab opens.
* Opening `tg://join?invite=<hash>` from a web browser shows the group, or asks "Join <group>?",
  Cancel being the default.

From the other account, send links inviting elsewhere: `https://t.me/addlist/<slug>`,
`tg://resolve?domain=<public group>&videochat` and `https://t.me/somechannel`.

* After the first two, a notice: "<name> sent you an invitation to a chat folder" (or "to a video
  chat"), "click to review it in the browser"; the invitation's words are a link, to `https://t.me/`
  for the `tg:` one as well, which the web browser opens. Nothing follows the channel's link.

Then send a message after them, close the tab, and open it again from the buddy list.

* Each notice is under its own message again, with that message's date and time, after its
  reactions, if any; not at the end of the tab, under the newest message. None is in the log.
* Reacting to one of those messages puts the reactions between it and its notice.

Since: an invitation in a message from the history was told of at the end of the tab, as if it came
with the newest message.

### G8. Muting a member

Unmute the test group on the phone, if G5 left it muted, and check that Enable Sounds is on in its
tab. Then right-click a member in the list of members, and have messages come with another tab in
front.

* The menu ends with "Mute", whose items are "Mute <name>" (a contact only), "Mute <name> in this
  group", "Mute mentions by <name>" (a contact only) and "Mute mentions by <name> in this group",
  each ticked as it is set.
* Selected with the keyboard and opened by Shift+F10 or the menu key, the member's menu has "Mute"
  too.
* Muted in this group, the member's messages make no sound and the tray does not blink for them;
  other members' still sound. Listen: `PlayingSoundEvent` still comes on D-Bus, before the sound
  is called off.
* Muted everywhere ("Mute <name>") while their IM is closed, the IM opens with Conversation >
  Options > Enable Sounds off, and their messages there make no sound.
* With mentions muted, their mention of the user is a plain message; `/mute` alone lists both.
* `/unmute <name> here`, then `/unmute mentions <name> here`, put both back, in any case and
  spacing of the name; `/unmute <name>` puts back the mute everywhere, and `/mute` alone then says
  nobody is muted. The commands' answers are grey, with no time before them (not one of 1969 or
  1970).

## The log

### L1. Pictures left out of the log

With "Keep pictures in the log" off in the account's settings, as it is unless changed, and the
group's menu having it unticked (else untick it there, as an earlier run or F8 left it), receive a photo in the test group; then tick "Keep
pictures in the log" in the group's menu, and receive another.

* Both show in the tab as ever.
* The log's folder has no picture file of the first, and the log has `<!--tdlib-img N file:///…-->`
  where it was, naming the file in TDLib's cache; the second has its file beside the log, as before.
* The group's menu now has it ticked.
* A picture pasted into the group's tab while it leaves pictures out has its file beside the log
  all the same: the file it was pasted from may be changed or deleted later.

Edit the first photo's caption, from its menu, then click "edited" after it.

* The window of its versions shows the photo above each caption, read from TDLib's cache, not
  "tdlib-img N" in its place.

Since: a picture left out of the log was shown in that window as the text of its comment.

## Polls

### P1. Making a poll

Open the test group's tab menu (right button on its title), or its buddy list entry's.

* It has "New poll…", which opens a window titled "New poll in Перевірка зв'язку", the question
  field focused, two empty answers under it. A contact's menu has no such item; a bot's and Saved
  Messages' do.
* Enter in the question goes to the first answer, Enter in an answer to the next, and in the last
  adds another. "Remove" takes its answer away, but not the last one left; "Add an answer" is
  greyed out at Telegram's limit.
* "Quiz" shows a check box before each answer and the explanation field; "Poll" hides them.
  "Voters may add answers" is greyed out, and unticked, while voting is anonymous or it is a quiz.
  "After" and "At" make their fields usable, "When stopped" neither.
* "Send" with the question empty, a single answer, the same answer twice, a quiz with no correct
  answer, or "At" a time past or not as 2026-12-31 18:00 keeps the window open, the reason under
  it in red.

Send a regular poll, then a quiz with an explanation and "After" 1 hour.

* The window closes, and each poll is in the group, on the phone as made: anonymous or not, its
  answers, several choosable or not, the quiz's correct answer and explanation, and its closing
  time.
* Refused by Telegram, "Failed to send message: ..." is said in the tab.

### P2. Voting in a poll

Have the other account post, in the test group, a regular poll of one answer, one of several
answers with "Voters may add answers", and a quiz; and post a poll of your own, with "New poll…"
in the group's menu.

* Each shows its question in bold and its description, then a line per answer with a radio button
  (one answer) or a check box (several), greyed out where it cannot be voted in, and under them
  how many voted, and "anonymous" where it is.
* A radio button clicked votes: the counts appear as bars, "N · P%", the answer stays chosen, and
  "Retract vote" takes the vote back. The phone shows the same. No line under the polls tells of
  our own vote, given or taken back.
* The poll of several answers is voted by ticking two, then "Vote", greyed out while nothing is
  ticked. Voted, the button says "Change vote", greyed out until the boxes differ from the vote,
  and "Retract vote" once all are unticked; clicked, the vote is what the boxes show. An answer of
  several words typed in its field goes into it whole, none of it into the input field below; one and "Add an answer" appears in it, and leaves the field, with a ✕ that
  removes it again; one Telegram refuses (as one already there) stays in the field; a line
  says who added the answer, and one who removed it, each with the poll's time as a link to it.
* The quiz, answered, marks its correct answer with ✓, and shows the explanation under it.
* Your own poll, sent from "New poll…", is greyed out while it is being sent, and can be voted in
  as soon as Telegram has it, with no line of your name alone under it, and after Pidgin is
  restarted, too. One that fails to be sent (as with the network off) stays greyed out. It has "Stop poll", after which it says "Closed",
  and nothing can be chosen; it is not said to be edited.
* Votes from the phone change the counts in place, nothing written again in the tab, and a tab at
  its end stays there as a poll is drawn again. A line, with no time and not in the log, says who
  voted for what, or took the vote back, or changed it, in a poll that is not anonymous; in an
  anonymous one, how the counts changed; and when a poll is closed. Votes from the phone while another tab is shown,
  or Pidgin is idle, show once the group's tab is shown again.
* With boxes ticked in the poll of several answers but not yet voted, and an answer half typed in
  its field, a vote from the phone changes the counts, and leaves the boxes and the field as they
  were.
* A vote Telegram refuses, as in the quiz voted in from the phone first, says why in the tab, and
  the poll shows the vote Telegram has; the answer can be clicked again.
* With the account disabled in Pidgin's Accounts window, a click on an answer opens a window saying
  that the account is not connected, and the button of the vote given before, or none, is chosen
  again; the log has "Poll N not changed: not connected". Voted from the phone meanwhile, and the
  account enabled again, the poll in the tab, open all along, shows that vote and the counts, and can
  be voted in, the counts changing with each vote. The same for a poll in a private chat, as one
  forwarded to Saved Messages, whose tab, unlike a group's, is not filled again; deleted from the
  phone after that, it is greyed out.
* The log viewer has each poll as text: the question, its answers as they stood, ● before the one
  chosen.
* A poll of yours deleted for everyone, "Wipe it from the log too" unticked, is struck out, its
  answers under it greyed out, none to be chosen. Another, deleted with that ticked, says
  "(deleted)", and has no answers under it. A vote for a copy of it forwarded elsewhere, as to
  Saved Messages, changes neither, and no line tells of it.

Since: a vote given while the account was disabled was dropped, its answer staying chosen, and the
polls in a private chat's tab no longer changed once it was enabled again.
