# Classic controls

The Classic window looks and works like Microsoft V-Chat 2.0's. Start the client with `--renderer classic`, or press **F2** to change between it and the modern window at any time. The menu and keyboard reference is Microsoft V-Chat 2.0.0.220, resource 128 in both the menu and accelerator tables. OpenVChat uses the original seven menu headings. Its dialogs use the features of the current client.

Classic uses the toolbar, gestures and message buttons from your own Microsoft V-Chat 2.0.0.220. In **File → V-Chat files** select the installation or use Asset Setup to import it. Classic looks for `vchat20.exe` in the selected folder, the configured binaries folder and the import’s `Binaries` subfolder. It checks the file against the supported release and reads the images as data. You do not need to start the original program or move its files. Other releases, missing files and high contrast use OpenVChat’s own icons.

Hold **Alt** and press the first letter of **File**, **Edit**, **View**, **Room**, **Avatar**, **Member** or **Help**. Release Alt, then press the underlined letter in the menu. For example, **Alt+V**, **G** returns you to the entry point. **Alt+V**, **V** toggles Overview. A stationary mouse over another heading leaves your keyboard choice in place. Move the mouse to browse other headings.

The Ctrl shortcuts below are on the Ctrl key on a Mac, too. Only Cut, Copy, Paste and Select All are on Cmd there.

You can also use the arrow keys to navigate, Enter to activate a command and Escape to close the menu. A focused Classic dialog keeps movement keys and chat shortcuts out of the world. Escape dismisses the focused dialog or cancels a pending key assignment.

## Find out what a button does

Click the **arrow and question mark** on the main toolbar, press **Shift+F1**, or choose **Help → What's This?** with **Alt+H**, **W**. Then click a control or use the Left and Right arrows. The help window explains the outlined control, including buttons that are currently unavailable. You can also point to the conversation, member list, portrait, message box or world.

While this window is open, picking a control only shows help. You can look up **Whisper** without sending the draft, inspect **Disconnect** while staying in the room, or check a gesture without performing it. Choose another control to continue exploring. Click **Close**, right-click or press **Escape** to leave help. **Enter** then returns to typing. **F1** still opens general Help Topics.

In **View → Options**, the high-contrast theme uses light tiles for available buttons and dark tiles for unavailable ones. Gold marks a pressed or toggled button. The plug and socket connect you to a server. The crossed plug disconnects you.

## Explore and join rooms

| Action | Shortcut or menu |
| --- | --- |
| Return to the world's entry position and heading | Ctrl+G |
| Switch between your avatar's view and Overview | Ctrl+O or the camera binding (Tab by default) |
| Move toward a member who shares a position | Ctrl+F and choose their name |
| Connect when offline, or enter a room on the current server | Ctrl+R |
| Revisit a location | Room → Back or Forward, or the two toolbar arrows |
| Check the world folder, entry coordinates, links, server and membership count | Room → Room Properties |
| Choose an installed world | Room → Room List (local) when offline, or Room → Open Local World while connected |
| Find a previously visited channel on this server | Room → Room List (visited) |

When connected, **Ctrl+R** opens **Enter or Create Room** with an empty room name. Type a channel such as `#V-ChatLobby`, press Up or Down to cycle through past visits, or click the arrow to choose from the list. If the room has a password, press Tab until you are in its field. Press Enter or click **OK** to join. **Cancel** and Escape keep you in the current room. Remove spaces and commas before joining.

Press **Alt+R**, release Alt, then press **E** to enter a room, **B** for Back, **F** for Forward, **P** for Room Properties, **L** for Room List, **C** to connect or **D** to disconnect. These keys follow the original Room menu and work when the matching command is available.

The IRC server decides whether a new room can be created. The list covers visits during this session. OpenVChat keeps up to 32 destinations and resets navigation when switching servers or changing between online and local browsing. An online room change follows the server's channel confirmation. A local world change affects the scene only.

## Read the server notice

While connected, choose **View → Message of the Day** or press **Alt+V**, release Alt, then **M**. The window shows the notice received from your IRC server. Scroll inside it to read longer messages. **Refresh** asks the same server for an updated copy. **Close** or **Escape** returns to the room.

If the server reports that it has no notice, the window shows that reply. If it has yet to send anything, you can request a copy with **Refresh**. Switching rooms keeps the current notice. Disconnecting clears it. The viewer shows plain text, omits chat styling and flags unusually long notices when it reaches its display limit.

## Change your profile

Choose **Avatar → Change Profile** or press **Alt+A**, then **P**. Type a nickname and press **Enter**. While online, the new public name takes effect when the server confirms it. If another member already uses that name, check the transcript and try a different one. You stay in the room and keep your usual name for the next connection. To change the default name, open the same dialog while offline and choose **Save Nickname**.

To change your appearance, choose **Select Avatar** before editing your nickname, or open it directly with **Alt+A**, **A**.

The modern window has the same dialogs: **Avatar → Select Avatar**, **Install Custom Avatar** and **Change Nickname**, and **Network → Message of the Day**.

## Try an avatar before wearing it

