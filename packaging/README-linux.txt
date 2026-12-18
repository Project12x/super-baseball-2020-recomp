2020 Super Baseball (Neo Geo CD), recompiled for Linux
======================================================

You need your own disc image of 2020 Super Baseball for the Neo Geo CD (Japan): a .chd, or a
.cue with its track files beside it (.bin, or an .iso with the music as .wav, .flac, .mp3 or
.ogg files). Nothing of the game comes with this program: the first
time, it builds the game from your image on your PC (about a minute), keeps the image with
it (the music is played from it), and then plays. After that it just plays.

With RecompLauncher: add the game and give it your disc image; the launcher does the rest.

Without it, from a terminal in this folder (or with the AppImage):
    ./AppRun "/path/to/2020 Super Baseball.chd"     the first time
    ./AppRun                                       after that
    ./AppRun --help                                everything else

Your settings, saves, screenshots and logs are in ~/.config/super-baseball-2020-recomp/ and
~/.local/share/super-baseball-2020-recomp/ (the build is in its build/ folder);
--data=DIR keeps them all in DIR instead. Esc (or a pad's Guide button) opens the game's menu:
How to Play there explains the controls with your own keys and buttons.

This program is free software under the GNU General Public License, version 3 or later
(LICENSE.txt), with no warranty. NOTICES.txt has the licences of the open-source parts it
carries. 2020 Super Baseball belongs to its owners; none of it is in this download.
