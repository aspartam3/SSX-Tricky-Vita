SSX Tricky for PS Vita: prepare the game files
==============================================

You need a Windows 10 or 11 PC and a disc image (.iso) of your own SSX Tricky disc for the original Xbox, USA release.
No game files are included, and nothing is uploaded.

1. Unzip everything into a normal folder, such as one on your desktop.
2. Connect the Vita: USB cable, open VitaShell, press Select. (If it starts FTP instead, press Start and set the
   Select button to USB.) You can also leave this out and copy the files yourself later.
3. Double-click "Prepare SSX Tricky.bat" and choose your disc image. You can also drag the .iso onto the .bat file.
4. Choose whether you want the DVD content: 44 minutes of bonus videos (making-of, voice actors, promos).
5. Choose where the files go: straight on the Vita, or in a folder on the PC.
6. Wait until it says "Done". It needs about 1.8 GB of space, and 1.1 GB more with the DVD content.
7. Eject the drive in Windows and press Circle in VitaShell.

If you chose a folder on the PC, copy the files in it to ux0:data/SSXTricky/ on the Vita.

Good to know
- Windows may ask whether you want to run the file, because it came from the internet. Both files are plain text, so
  you can read what they do first.
- The first time, it downloads FFmpeg (about 120 MB) to convert the videos. Without an internet connection
  everything else still works: the game then plays the original intro and rider clips, less smoothly, and has no DVD
  content.
- If it stops halfway, start it again. What is finished is not made a second time.
- You can add the DVD content later: start it again and choose Yes. Without it, choosing one of those videos in the
  game just returns to the menu.
- It never touches your saves (the folder called save).

Mac and Linux: use vita/prepare_data.py and vita/prepare_movies.py from the source code.

FFmpeg is free software under the GPL (https://ffmpeg.org). It is downloaded from its builder, Gyan Doshi:
https://github.com/GyanD/codexffmpeg/releases/tag/9.1
