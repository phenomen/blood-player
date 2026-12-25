---
name: Blood Player
description: A compact black and orange music player drawn on a monospaced grid
colors:
  black: "#000000"
  white: "#ffffff"
  orange: "#ff7a00"
  muted-orange: "#9a4c12"
  muted-white: "#b6b6b6"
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
rounded:
  none: "0px"
spacing:
  button-gap: "2px"
  field-gap: "4px"
  inset: "6px"
  pad: "8px"
components:
  icon-button:
    backgroundColor: "{colors.black}"
    textColor: "{colors.white}"
    rounded: "{rounded.none}"
    width: "28px"
    height: "20px"
  icon-button-idle:
    backgroundColor: "{colors.black}"
    textColor: "{colors.muted-white}"
  icon-button-lit:
    backgroundColor: "{colors.black}"
    textColor: "{colors.orange}"
  word-action:
    backgroundColor: "{colors.black}"
    textColor: "{colors.white}"
    typography: "{typography.body}"
    rounded: "{rounded.none}"
    padding: "3px 6px"
    height: "20px"
  word-action-quiet:
    backgroundColor: "{colors.black}"
    textColor: "{colors.muted-white}"
  word-action-main:
    backgroundColor: "{colors.black}"
    textColor: "{colors.orange}"
  word-action-hover:
    backgroundColor: "{colors.muted-orange}"
    textColor: "{colors.white}"
  word-action-pressed:
    backgroundColor: "{colors.white}"
    textColor: "{colors.black}"
  tab:
    backgroundColor: "{colors.black}"
    textColor: "{colors.muted-white}"
    typography: "{typography.body}"
    rounded: "{rounded.none}"
    width: "40px"
    height: "22px"
  tab-open:
    backgroundColor: "{colors.black}"
    textColor: "{colors.orange}"
  list-row:
    backgroundColor: "{colors.black}"
    textColor: "{colors.white}"
    typography: "{typography.body}"
    rounded: "{rounded.none}"
    padding: "0 8px"
    height: "18px"
  list-row-selected:
    backgroundColor: "{colors.muted-orange}"
    textColor: "{colors.white}"
  list-row-playing:
    textColor: "{colors.orange}"
  list-row-failed:
    textColor: "{colors.muted-white}"
  field:
    backgroundColor: "{colors.black}"
    textColor: "{colors.white}"
    typography: "{typography.body}"
    rounded: "{rounded.none}"
    padding: "3px 6px"
    height: "22px"
---

# Design System: Blood Player

## Overview

**Creative North Star: "The Rack Unit"**

Blood Player looks like one piece of dark audio hardware. The panel is black, the controls stay where they are, and an orange light tells you what is on. Everything fits in a small window that sits in a corner while you do something else, so it has to be readable at a glance and quick to operate.

The hardware idea covers layout and behavior, not decoration. There are no screws, bevels or metal. The panel is built from flat rectangles, hairlines and one monospaced font, all drawn on whole pixels. Playback controls sit at the top in the same order as classic Winamp, the five lists share one area below, and the open list's own actions run along the bottom.

The interface explicitly rejects four looks: streaming apps with cover grids and rounded cards, skeuomorphic Winamp skins, gamer neon with glows and gradients, and horror styling that plays on the name.

**Key Characteristics:**

- Five colors on a black panel, with orange for playback and muted orange for selection
- Geist Mono in one weight and two sizes
- Square corners and flat fills throughout
- Dense: 18px list rows, 20px buttons, 8px side padding
- Words for list actions, small pixel marks for playback
- Almost no motion apart from the visualizer and a long title

## Colors

Use exactly five colors. The constants live in `core/view.blood` and the browser mirrors them in `web/www/index.html`.

| Color | Value | Constant | Use |
| --- | --- | --- | --- |
| Black | `#000000` | `BLACK` | Panel, keys, fields and text on focused word actions |
| White | `#ffffff` | `WHITE` | Titles, available actions, selected text, handles and peak marks |
| Orange | `#ff7a00` | `ORANGE` | Playback, active controls, focus, errors and the main action |
| Muted orange | `#9a4c12` | `MUTED_ORANGE` | Borders, dividers, selection, empty slider tracks and the resting visualizer |
| Muted white | `#b6b6b6` | `MUTED_WHITE` | Metadata, hints, quiet actions, idle controls and the paused or stopped clock |

### Named Rules

**The Signal Rule.** Orange marks playback, an active control, an error or the main action. The playing row also has a small triangle so it stays recognizable when selected.

