---
name: Blood Player
description: A compact music player in Blood's own near-black and red, set in Geist Mono
colors:
  ground: "#0a0a0a"
  white: "#ffffff"
  red: "#dc1f3a"
  red-lit: "#f23652"
  red-ink: "#f4475f"
  grey: "#a2a2a2"
  line: "#505050"
  rule: "#262626"
typography:
  display:
    fontFamily: "Geist Mono, monospace"
    fontSize: "22px"
    fontWeight: 400
    lineHeight: 1.3
  body:
    fontFamily: "Geist Mono, monospace"
    fontSize: "11px"
    fontWeight: 400
    lineHeight: 1.3
  stamp:
    fontFamily: "Geist Mono, monospace"
    fontSize: "11px"
    fontWeight: 700
    lineHeight: 1.3
rounded:
  none: "0px"
  stamp: "2px"
  handle: "4px"
spacing:
  button-gap: "2px"
  field-gap: "4px"
  inset: "6px"
  pad: "8px"
components:
  icon-button:
    backgroundColor: "{colors.ground}"
    textColor: "{colors.white}"
    rounded: "{rounded.stamp}"
    width: "28px"
    height: "20px"
  icon-button-idle:
    backgroundColor: "{colors.ground}"
    textColor: "{colors.grey}"
  icon-button-lit:
    backgroundColor: "{colors.ground}"
    textColor: "{colors.red}"
  word-action:
    backgroundColor: "{colors.ground}"
    textColor: "{colors.white}"
    typography: "{typography.body}"
    rounded: "{rounded.stamp}"
    padding: "2px 6px"
    height: "18px"
  word-action-quiet:
    backgroundColor: "{colors.ground}"
    textColor: "{colors.grey}"
  word-action-hover:
    backgroundColor: "{colors.red}"
    textColor: "{colors.white}"
  word-action-pressed:
    backgroundColor: "{colors.white}"
    textColor: "{colors.ground}"
  stamp:
    backgroundColor: "{colors.red}"
    textColor: "{colors.ground}"
    typography: "{typography.stamp}"
    rounded: "{rounded.stamp}"
    padding: "2px 6px"
    height: "18px"
  stamp-hover:
    backgroundColor: "{colors.red-lit}"
    textColor: "{colors.ground}"
  tab:
    backgroundColor: "{colors.ground}"
    textColor: "{colors.grey}"
    typography: "{typography.body}"
    rounded: "{rounded.none}"
    width: "40px"
    height: "22px"
  tab-open:
    backgroundColor: "{colors.ground}"
    textColor: "{colors.white}"
  list-row:
    backgroundColor: "{colors.ground}"
    textColor: "{colors.white}"
    typography: "{typography.body}"
    rounded: "{rounded.none}"
    padding: "0 8px"
    height: "18px"
  list-row-selected:
    backgroundColor: "{colors.red}"
    textColor: "{colors.white}"
  list-row-playing:
    textColor: "{colors.red-ink}"
  list-row-failed:
    textColor: "{colors.grey}"
  field:
    backgroundColor: "{colors.ground}"
    textColor: "{colors.white}"
    typography: "{typography.body}"
    rounded: "{rounded.none}"
    padding: "3px 6px"
    height: "22px"
---

# Design System: Blood Player

## Overview

**Creative North Star: "Blood's Own Player"**

Blood Player looks like it came from Blood itself: near-black, one red, Geist Mono, and red stamps for what matters. The panel stays put and a red light tells you what is on. Everything fits in a small window that sits in a corner while you do something else, so it has to be readable at a glance and quick to operate.