Click your portrait or choose **Avatar → Select Avatar**. Your current avatar is highlighted if available. Expand **This World**, **Common** or **Custom Avatars** to see the public PNGs in that group. Only groups with matching images appear. The chooser lists a filename once, with the current world's copy ahead of the shared library.

Type part of a name and use **Up** and **Down** to browse matches, or click a name. The preview changes while your portrait stays as it was. Try the seven gesture buttons beside the picture or press **Ctrl+1** through **Ctrl+7** while the dialog has focus. Only you see these previews.

Choose **OK** or press **Enter** in the search box to wear the highlighted avatar. **Cancel** or **Escape** leaves your choice unchanged. If the file changes while you browse, check the updated preview and choose **OK** again. Missing or unreadable artwork cannot be applied. Close and reopen the dialog to refresh the list after adding files elsewhere.

Room members need the matching file to see that artwork. Selecting an avatar does not upload files or edit a server account.

## Use your own avatar

1. Export a **public PNG** from OpenVChat Studio. Give it a distinctive filename such as **Lagoon.png**. The name before the extension can have letters of any language, numbers, hyphens, underscores and internal spaces, up to 60 English letters or 30 Cyrillic ones. Default.png and Windows device names are reserved.
2. Drop the PNG onto the client's window. In Classic you can also choose **Avatar → Custom Avatar → Install from File** with **Alt+A**, **U**, **I**. Paste the full local path and press **Enter** or click **Preview**. A path copied with quotation marks works too.
3. Use **Previous** and **Next** to inspect the poses. Choose **Install and Use** to copy the displayed artwork and change your portrait. Escape cancels without installing. The avatar will be available under **Select Avatar** on your next visit.

Use the 128 × 2560 indexed PNG with twenty stacked poses, pure green transparency and no alpha channel. The client accepts non-interlaced 8-bit palette sheets up to 512 KiB. A single pose, a contact sheet and a Studio project file cannot be used in place of the export.

The client keeps local copies under **Custom Avatars** beside the active profile. On Windows the default folder is **%LOCALAPPDATA%\OpenVChat\Custom Avatars**. The source stays in place. If a name is in use, choose a different filename for the export. Artwork from worlds, shared files, the installed cache and HD packs takes priority over a local copy with the same name.

To update or remove an installed copy, choose **Avatar → Custom Avatar → Remove** with **Alt+A**, **U**, **R**. Select the name, verify the preview, then choose **Remove Copy**. This moves the installed PNG into a numbered folder under **Custom Avatars\Removed**. Removing the avatar you are wearing switches you to Default.png. You can reinstall from the backup or install a new export with the same name.

While connected, OpenVChat announces the **filename** to the room. To see the same custom art, other people need to install the matching PNG separately. The local command does not upload anything or contact an avatar server. The original Internet download, publisher and password-protection dialogs are outside the scope of this local library.

## Talk and gesture

Press Enter to start typing, in any language. The 🙂 button beside the message box, **Ctrl+.** and **Edit → Emoji** open a window with all emoji: type what you look for, in English, Russian or Ukrainian, and Enter takes the first one. In the public draft, press Enter to say the message, Ctrl+E to emote, or Ctrl+T to think aloud. For example, typing `about the garden` and pressing Ctrl+T sends an action reading “thinks about the garden” to the room. **Think is public.**

The buttons beside the message box follow Microsoft V-Chat's order from left to right. **Say** sends ordinary chat, **Think** sends a public thought, **Emote** sends an action and **Whisper** selects a recipient or sends your private draft. Think and Emote stay disabled while whispering. Press **Alt+A**, release Alt, then use **S**, **T**, **E** or **W** for these commands. **A** opens Select Avatar.

The roster lists everyone in nickname order, including you. Click a member or press Ctrl+W to begin a whisper. Type part of a nickname and use Up or Down to highlight a match. Enter chooses the highlighted recipient. Check the **To** label before pressing Enter or Ctrl+W to send. Select yourself or click **Say** to return to the separate room draft. The private draft clears if you change rooms or recipients.

**Member → Find Member** (Ctrl+F) uses the same search controls. Members without a shared position appear dimmed here and can still receive whispers. When you press Enter, the client turns toward the selected member's latest position and moves to about 1.5 world units away. It stops before any wall on the direct route and stays in place if you're already close. This is a single move. Press Ctrl+F again to move toward someone who has walked away.

Hover over a toolbar button to see its name and a hint in the status bar. The glasses button toggles **Show Spectators**. Here, spectators are people who haven't advertised V-Chat support. Hiding them changes only the roster. You still see their messages and the full room count. Select someone in the roster, then click the next button, **Member Profile**, to see shared details such as the avatar filename and whether a position is available. This is a local view of the current session. After **Alt+M**, press **S** for Show Spectators, **P** for Profile, **F** for Find Member or **I** for Ignore Members.

After clicking **Connect & Join**, you can keep using the window while the client connects. The Connect dialog closes once you are in. If you are not let in, it says why, and you can try again. To stop, use **Cancel** there, **Cancel Connect** on the toolbar or **Room → Cancel Connect** (Alt+R, then C). Once connected, use **Disconnect** instead.