**The White Acts Rule.** White marks primary content and available actions. Use muted white for supporting text and quiet actions.

**The Selection Rule.** Use white on muted orange for selection. The pair has 6.1:1 contrast. Keep orange and muted white text on black, where they reach 8.0:1 and 10.4:1 respectively.

## Typography

**Font:** Geist Mono Regular, falling back to the system's monospaced font in the browser. The desktop versions look for an installed font when a title uses a script Geist Mono lacks.

One font at one weight does everything. Hierarchy comes from color, position and capitals, never from weight or extra sizes. Sizes are points in the desktop versions and CSS pixels in the browser.

### Hierarchy

- **Display** (400, 22px, 1.3): the clock. Nothing else is this large.
- **Body** (400, 11px, 1.3): everything else, including titles, lists, tabs, actions, fields and messages. Text that wraps is set on 16px lines.

### Named Rules

**The Cell Rule.** Every Geist Mono character is 0.6 of the font size wide (6.6px at 11px). The layout counts characters instead of measuring text, so a font with another width breaks truncation, button widths and the password dots.

**The Capitals Rule.** Capitals mark words that are part of the panel: actions (FILE, CLEAR, FORGET), fixed labels (VOL), list headings (SERVERS) and row states (ERROR, LIST). Titles, hints, field names and messages use sentence case.

## Layout

The window stacks fixed bands around a flexible display and list. Drawing and hit-testing share the measurements in `core/geo.blood`.

| Band | Height | Holds |
| --- | --- | --- |
| Display | 18% of the window, 66px to 200px | Clock over the visualizer at left; title, artist and volume at right |
| Seek bar | 12px | Position, across the full width |
| Transport | 28px | Previous, play, pause, stop, next, a gap, order or shuffle, then the track length at right |
| Tabs | 22px | Lists A to E, then the open list's total time or name at right |
| Filter | 24px | Only when browsing a server |
| List | The rest | 18px rows |
| ffmpeg offer | 21px or 40px | Desktop only, with INSTALL or a command to COPY and a LATER action |
| Actions | 22px | What can be done with the open list |

- **Window:** opens at 320px by 320px and shrinks to 280px by 186px. Design at 320px first, then check the minimum.
- **Short windows** hide the display and seek bar when the sign-in form or a full list row would be clipped. If the ffmpeg offer leaves too little room, the transport also folds away and the form gaps can shrink to 1px.
- **Clock and visualizer block:** 40% of the width, 112px to 640px.
- **Browser:** the player fills small pages. When the page is wider than 400px and taller than 420px, it is limited to 400px by 560px and centered with a 1px muted orange outline.
- **Spacing:** 8px at the sides (`pad`), 6px inside words and fields (`inset`), 4px between form fields (`field-gap`), 2px between buttons (`button-gap`). Section edges are 1px lines, not gaps.
- **Long text:** cut to the available characters with an ellipsis (…). Messages wrap instead. Only the active track's title scrolls, in the display and in its row: it waits 2.5 seconds, moves 40px a second until its end shows, rests 1.5 seconds and starts over. It stands still while paused.
- **Right edge:** durations, totals, years and FORGET align right, so numbers form a column.

## Elevation & Depth

Everything sits on black. Muted orange hairlines separate sections. Selection fills a row, while focus frames a control or inverts a word action.

**The Same Plane Rule.** New screens replace the list area, as the server list, sign-in form and album list do. No dialogs, popovers or toasts over the panel. Notices take the place of the title and artist for 5 seconds.

## Shapes

- **Corners:** square everywhere (0px).
- **Borders** are 1px. Use muted orange on keys and fields, muted white on hover and orange for focus and drop targets.
- **Marks:** playback icons fit a grid up to 11px wide and 8px high and are built from whole-pixel rectangles, with stepped diagonals. No icon font, outlines or smooth curves.
- **Bars:** seek and volume tracks are 2px high with a 3px by 10px handle. Visualizer bars are 3px wide with a 1px gap. The app icon repeats them as four orange bars on black.

## Components

State changes are immediate. Keyboard focus gives controls an orange frame and inverts word actions. Browser controls also have an inset orange focus outline.

### Icon buttons

Small, solid keys control playback and play order.

- Each key measures 28px by 20px with a black face and a 1px muted orange border.
- Playback marks are white when a track is loaded and muted white when nothing is loaded. Play is orange, except while paused, when it turns white and Pause turns orange.
- **Order or shuffle:** one button that shows the current mode. Two parallel arrows in white mean in order; two crossing arrows in orange mean shuffle. The mark changes along with the color, so color is never the only sign.
- Hover changes the border to muted white. Press or keyboard focus changes it to orange.
- Every button has a spoken name, such as "Previous".