It borrows from [blood-lang.org](https://blood-lang.org), piece by piece: the underlined tabs with a red line under the open one, the red stamp with dark bold capitals, the thin timeline with a round red handle, and white on red for selection. Everything else is flat rectangles, hairlines and one monospaced typeface. Playback controls sit at the top in the same order as classic Winamp, the five lists share one area below, and the open list's own actions run along the bottom.

The interface explicitly rejects four looks: streaming apps with cover grids and rounded cards, skeuomorphic Winamp skins, gamer neon with glows and gradients, and horror styling that plays on the name.

**Key Characteristics:**

- Near-black, white, greys and one red, all from Blood's site
- Geist Mono, regular everywhere and bold only on stamps, in two sizes
- Flat fills; square corners except the 2px on stamps and keys and the round handles
- Dense: 18px list rows, 20px keys, 8px side padding
- Words for list actions, small pixel marks for playback
- Almost no motion apart from the visualizer and a long title

## Colors

Use only these eight colors, all taken from Blood's site. The constants live in `core/view.blood` and the browser mirrors them in `web/www/index.html`.

| Color | Value | Constant | Use |
| --- | --- | --- | --- |
| Ground | `#0a0a0a` | `GROUND` | Panel, fields, and text on stamps and focused actions |
| White | `#ffffff` | `WHITE` | Titles, available actions, the open tab, selected text and peak marks |
| Red | `#dc1f3a` | `RED` | Bars, handles, stamps, selection and the open tab's line |
| Lit red | `#f23652` | `RED_LIT` | A stamp under the pointer |
| Red ink | `#f4475f` | `RED_INK` | Red text: the word BLOOD, the playing track, the running clock and errors |
| Grey | `#a2a2a2` | `GREY` | Metadata, hints, quiet actions, idle controls and the paused or stopped clock |
| Line | `#505050` | `LINE` | Closed tabs' lines, field borders, empty bar tracks, the scroll bar and the resting visualizer |
| Rule | `#262626` | `RULE` | Dividers and the browser version's outline |

### Named Rules

**The Signal Rule.** Red marks playback, an active control, an error or the main action. The playing row also has a small triangle so it stays recognizable when selected.

**The Red Ink Rule.** Red fills shapes with `RED` and writes text with `RED_INK`. On the ground color `RED` reaches only 4.1:1, too little for 11px text, while `RED_INK` reaches 5.6:1 and grey 7.8:1.

**The White Acts Rule.** White marks primary content and available actions. Use grey for supporting text and quiet actions.

**The Selection Rule.** Use white on red for selection, as Blood's site does. The pair has 4.9:1 contrast. Never put grey or red text on red.

**The Name Rule.** The player is not Blood itself, so it doesn't show Blood's drop or wordmark. The name is plain text, with both words the same size.

## Typography

**Font:** Geist Mono, falling back to the system's monospaced font in the browser. It has Latin and Cyrillic itself, so titles in both come out at one size. The desktop versions look for an installed font when a title uses a script Geist Mono lacks, such as Greek or Japanese.

One font does everything. Hierarchy comes from color, position and capitals, never from extra sizes. Bold is for stamps only. Sizes are points in the desktop versions and CSS pixels in the browser.

### Hierarchy

- **Display** (400, 22px, 1.3): the clock. Nothing else is this large.
- **Body** (400, 11px, 1.3): everything else, including titles, lists, tabs, actions, fields and messages. Text that wraps is set on 16px lines.
- **Stamp** (700, 11px, 1.3): the main action.

### Named Rules

**The Cell Rule.** Every Geist Mono character is 0.6 of the font size wide (6.6px at 11px), in both weights. The layout counts characters instead of measuring text, so a font with another width breaks truncation, button widths and the password dots.

**The Capitals Rule.** Capitals mark words that are part of the panel: actions (FILE, CLEAR, FORGET), fixed labels (VOL), list headings (SERVERS) and row states (ERROR, UNSUPPORTED, LIST). Titles, hints, field names and messages use sentence case.

## Layout

The window stacks fixed bands around a flexible display and list. Drawing and hit-testing share the measurements in `core/geo.blood`.

| Band | Height | Holds |
| --- | --- | --- |
| Display | 18% of the window, 66px to 200px | Clock over the visualizer at left; title, artist and volume at right |
| Seek bar | 12px | Position, across the full width |
| Transport | 28px | Previous, play, pause, stop, next, a gap, order or shuffle, loop, then the track length at right |
| Tabs | 22px | Lists A to E, then the open list's total time or name at right |
| Filter | 24px | Only when browsing a server |
| List | The rest | 18px rows |
| Actions | 22px | What can be done with the open list |

- **Window:** opens at 320px by 320px and shrinks to 280px by 186px. Design at 320px first, then check the minimum.
- **Short windows** hide the display and seek bar when the sign-in form, the stream page or a full list row would be clipped. In still shorter ones the transport also folds away and the form gaps can shrink to 1px.
- **Clock and visualizer block:** 40% of the width, 112px to 640px.
- **Browser:** the player fills small pages. When the page is wider than 400px and taller than 420px, it is limited to 400px by 560px and centered with a 1px rule-colored outline.
- **Spacing:** 8px at the sides (`pad`), 6px inside words and fields (`inset`), 4px between form fields (`field-gap`), 2px between buttons (`button-gap`). Hairlines are 1px.
- **Long text:** cut to the available characters with an ellipsis (…). Messages wrap instead. Only the active track's title scrolls, in the display and in its row: it waits 2.5 seconds, moves 40px a second until its end shows, rests 1.5 seconds and starts over. It stands still while paused.
- **Right edge:** durations, totals, years and FORGET align right, so numbers form a column.

## Elevation & Depth

Everything sits on the ground color. Space separates the bands, with a hairline only above the bottom row. Selection fills a row, while focus frames a text field or inverts a word action.

**The Same Plane Rule.** New screens replace the list area, as the server list, sign-in form and album list do. No dialogs, popovers or toasts over the panel. Notices take the place of the title and artist for 5 seconds.

## Shapes

- **Corners:** square (0px), except 2px on stamps, word actions and keys.
- **Borders** are 1px. Fields have a line-colored one, keys none. Use grey on hover, red for the field in use and for drop targets.
- **Marks:** playback icons fit a grid up to 11px wide and 8px high and are built from whole-pixel rectangles, with stepped diagonals. No icon font, outlines or smooth curves.
- **Bars:** seek and volume tracks are 2px high with a round 8px handle. Visualizer bars are 3px wide with a 1px gap.
- **Tab lines:** the line under the open tab is 2px and red, the others' are 1px and grey.
- **App icon:** the visualizer's bars, four of them in red on the ground color. `web/www/icon.svg` is the original and `tools/icon.py` draws it for Windows.

## Components

State changes are immediate. Keyboard focus frames text fields in red and inverts word actions. The list, tabs, playback keys, bars and visualizer show no focus frame, because each has its own shortcut keys.

### Name

BLOOD in red ink and PLAYER in white, both in body text. It takes the title's place while nothing is loaded and gives way to the first track.

### Icon buttons

Bare marks control playback and play order.

- Each key measures 28px by 20px and shows only its mark.
- Playback marks are white when a track is loaded and grey when nothing is loaded. Play is red, except while paused, when it turns white and Pause turns red.
- **Order or shuffle:** one button that shows the current mode. Two parallel arrows in white mean in order; two crossing arrows in red mean shuffle. The mark changes along with the color, so color is never the only sign.
- **Loop:** three marks. An arrow against a wall in white means the music ends with the list, two arrows chasing each other in red mean the list repeats, and the same with a 1 inside means one track repeats.
- Hover shows a grey frame.
- **Connected clients:** all of these, the tabs and their numbers turn line-colored and no longer react. The seek bar loses its handle.
- Every button has a spoken name, such as "Previous".

### Word actions

Plain capitals along the bottom that act on the open list.

FILE and FOLDER open the pickers for the current playlist. JELLYFIN and STREAM open their pages. STREAM is red while hosting. Files and folders can also be dropped onto the window or a playlist tab.

- **Shape:** 18px high, as wide as the word plus 12px, with no border.
- **Color:** white by default, grey for quiet ones (CLEAR, BACK).
- **Stamp:** the main one (CONNECT, UNDO) is bold and dark on red, like the stamps on Blood's site. One at a time. The pair has 4.1:1 contrast, so keep stamps to one short bold word.
- Hover shows white text on red, and lights up a stamp. Press or keyboard focus shows dark text on white.
- **Placement:** actions that add or continue at left, BACK and CLEAR at right.
- **Busy:** CONNECT reads WAIT while signing in.
- **Undo instead of confirm:** CLEAR acts at once and then becomes an UNDO stamp.

### Tabs

Five fixed tabs, A to E, each with its track count. From 1000 tracks the count is in thousands (1k).

- Every tab measures 40px by 22px and has a line of its own under it. The open tab's is 2px and red, the others' 1px and grey.
- The open tab is white and closed tabs are grey. The one whose list is playing has a red letter.
- Hover shows a grey frame. A drop target shows a red one.

### List rows

One line of text on the left and one fact on the right.

- **Shape:** 18px high across the full width, with 8px side padding and no dividers.
- Track numbers share a right-aligned column. Titles start at the same position, with 8px of space on either side. Numbers and durations use grey.
- **Server lists:** saved servers show the name in white, the user in grey and FORGET at right. Albums show `Artist - Album` with the year at right, and the row that adds all music is red.
- Selection uses white text on red. The current track carries a triangular marker and turns red when unselected. Failed tracks use grey and show ERROR in place of the duration, or UNSUPPORTED when the format is why, in red when unselected.
- **Clients:** while hosting, the current track has a 5px square per connected client left of its duration, 2px apart. Filled means downloaded, an outline means not yet. More than 12 clients show as a count, such as 9/15.
- **Reordering:** a 2px red line shows where the row will land.
- A 1px red frame marks the list that will receive dropped files.
- **Empty:** one centered grey sentence. **Loading:** "Loading..." in the same place. **Error:** red, in the same place, or on the last row when the list has content.

### Fields

- Fields are 22px high with a ground-colored fill, 1px line-colored border, 6px side padding and a red caret. Hover shows a grey border and keyboard focus turns it red.
- **Names:** in the sign-in form, grey names sit in a 64px column to the left. The filter shows its name in grey inside the field.
- **Width:** up to 320px in the sign-in form, full width for the filter.
- **Errors:** red text below the form, wrapped, never in the field.

### Stream page

- **Not connected:** an address field like the sign-in form's, with a CONNECT stamp and HOST.
- **Hosting:** one white line on how it goes, then the internet and local addresses beside grey names, then what to do next in grey. COPY is the stamp.
- **Connected:** the page stays until DISCONNECT. The display with the volume shows at every window size.

### Seek and volume bars

- The 2px grey track fills in red and has a round red 8px handle, like the timelines on Blood's site. The clickable area is 12px high for seek and 18px for volume.
- **Width:** seek spans the window; volume stops at 160px and shows its value at right.
- **Empty:** the seek bar has no handle when nothing is loaded.

### Clock and visualizer

The signature component: the clock with live bars or a waveform under it. The whole block is one click target that switches between the two.

- The clock is red while playing and grey when paused or stopped.
- Red bars have white peak marks that hold for 0.35 seconds and then fall. At rest, the baseline is a row of 1px grey marks.
- The 1px waveform is red with sound and grey in silence.
- **Motion:** movement comes only from the sound. When playback stops, bars and trace settle and drawing stops.

## Do's and Don'ts

### Do:

- **Do** use red only for the name and for what is playing, selected, active, wrong, or the one main action.
- **Do** check Blood's site first when something new needs a look.
- **Do** draw on whole pixels.
- **Do** build hierarchy from color, position and capitals at 11px.
- **Do** put new screens in the list area, with their actions in the bottom row.
- **Do** give every action a keyboard route, with a shortcut of its own or a visible focus state.
- **Do** check new layouts at 320px by 320px and at the 280px by 186px minimum.
- **Do** say what happened in a short sentence, in the place where the content would be.

### Don't:

- **Don't** make it look like a streaming app: no cover art grids, large cover images, recommendations or rounded cards.
- **Don't** make it look like a skeuomorphic Winamp skin: no bevels, fake metal or LCD textures.
- **Don't** add gamer or neon styling: no glows, gradients, blur or second accent color.
- **Don't** play on the name with horror or gore: no drips, splatter or gothic type.
- **Don't** add a second font or a third text size, or use bold outside stamps.
- **Don't** put grey or red text on a red fill.
- **Don't** open dialogs, popovers or toasts over the panel.
- **Don't** animate anything that the sound does not drive, except the active track's title when it is too long to fit.