What you type before you are in a room stays in the message box: Enter opens the dialog to get into one. Lines that begin with `/`, such as `/world Lobby`, work everywhere ([the list](../client/README.md#connecting)).

Use **Edit** for Copy and Paste, **View → Options** for settings, and **File → V-Chat files** to locate assets.

## Ignore a member

Select a name in the roster and click the crossed-out speech bubble or choose **Member → Ignore Members**. Ignored names move to the bottom with an empty speech bubble and an **(ignored)** label. They stay within reach even when spectators are hidden. To hear from someone again, select their name and click **Stop Ignoring**, or use **Alt+M**, then **I**. Modern shares the same setting in **Room & Portals → Members** under the selected name.

Ignore filters that person's new chat, whispers, notices, actions and gestures on this client. They stay out of the transcript, the narration and what agents attached to this client hear. Earlier messages remain. Unchecking Ignore resumes new messages without replaying filtered ones. The member can still move, and room events such as arrivals and departures remain visible.

This is a local preference for the current room visit. It follows nickname changes and ends when either person leaves. The server and other members can still receive messages. **You can still send a whisper to someone you ignore.** The private draft stays addressed to its recipient. Check the **To** label before sending.

| Ctrl+1 | Ctrl+2 | Ctrl+3 | Ctrl+4 | Ctrl+5 | Ctrl+6 | Ctrl+7 |
| --- | --- | --- | --- | --- | --- | --- |
| Wave | Smile | Flirt | Shrug | Sad | Angry | Silly |

Gestures animate the portrait offline. While joined they also send a gesture to the room. To use the menu, press **Alt+A**, **G**, then the underlined letter. For example, **S** sends Smile, **H** sends Shrug and **L** sends Silly. Click the portrait or choose **Avatar → Select Avatar** to pick a local public PNG.

## History and display

Drag the divider between the conversation and the 3D view to resize the transcript. Classic remembers the height in your profile. Double-click the divider to restore the default.

When the conversation fills the pane, use the mouse wheel, click a scrollbar arrow for one line, click above or below the thumb for a page, or drag the thumb. While you read older messages, new chat waits below. Scroll to the bottom to follow new messages again.

Click the transcript or press **F6** to focus it. Use **Up** and **Down** for one line, **Page Up** and **Page Down** for a page, and **Home** or **End** to jump to the oldest or newest messages. **F6** or **Enter** returns to your draft. **Escape** returns to the world. To read while typing, use **Ctrl+Page Up** or **Ctrl+Page Down** without leaving the message box.

**File → Save History** (Ctrl+S) asks where to save the current transcript on desktop. Further saves replace the contents of that file during this session. Choose **Save History As** to select a different file. **Edit → Copy History** puts the transcript on the clipboard. The transcript contains up to 300 recent entries, **including whispers**. **Edit → Clear History** clears this display. It does not erase saved files, clipboard contents, the accessibility log or the IRC event buffer.

Use the standard Ctrl+X, Ctrl+C, Ctrl+V, Ctrl+A and Ctrl+Z shortcuts in a text field. The Edit menu's Cut Message and Copy Message act on the whole current draft.

Press **Alt+V** and choose **T** for the main toolbar, **E** for the gesture toolbar or **B** for the status bar. To resize the transcript text for the session, press **Alt+V**, **F**, then **S**, **M** or **L** for small, medium or large. **Alt+V**, **O** opens Options for controls, accessibility, audio and renderer settings. **Alt+H**, **H** opens Help Topics, as does F1. **Alt+H**, **A** opens About.

## Verification

To check the optional artwork, run `python client/tests/test_classic_art.py path/to/test_classic_ui.exe "path/to/V-Chat"`. Supply the folder with your original 2.0.0.220 executable. This uses temporary copies and compares the rendered controls at 100% and 150% in both installation layouts, after a file mismatch and with high contrast.

The `test_classic_ui` target uses SDL's dummy video and audio drivers. Pass a capture path, asset root, world name and avatar filename to run it against real files. Set `OPENVCHAT_TEST_DIALOG_DIR` to a folder for extra dialog captures; `ctest` puts them into `build/client/pictures/classic`. Keyboard and mouse checks after the main screenshot leave it free of additional test messages.

Set `OPENVCHAT_TEST_HIGH_CONTRAST=1` for the high-contrast toolbar and focus checks. Set `OPENVCHAT_TEST_SCALE=1.5` for the larger interface. Run without arguments for the generated custom-avatar fixture.

With `miniircd` installed, run `python client/tests/test_classic_chat.py <path-to-test_classic_ui>` from the source root. This starts a loopback server and builds a temporary room. One peer walks while Find Member is open. A second, text-only user sorts first. The test checks the resulting camera position and heading, the position seen by the moving peer, and private delivery to the recipient chosen with Down and Enter. To run the chat and menu checks in the original Lobby instead, append the V-Chat folder and a PNG output path. The movement assertions use the temporary room's known coordinates.

The visited room list does not query the server for a complete directory. Classic omits the original's publishing, profile administration and host moderation commands. Server policy and the OpenVChat client's supported protocol determine which IRC operations are available.