### Word actions

Plain capitals along the bottom that act on the open list.

FILE and FOLDER open the pickers for the current playlist. Files and folders can also be dropped onto the window or a playlist tab.

- **Shape:** 20px high, as wide as the word plus 12px, with no border.
- **Color:** white by default, muted white for quiet ones (CLEAR, BACK), orange for the main one (CONNECT, UNDO).
- Hover shows white text on muted orange. Press or keyboard focus shows black text on white.
- **Placement:** actions that add or continue at left, BACK and CLEAR at right.
- **Busy:** CONNECT reads WAIT while signing in.
- **Undo instead of confirm:** CLEAR acts at once and then becomes an orange UNDO.

### Tabs

Five fixed tabs, A to E, each with its track count. From 1000 tracks the count is in thousands (1k).

- Every tab measures 40px by 22px on black. A 2px orange top edge marks the open tab. The others have a 1px muted orange edge.
- The open tab has an orange letter and white count. Closed tabs use muted white, with an orange letter on the one whose list is playing.
- Hover shows a muted white frame. A press, keyboard focus or drop target shows an orange frame.

### List rows

One line of text on the left and one fact on the right.

- **Shape:** 18px high across the full width, with 8px side padding and no dividers.
- Track numbers share a right-aligned column. Titles start at the same position, with 8px of space on either side. Numbers and durations use muted white.
- **Server lists:** saved servers show the name in white, the user in muted white and FORGET at right. Albums show `Artist - Album` with the year at right, and the row that adds all music is orange.
- Selection uses white text on muted orange. The current track carries a triangular marker and turns orange when unselected. Failed tracks use muted white and show ERROR in place of the duration, in orange when unselected.
- **Reordering:** a 2px orange line shows where the row will land.
- A 1px orange frame marks the list that will receive dropped files.
- **Empty:** one centered muted white sentence. **Loading:** "Loading..." in the same place. **Error:** orange, in the same place, or on the last row when the list has content.

### Fields

- Fields are 22px high with a black fill, 1px muted orange border, 6px side padding and an orange caret. Hover shows a muted white border and keyboard focus turns it orange.
- **Names:** in the sign-in form, muted white names sit in a 64px column to the left. The filter shows its name in muted white inside the field.
- **Width:** up to 320px in the sign-in form, full width for the filter.
- **Errors:** orange text below the form, wrapped, never in the field.

### Seek and volume bars

- The 2px muted orange track fills in orange and has a white 3px by 10px handle. The clickable area is 12px high for seek and 18px for volume.
- **Width:** seek spans the window; volume stops at 160px and shows its value at right.
- **Empty:** the seek bar has no handle when nothing is loaded.

### Clock and visualizer

The signature component: the clock with live bars or a waveform under it. The whole block is one click target that switches between the two.

- The clock is orange while playing and muted white when paused or stopped.
- Orange bars have white peak marks that hold for 0.35 seconds and then fall. At rest, the baseline is a row of 1px muted orange marks.
- The 1px waveform is orange with sound and muted orange in silence.
- **Motion:** movement comes only from the sound. When playback stops, bars and trace settle and drawing stops.

## Do's and Don'ts

### Do:

- **Do** use orange (`#ff7a00`) only for playing, active, wrong, or the one main action.
- **Do** keep every corner at 0px and draw on whole pixels.
- **Do** build hierarchy from color, position and capitals at 11px.
- **Do** put new screens in the list area, with their actions in the bottom row.
- **Do** give every action a keyboard route and a visible focus state.
- **Do** check new layouts at 320px by 320px and at the 280px by 186px minimum.
- **Do** say what happened in a short sentence, in the place where the content would be.

### Don't:

- **Don't** make it look like a streaming app: no cover art grids, large cover images, recommendations or rounded cards.
- **Don't** make it look like a skeuomorphic Winamp skin: no bevels, fake metal or LCD textures.
- **Don't** add gamer or neon styling: no glows, gradients, blur or second accent color.
- **Don't** play on the name with horror or gore: no drips, splatter or gothic type.
- **Don't** add a second font, a bold weight or a third text size.
- **Don't** put orange or muted white text on a muted orange fill.
- **Don't** open dialogs, popovers or toasts over the panel.
- **Don't** animate anything that the sound does not drive, except the active track's title when it is too long to fit.
